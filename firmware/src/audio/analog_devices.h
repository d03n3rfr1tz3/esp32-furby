// The internal converters: an electret with preamplifier on ADC1, and the 8-bit DAC.
#pragma once

#include <memory>

#include "audio/drivers.h"

std::unique_ptr<Microphone> makeAnalogMicrophone(const furby::Settings& settings,
                                                 SharedAdc& shared_adc);
std::unique_ptr<Speaker> makeDacSpeaker(const furby::Settings& settings);
