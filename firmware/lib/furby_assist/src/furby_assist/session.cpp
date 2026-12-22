#include "furby_assist/session.h"

#include <algorithm>

#include "furby_core/log.h"

namespace furby {
namespace {

constexpr const char* kTag = "assist";
constexpr Millis kConfirmMs = 3000;  // Home Assistant has to confirm a run within this time
constexpr int kMaxAttempts = 2;
constexpr Millis kWakeRenewMs = 60000;
constexpr Millis kWakePauseMinMs = 5000;
constexpr Millis kWakePauseMaxMs = 300000;
constexpr Millis kSignOfLifeMs = 2000;
constexpr Millis kAudioStalledMs = 20000;  // Home Assistant does not end a stream that broke
constexpr size_t kChunkSamples = 512;

}  // namespace

const char* toString(AssistState state) {
  switch (state) {
    case AssistState::kOffline:
      return "offline";
    case AssistState::kIdle:
      return "idle";
    case AssistState::kListening:
      return "listening";
    case AssistState::kThinking:
      return "thinking";
    case AssistState::kSpeaking:
      return "speaking";
    case AssistState::kAnnouncing:
      return "announcing";
  }
  return "";
}

void SatelliteSession::open(Millis now) {
  now_ = now;
  output_.clear();
  open_ = true;
  last_sent_ = now;
  run_ = Run::kNone;
  run_ended_ = now - static_cast<Millis>(config_.handover_ms);
  wake_pause_ = 0;
  wake_retry_.cancel();
  stream_ = Stream::kNone;
  payload_is_audio_ = false;
  played_due_ = false;
  FURBY_LOGI(kTag, "Home Assistant is connected");
  enter(AssistState::kIdle);
}

void SatelliteSession::close(Millis now) {
  if (!open_) return;
  now_ = now;
  open_ = false;
  dropRun();
  playback_.abortSpeech();
  stream_ = Stream::kNone;
  played_due_ = false;
  FURBY_LOGW(kTag, "connection to Home Assistant closed");
  if (state_ != AssistState::kIdle) port_.report(AssistEvent::Kind::kError, "connection-lost");
  enter(AssistState::kOffline);
  port_.setWakeWordActive(false);
}

void SatelliteSession::send(const char* type, JsonObjectConst data) {
  appendEvent(output_, type, data);
  last_sent_ = now_;
}

void SatelliteSession::enter(AssistState state) {
  if (state != state_) FURBY_LOGI(kTag, "%s", toString(state));
  state_ = state;
  state_since_ = now_;
  port_.setState(state);
}

// --- pipeline runs -----------------------------------------------------------------------------

void SatelliteSession::requestRun(Stage stage) {
  stage_ = stage;
  run_ = Run::kWaiting;
  streaming_ = false;
  capture_.start();
}

void SatelliteSession::startRun() {
  JsonDocument data;
  data["start_stage"] = stage_ == Stage::kWake ? "wake" : "asr";
  data["end_stage"] = "tts";
  data["restart_on_end"] = false;
  send("run-pipeline", data.as<JsonObjectConst>());
  run_ = Run::kRequested;
  run_since_ = now_;
  streaming_ = true;
}

void SatelliteSession::dropRun() {
  if (run_ == Run::kRequested || run_ == Run::kActive) run_ended_ = now_;
  run_ = Run::kNone;
  streaming_ = false;
  capture_.stop();
}

void SatelliteSession::endRun() {
  if (run_ == Run::kRequested || run_ == Run::kActive) send("audio-stop");
  dropRun();
}

void SatelliteSession::backOffWakeWord() {
  wake_pause_ = std::clamp(wake_pause_ * 2, kWakePauseMinMs, kWakePauseMaxMs);
  wake_retry_.arm(now_, wake_pause_);
}

void SatelliteSession::tickRun() {
  if (run_ == Run::kWaiting &&
      elapsed(now_, run_ended_) >= static_cast<Millis>(config_.handover_ms)) {
    startRun();
  }
  if (run_ == Run::kRequested && elapsed(now_, run_since_) >= kConfirmMs) {
    endRun();
    if (stage_ == Stage::kWake) {
      backOffWakeWord();
    } else if (++attempts_ < kMaxAttempts) {
      FURBY_LOGW(kTag, "the pipeline did not start, asking again");
      requestRun(Stage::kSpeech);
    } else {
      fail("no-answer");
    }
  }

  const bool waking = run_ != Run::kNone && stage_ == Stage::kWake;
  const bool free = state_ == AssistState::kIdle && stream_ == Stream::kNone && !played_due_;
  if (!free) return;
  if (waking) {
    if (!port_.wakeWordWanted()) {
      endRun();
    } else if (run_ == Run::kActive &&
               (port_.takeRenewal() || elapsed(now_, run_since_) >= kWakeRenewMs)) {
      endRun();
      requestRun(Stage::kWake);
    }
  } else if (run_ == Run::kNone && port_.wakeWordWanted()) {
    if (wake_retry_.armed() && !wake_retry_.expired(now_)) return;
    wake_retry_.cancel();
    requestRun(Stage::kWake);
  }
}

// --- the interaction ---------------------------------------------------------------------------

void SatelliteSession::onPressed() {
  switch (state_) {
    case AssistState::kOffline:
      return;
    case AssistState::kListening:
      if (run_ == Run::kWaiting || run_ == Run::kRequested) return;  // it has only just begun
      send("audio-stop");                                            // "I am done talking"
      beginThinking();
      return;
    case AssistState::kSpeaking:
    case AssistState::kAnnouncing:
      onInterrupt();
      break;
    case AssistState::kIdle:
    case AssistState::kThinking:
      break;
  }
  endRun();
  attempts_ = 0;
  requestRun(Stage::kSpeech);
  enter(AssistState::kListening);
}

void SatelliteSession::onInterrupt() {
  if (stream_ == Stream::kPlaying) {
    // More is on its way. It has to be drained before `played` makes sense.
    playback_.abortSpeech();
    stream_ = Stream::kDiscarding;
    enter(AssistState::kIdle);
  } else if (played_due_) {
    playback_.abortSpeech();
    played_due_ = false;
    send("played");
    finishInteraction();
  } else if (state_ == AssistState::kListening || state_ == AssistState::kThinking) {
    // What comes next is not the answer to this.
    endRun();
    enter(AssistState::kIdle);
  }
}

void SatelliteSession::beginThinking() {
  streaming_ = false;
  capture_.stop();
  enter(AssistState::kThinking);
}

void SatelliteSession::finishInteraction() {
  dropRun();
  run_ended_ = now_;
  enter(AssistState::kIdle);
}

void SatelliteSession::fail(const char* code) {
  FURBY_LOGE(kTag, "%s", code);
  dropRun();
  port_.report(AssistEvent::Kind::kError, code);
  enter(AssistState::kIdle);
}

void SatelliteSession::onEvent(const std::string& type, JsonVariantConst data,
                               size_t /*payload_size*/) {
  payload_is_audio_ = type == "audio-chunk";
  if (payload_is_audio_ || !open_) return;
  if (type == "detect") {
    if (run_ == Run::kRequested && stage_ == Stage::kWake) {
      run_ = Run::kActive;
      wake_pause_ = 0;
    }
  } else if (type == "detection") {
    if (run_ != Run::kNone && run_ != Run::kWaiting && stage_ == Stage::kWake) {
      run_ = Run::kActive;
      enter(AssistState::kListening);
    }
  } else if (type == "transcribe") {
    if (run_ == Run::kRequested && stage_ == Stage::kSpeech) {
      run_ = Run::kActive;
      state_since_ = now_;  // the time to speak starts now
    }
  } else if (type == "voice-stopped" || type == "transcript") {
    if (run_ == Run::kActive && state_ == AssistState::kListening) beginThinking();
  } else if (type == "audio-start") {
    onAudioStart(data);
  } else if (type == "audio-stop") {
    onAudioStop();
  } else if (type == "error") {
    onError(data["code"] | "unknown");
  } else if (type == "timer-finished") {
    port_.report(AssistEvent::Kind::kTimerFinished);
  }
}

void SatelliteSession::onAudioStart(JsonVariantConst data) {
  const bool answer = state_ == AssistState::kThinking;
  // An announcement cancels whatever pipeline is running.
  if (!answer) dropRun();
  played_due_ = false;
  last_audio_ = now_;

  AudioFormat format;
  format.rate = data["rate"] | 0;
  format.width = data["width"] | 0;
  format.channels = data["channels"] | 0;
  if (!answer && !port_.announcementsAllowed()) {
    FURBY_LOGI(kTag, "announcement suppressed");
    stream_ = Stream::kDiscarding;
    enter(AssistState::kIdle);
  } else if (!playback_.beginSpeech(format)) {
    stream_ = Stream::kDiscarding;
    fail("unsupported-audio");
  } else {
    stream_ = Stream::kPlaying;
    enter(answer ? AssistState::kSpeaking : AssistState::kAnnouncing);
  }
}

void SatelliteSession::onAudioStop() {
  if (stream_ == Stream::kPlaying) {
    playback_.endSpeech();
    played_due_ = true;
  } else if (stream_ == Stream::kDiscarding) {
    send("played");
    // Unless someone has pressed the button meanwhile and a new interaction is under way.
    if (state_ == AssistState::kIdle) finishInteraction();
  }
  stream_ = Stream::kNone;
}

void SatelliteSession::onError(const std::string& code) {
  if (run_ != Run::kRequested && run_ != Run::kActive) return;  // a late word from an old run
  if (state_ == AssistState::kSpeaking) return;  // the stream itself decides how this ends
  const bool nothing_said = code == "stt-no-text-recognized" ||
                            code == "duplicate_wake_up_detected" || code == "wake-word-timeout" ||
                            code == "wake_word_detection_aborted";
  if (nothing_said) {
    finishInteraction();
  } else if (state_ == AssistState::kIdle) {
    FURBY_LOGW(kTag, "wake word detection failed: %s", code.c_str());
    dropRun();
    backOffWakeWord();
  } else {
    fail(code.c_str());
  }
}

size_t SatelliteSession::onPayload(const uint8_t* data, size_t size) {
  if (!payload_is_audio_) return size;
  last_audio_ = now_;
  if (stream_ != Stream::kPlaying) return size;
  return playback_.writeSpeech(data, size);
}

void SatelliteSession::streamMicrophone() {
  int16_t samples[kChunkSamples];
  while (capture_.available() >= kChunkSamples) {
    capture_.read(samples, kChunkSamples);
    JsonDocument data;
    data["rate"] = kSampleRate;
    data["width"] = 2;
    data["channels"] = 1;
    appendEvent(output_, "audio-chunk", data.as<JsonObjectConst>(),
                reinterpret_cast<const uint8_t*>(samples), sizeof(samples));
    last_sent_ = now_;
  }
}

void SatelliteSession::watchTimeouts() {
  const Millis in_state = elapsed(now_, state_since_);
  if (state_ == AssistState::kListening && run_ == Run::kActive &&
      in_state >= static_cast<Millis>(config_.listen_timeout_s) * 1000) {
    send("audio-stop");
    beginThinking();
  } else if (state_ == AssistState::kThinking &&
             in_state >= static_cast<Millis>(config_.think_timeout_s) * 1000) {
    endRun();
    fail("timeout");
  }
  if (stream_ != Stream::kNone && elapsed(now_, last_audio_) >= kAudioStalledMs) {
    FURBY_LOGW(kTag, "the audio stream broke off");
    onAudioStop();
  }
}

void SatelliteSession::tick(Millis now, bool can_send_audio) {
  now_ = now;
  if (!open_) {
    port_.takeInterrupt();
    if (port_.takeTalk()) port_.report(AssistEvent::Kind::kError, "not-connected");
    return;
  }
  if (port_.takeInterrupt()) onInterrupt();
  if (port_.takeTalk()) onPressed();
  if (played_due_ && !playback_.speaking()) {
    played_due_ = false;
    send("played");
    finishInteraction();
  }
  tickRun();
  if (streaming_ && can_send_audio) streamMicrophone();
  watchTimeouts();
  if (elapsed(now_, last_sent_) >= kSignOfLifeMs) send("pong");
  port_.setWakeWordActive(run_ == Run::kActive && stage_ == Stage::kWake &&
                          state_ == AssistState::kIdle);
}

}  // namespace furby
