// Microphones and speakers behind two small interfaces (HW-D2, HW-D3).
//
// PDM microphones, continuous ADC sampling and the internal DAC all need the same peripheral of
// the ESP32 classic (I2S0). Together with the missing echo cancellation that settles the design:
// the audio task either listens or plays, never both, and every combination of parts works.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "furby_config/settings.h"
#include "hal/board.h"

class Microphone {
 public:
  virtual ~Microphone() = default;
  virtual bool start() = 0;
  virtual void stop() = 0;
  // Blocks until `count` samples at furby::kSampleRate have arrived. False on failure.
  virtual bool read(int16_t* samples, size_t count) = 0;
};

class Speaker {
 public:
  virtual ~Speaker() = default;
  virtual bool start() = 0;
  virtual void stop() = 0;
  // Blocks until the samples are queued.
  virtual bool write(const int16_t* samples, size_t count) = 0;
};

struct AudioDevices {
  std::unique_ptr<Microphone> microphone;  // null when none is configured
  std::unique_ptr<Speaker> speaker;
};

AudioDevices createAudioDevices(const furby::Settings& settings, SharedAdc& shared_adc);
