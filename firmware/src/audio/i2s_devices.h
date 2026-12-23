// Digital parts on I2S: MEMS microphones (standard or PDM) and class-D amplifiers.
#pragma once

#include <driver/i2s_common.h>

#include <memory>

#include "audio/drivers.h"

// Microphone and amplifier may share the bit and word clock, so they share one full-duplex port.
// The clocks run from start-up on; the amplifier hears silence while nothing is played.
class I2sPort {
 public:
  static std::shared_ptr<I2sPort> create(const furby::Settings& settings);
  ~I2sPort();

  i2s_chan_handle_t rx = nullptr;
  i2s_chan_handle_t tx = nullptr;
};

std::unique_ptr<Microphone> makeI2sMicrophone(std::shared_ptr<I2sPort> port, bool right_channel);
std::unique_ptr<Speaker> makeI2sSpeaker(std::shared_ptr<I2sPort> port);
std::unique_ptr<Microphone> makePdmMicrophone(const furby::Settings& settings);
