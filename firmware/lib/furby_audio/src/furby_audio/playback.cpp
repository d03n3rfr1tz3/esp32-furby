#include "furby_audio/playback.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace furby {
namespace {

constexpr float kJingleLevel = 0.5f;
constexpr float kDuckedLevel = 0.12f;  // a jingle while someone speaks
constexpr float kRamp = 0.004f;        // per sample: a full volume change takes about 15 ms

// Perceived loudness is roughly the square root of amplitude, so 50 % should sound like half.
float gainOf(int percent) {
  const float linear = static_cast<float>(std::clamp(percent, 0, 100)) / 100.0f;
  return linear * linear;
}

}  // namespace

bool Playback::beginSpeech(const AudioFormat& format) {
  if (format.width != 2 || format.channels < 1 || format.channels > 2) return false;
  if (!resampler_.begin(format.rate)) return false;
  channels_ = static_cast<size_t>(format.channels);
  partial_size_ = 0;
  begun_ = begun_ + 1;
  return true;
}

size_t Playback::writeSpeech(const uint8_t* data, size_t size) {
  const uint32_t stream = begun_;
  const size_t frame_size = channels_ * sizeof(int16_t);
  if (aborted_ == stream || finished_ == stream || frame_size == 0) return size;
  // The audio task owns the read end of the ring and has to empty it for the new stream first.
  if (playing_ != stream) return 0;

  constexpr size_t kChunk = 128;
  int16_t in[kChunk];
  int16_t out[2 * kChunk + 2];  // the lowest supported rate doubles the sample count
  const auto feed = [&](const uint8_t* bytes, size_t frames) {
    for (size_t i = 0; i < frames; ++i) {
      int16_t sample[2] = {};
      std::memcpy(sample, bytes + i * frame_size, frame_size);
      in[i] = channels_ == 1 ? sample[0] : static_cast<int16_t>((sample[0] + sample[1]) / 2);
    }
    ring_.write(out, resampler_.process(in, frames, out, std::size(out)).produced);
  };

  // The network splits the stream anywhere, even inside a sample.
  size_t used = 0;
  while (partial_size_ > 0 && partial_size_ < frame_size && used < size) {
    partial_[partial_size_++] = data[used++];
  }
  if (partial_size_ == frame_size && ring_.free() >= std::size(out)) {
    feed(partial_, 1);
    partial_size_ = 0;
  }
  if (partial_size_ > 0) return used;

  while (size - used >= frame_size && ring_.free() >= std::size(out)) {
    const size_t frames = std::min((size - used) / frame_size, kChunk);
    feed(data + used, frames);
    used += frames * frame_size;
  }
  if (size - used < frame_size) {
    while (used < size) partial_[partial_size_++] = data[used++];
  }
  return used;
}

// Follows the network task: drops the old audio when a new stream has begun or this one was
// aborted.
void Playback::adoptStream() {
  const uint32_t stream = begun_;
  if (playing_ != stream) {
    ring_.clear();
    buffering_ = true;
    tail_ = 0;
    playing_ = stream;
  }
  if (aborted_ == stream && finished_ != stream) {
    ring_.clear();
    buffering_ = false;  // only the driver's queue is left to run out
  }
}

bool Playback::render(int16_t* out, size_t count) {
  adoptStream();
  if (const auto jingle = jingles_.pop()) tone_.start(*jingle);

  float mix[kBlockSamples];
  bool audible = false;
  float loudness = 0;
  for (size_t done = 0; done < count;) {
    const size_t n = std::min(count - done, kBlockSamples);
    std::fill_n(mix, n, 0.0f);
    const size_t spoken = mixSpeech(mix, n);
    float energy = 0;
    for (size_t i = 0; i < spoken; ++i) energy += mix[i] * mix[i];

    if (tone_.playing()) {
      audible = true;
      duck_ = spoken > 0 ? kDuckedLevel : std::min(kJingleLevel, duck_ + 0.05f);
      tone_.render(mix, n, duck_);
      tone_tail_ = kTailSamples;
    } else {
      duck_ = kJingleLevel;
      audible = audible || tone_tail_ > 0;
      tone_tail_ -= std::min(tone_tail_, n);
    }
    const float target = gainOf(volume_);
    for (size_t i = 0; i < n; ++i) {
      gain_ += std::clamp(target - gain_, -kRamp, kRamp);
      out[done + i] = clip16(mix[i] * gain_ * 32767.0f);
    }
    if (spoken > 0) {
      // Of the voice itself: a quiet Furby moves its mouth as much as a loud one, a mute one not.
      loudness = std::max(loudness, std::sqrt(energy / static_cast<float>(n)));
    }
    done += n;
  }
  loudness_ = gain_ > 0 ? loudness : 0;
  return audible || speaking();
}

// Moves speech from the ring into the mix and returns how many samples carry speech.
size_t Playback::mixSpeech(float* mix, size_t count) {
  const uint32_t stream = playing_;
  if (finished_ == stream) return 0;
  // Read before the ring: everything written before the end was announced is then visible.
  const bool ended = ended_ == stream || aborted_ == stream;
  if (buffering_ && !ended && ring_.used() < kPrebuffer) return 0;
  buffering_ = false;

  int16_t samples[kBlockSamples];
  const size_t n = ring_.read(samples, count);
  for (size_t i = 0; i < n; ++i) mix[i] = static_cast<float>(samples[i]) / 32768.0f;
  if (n == count) return n;
  if (!ended) {
    ++underruns_;
    buffering_ = true;
    return n;
  }
  tail_ += count - n;
  if (tail_ >= kTailSamples) finished_ = stream;
  return n;
}

}  // namespace furby
