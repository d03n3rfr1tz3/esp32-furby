// The one task that owns the audio hardware. It plays while there is something to hear and
// listens otherwise (see audio/drivers.h for why it never does both).
#pragma once

#include "furby_audio/capture.h"
#include "furby_audio/playback.h"
#include "furby_config/settings.h"
#include "hal/board.h"

namespace audio_task {

void start(const furby::Settings& settings, furby::Capture& capture, furby::Playback& playback,
           SharedAdc& shared_adc);

bool microphoneWorks();
bool speakerWorks();
// Longest time spent on one block of signal processing, in microseconds, since the last reset. A
// block lasts 16000 us.
uint32_t worstBlockUs();
void resetWorstBlock();

}  // namespace audio_task
