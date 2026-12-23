#include "furby_audio/tone.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "furby_audio/format.h"

namespace furby {
namespace {

constexpr float kPi = 3.14159265f;
constexpr size_t kMaxSamples = 60UL * kSampleRate;
constexpr size_t kFade = kSampleRate / 200;  // 5 ms at either end of a note, against clicks

// Reads a decimal number at `cursor`, or returns `fallback` if there is none.
int number(const std::string& text, size_t& cursor, int fallback) {
  if (cursor >= text.size() || std::isdigit(static_cast<unsigned char>(text[cursor])) == 0) {
    return fallback;
  }
  int value = 0;
  while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor])) != 0) {
    value = std::min(value * 10 + (text[cursor++] - '0'), 10000);
  }
  return value;
}

bool validDuration(int d) { return d >= 1 && d <= 64 && (d & (d - 1)) == 0; }

}  // namespace

bool ToneGenerator::start(const std::string& rtttl) {
  playing_ = false;
  const size_t header = rtttl.find(':');
  if (header == std::string::npos) return false;
  const size_t body = rtttl.find(':', header + 1);
  if (body == std::string::npos) return false;

  default_duration_ = 4;
  default_octave_ = 6;
  bpm_ = 63;
  size_t cursor = header + 1;
  while (cursor < body) {
    const char key = rtttl[cursor];
    if (key == ',' || key == ' ') {
      ++cursor;
      continue;
    }
    if (cursor + 1 >= body || rtttl[cursor + 1] != '=') return false;
    cursor += 2;
    const int value = number(rtttl, cursor, -1);
    if (key == 'd' && validDuration(value)) {
      default_duration_ = value;
    } else if (key == 'o' && value >= 3 && value <= 8) {
      default_octave_ = value;
    } else if (key == 'b' && value >= 20 && value <= 900) {
      bpm_ = value;
    } else {
      return false;
    }
  }
  notes_ = rtttl.substr(body + 1);
  std::transform(notes_.begin(), notes_.end(), notes_.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  cursor_ = 0;
  total_ = 0;
  phase_ = 0;
  playing_ = nextNote();
  return playing_;
}

bool ToneGenerator::nextNote() {
  while (cursor_ < notes_.size() && (notes_[cursor_] == ',' || notes_[cursor_] == ' ')) ++cursor_;
  if (cursor_ >= notes_.size() || total_ >= kMaxSamples) return false;

  const int duration = number(notes_, cursor_, default_duration_);
  if (!validDuration(duration) || cursor_ >= notes_.size()) return false;
  static constexpr int kSemitones[] = {9, 11, 0, 2, 4, 5, 7};  // a..g, counted from c
  const char name = notes_[cursor_++];
  int semitone = -1;
  if (name >= 'a' && name <= 'g') {
    semitone = kSemitones[name - 'a'];
  } else if (name != 'p') {
    return false;
  }
  if (cursor_ < notes_.size() && notes_[cursor_] == '#') {
    ++semitone;
    ++cursor_;
  }
  const auto dotted = [&] {
    if (cursor_ >= notes_.size() || notes_[cursor_] != '.') return false;
    ++cursor_;
    return true;
  };
  bool dot = dotted();
  const int octave = number(notes_, cursor_, default_octave_);
  dot |= dotted();
  if (octave < 3 || octave > 8) return false;

  note_length_ = static_cast<size_t>(4 * 60 * kSampleRate / bpm_ / duration);
  if (dot) note_length_ += note_length_ / 2;
  note_position_ = 0;
  total_ += note_length_;
  if (semitone < 0) {
    increment_ = 0;
  } else {
    const float from_a4 = static_cast<float>((octave - 4) * 12 + semitone - 9);
    increment_ = 440.0f * std::pow(2.0f, from_a4 / 12) / static_cast<float>(kSampleRate);
  }
  return true;
}

void ToneGenerator::render(float* mix, size_t count, float gain) {
  for (size_t i = 0; i < count && playing_; ++i) {
    if (increment_ > 0) {
      const size_t edge = std::min(note_position_, note_length_ - note_position_);
      const float envelope = edge < kFade ? static_cast<float>(edge) / kFade : 1.0f;
      const float s = std::sin(2 * kPi * phase_);
      const float c = std::cos(2 * kPi * phase_);
      // A little of the second and third harmonic (as multiple-angle identities) lets a small
      // speaker carry low notes.
      const float wave = (s + 0.4f * (2 * s * c) + 0.2f * (3 * s - 4 * s * s * s)) * 0.6f;
      mix[i] += wave * envelope * gain;
      phase_ += increment_;
      phase_ -= std::floor(phase_);
    }
    if (++note_position_ >= note_length_) playing_ = nextNote();
  }
}

}  // namespace furby
