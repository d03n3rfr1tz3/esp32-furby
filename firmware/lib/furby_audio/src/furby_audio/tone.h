// Jingles and diagnostic tones from RTTTL text, without any audio files (F-40).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace furby {

class ToneGenerator {
 public:
  // Starts a melody such as "ding:d=8,o=6,b=180:c,e,g". False if it does not parse; at most
  // one minute is ever played.
  bool start(const std::string& rtttl);
  void stop() { playing_ = false; }
  bool playing() const { return playing_; }

  // Adds the melody to `mix` (full scale is 1).
  void render(float* mix, size_t count, float gain);

 private:
  bool nextNote();

  std::string notes_;
  size_t cursor_ = 0;
  int default_duration_ = 4;
  int default_octave_ = 6;
  int bpm_ = 63;
  bool playing_ = false;
  float phase_ = 0;
  float increment_ = 0;  // 0 is a pause
  size_t note_length_ = 0;
  size_t note_position_ = 0;
  size_t total_ = 0;
};

namespace jingles {
inline constexpr const char* kReady = "ready:d=16,o=6,b=180:c,e,g,8c7";
inline constexpr const char* kListening = "listen:d=32,o=6,b=200:e,g";
inline constexpr const char* kError = "error:d=8,o=5,b=160:e,c";
inline constexpr const char* kTimer = "timer:d=16,o=6,b=140:c,p,c,p,c,4p,c,p,c,p,c,4p,c,p,c,p,c";
inline constexpr const char* kTest = "test:d=4,o=5,b=120:a,a6";
}  // namespace jingles

}  // namespace furby
