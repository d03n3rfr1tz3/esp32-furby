// The output side: speech from Home Assistant and local jingles, mixed at one volume (F-40).
//
// Three tasks meet here. The network task streams speech in, the audio task renders blocks for
// the speaker, and the behaviour task sets the volume and starts jingles. Each stream has a
// number, and every variable that crosses a task boundary has exactly one writer, so nobody waits
// and a stream that starts while the previous one is being torn down cannot get lost.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

#include "furby_audio/format.h"
#include "furby_audio/resampler.h"
#include "furby_audio/tone.h"
#include "furby_core/mailbox.h"
#include "furby_core/ring_buffer.h"

namespace furby {

struct AudioFormat {
  int rate = kSampleRate;
  int width = 2;
  int channels = 1;
};

class Playback {
 public:
  Playback() : ring_(kRingSamples) {}

  // --- network task -----------------------------------------------------------------------
  // Starts a new stream, discarding what is left of the previous one. False when the format is
  // unsupported.
  bool beginSpeech(const AudioFormat& format);
  // Takes as many bytes as fit and returns that count; 0 means "try again later". Data that
  // belongs to no running stream is swallowed.
  size_t writeSpeech(const uint8_t* data, size_t size);
  void endSpeech() { ended_ = begun_.load(); }
  void abortSpeech() { aborted_ = begun_.load(); }
  // From beginSpeech() until the last sample has left the speaker.
  bool speaking() const { return finished_ != begun_; }

  // --- behaviour task ---------------------------------------------------------------------
  void setVolume(int percent) { volume_ = percent; }
  bool playJingle(const std::string& rtttl) { return jingles_.push(rtttl); }
  // Loudness of the audible speech right now, 0..1: drives the mouth.
  float loudness() const { return loudness_; }
  uint32_t underruns() const { return underruns_; }

  // --- audio task -------------------------------------------------------------------------
  // Fills one block. False when there is nothing to hear, so the amplifier may be switched off.
  bool render(int16_t* out, size_t count);

 private:
  static constexpr size_t kRingSamples = kSampleRate / 2;   // half a second
  static constexpr size_t kPrebuffer = kSampleRate / 5;     // against network jitter
  static constexpr size_t kTailSamples = kSampleRate / 10;  // what the speaker driver queues

  void adoptStream();
  size_t mixSpeech(float* mix, size_t count);

  RingBuffer<int16_t> ring_;

  // written by the network task: the number of the latest stream begun, ended, aborted
  std::atomic<uint32_t> begun_{0};
  std::atomic<uint32_t> ended_{0};
  std::atomic<uint32_t> aborted_{0};
  Resampler resampler_;
  size_t channels_ = 1;
  uint8_t partial_[4] = {};
  size_t partial_size_ = 0;

  // written by the audio task: the stream it plays and the latest one it is done with
  std::atomic<uint32_t> playing_{0};
  std::atomic<uint32_t> finished_{0};
  std::atomic<float> loudness_{0};
  std::atomic<uint32_t> underruns_{0};
  bool buffering_ = false;
  size_t tail_ = 0;
  ToneGenerator tone_;
  size_t tone_tail_ = 0;  // still to come out of the driver's queue
  float gain_ = 0;
  float duck_ = 0;

  // written by the behaviour task
  std::atomic<int> volume_{50};
  Mailbox<std::string, 4> jingles_;
};

}  // namespace furby
