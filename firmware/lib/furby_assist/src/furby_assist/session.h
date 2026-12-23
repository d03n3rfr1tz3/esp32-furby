// The satellite side of a voice conversation with Home Assistant (F-42), independent of sockets.
//
// Three facts about Home Assistant's end shape this state machine:
//   * It never says that a pipeline run is over. After ending one, the next may only be requested
//     once the old one has wound down (`handover_ms`); otherwise its late end silences the new.
//     The microphone is recorded meanwhile, so nothing said in that gap is lost.
//   * A wake-word run can end without any notice, for instance when the pipeline is switched. The
//     run is therefore renewed regularly.
//   * It drops a satellite it has not heard from for five seconds. While a full speaker buffer
//     holds back its pings, `pong` has to be sent unasked.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "furby_assist/assist_types.h"
#include "furby_assist/wire.h"
#include "furby_audio/capture.h"
#include "furby_audio/playback.h"
#include "furby_config/settings.h"
#include "furby_core/time.h"

namespace furby {

class SatelliteSession : public EventHandler {
 public:
  SatelliteSession(const Settings::Voice& config, AssistPort& port, Capture& capture,
                   Playback& playback)
      : config_(config), port_(port), capture_(capture), playback_(playback) {}

  // The connection became Home Assistant's active one, or is gone.
  void open(Millis now);
  void close(Millis now);

  void onEvent(const std::string& type, JsonVariantConst data, size_t payload_size) override;
  size_t onPayload(const uint8_t* data, size_t size) override;

  // Call every few milliseconds. `can_send_audio` is false while the connection is congested.
  void tick(Millis now, bool can_send_audio);

  // Bytes to transmit; the caller removes what it has sent.
  std::string& output() { return output_; }

 private:
  enum class Run : uint8_t {
    kNone,
    kWaiting,    // requested by us, held back until the previous run has wound down
    kRequested,  // asked for, not confirmed yet
    kActive,
  };
  enum class Stage : uint8_t { kWake, kSpeech };
  enum class Stream : uint8_t { kNone, kPlaying, kDiscarding };

  void send(const char* type, JsonObjectConst data = {});
  void enter(AssistState state);

  // One pipeline run at Home Assistant, from request to end.
  void requestRun(Stage stage);
  void startRun();
  void dropRun();  // it is over, or about to be cancelled by the other side
  void endRun();   // we end it
  void tickRun();
  void backOffWakeWord();

  void onPressed();
  void onInterrupt();
  void beginThinking();
  void finishInteraction();
  void fail(const char* code);
  void onAudioStart(JsonVariantConst data);
  void onAudioStop();
  void onError(const std::string& code);
  void streamMicrophone();
  void watchTimeouts();

  Settings::Voice config_;
  AssistPort& port_;
  Capture& capture_;
  Playback& playback_;

  std::string output_;
  bool open_ = false;
  Millis now_ = 0;
  Millis last_sent_ = 0;

  AssistState state_ = AssistState::kOffline;
  Millis state_since_ = 0;

  Run run_ = Run::kNone;
  Stage stage_ = Stage::kWake;
  Millis run_since_ = 0;
  Millis run_ended_ = 0;
  bool streaming_ = false;  // microphone audio goes out
  int attempts_ = 0;
  Millis wake_pause_ = 0;  // back-off after failed wake-word runs
  Timer wake_retry_;

  Stream stream_ = Stream::kNone;  // audio coming in
  bool payload_is_audio_ = false;
  bool played_due_ = false;  // `played` goes out once the speaker is done
  Millis last_audio_ = 0;
};

}  // namespace furby
