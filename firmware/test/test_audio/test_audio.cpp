#include <unity.h>

#include <cmath>
#include <vector>

#include "furby_audio/capture.h"
#include "furby_audio/converters.h"
#include "furby_audio/mic_chain.h"
#include "furby_audio/playback.h"
#include "furby_audio/resampler.h"
#include "furby_audio/tone.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

std::vector<int16_t> sine(float hz, float amplitude, size_t count, int rate = kSampleRate) {
  std::vector<int16_t> out(count);
  for (size_t i = 0; i < count; ++i) {
    out[i] = static_cast<int16_t>(amplitude *
                                  std::sin(2 * 3.14159265 * hz * static_cast<double>(i) / rate));
  }
  return out;
}

float rms(const std::vector<int16_t>& s, size_t from = 0) {
  double sum = 0;
  for (size_t i = from; i < s.size(); ++i) sum += static_cast<double>(s[i]) * s[i];
  return static_cast<float>(std::sqrt(sum / static_cast<double>(s.size() - from)));
}

int peak(const std::vector<int16_t>& s, size_t from = 0) {
  int top = 0;
  for (size_t i = from; i < s.size(); ++i) top = std::max(top, std::abs(static_cast<int>(s[i])));
  return top;
}

const uint8_t* bytes(const std::vector<int16_t>& s) {
  return reinterpret_cast<const uint8_t*>(s.data());
}

// Runs the audio task until the stream is over, feeding `pcm` whenever there is room.
std::vector<int16_t> playAll(Playback& playback, const std::vector<int16_t>& pcm, size_t chunk) {
  std::vector<int16_t> heard;
  const size_t total = pcm.size() * 2;
  size_t sent = 0;
  int16_t block[kBlockSamples];
  for (int i = 0; i < 10000 && playback.speaking(); ++i) {
    for (int burst = 0; burst < 16 && sent < total; ++burst) {
      const size_t used = playback.writeSpeech(bytes(pcm) + sent, std::min(chunk, total - sent));
      if (used == 0) break;
      sent += used;
    }
    if (sent == total) playback.endSpeech();
    playback.render(block, kBlockSamples);
    heard.insert(heard.end(), block, block + kBlockSamples);
  }
  TEST_ASSERT_EQUAL(total, sent);
  return heard;
}

}  // namespace

void test_highpass_removes_rumble_and_keeps_speech() {
  MicChain chain;
  chain.configure(250, 0);
  auto rumble = sine(50, 4000, 16000);
  chain.process(rumble.data(), rumble.size());
  TEST_ASSERT_LESS_THAN_FLOAT(4000 * 0.707f * 0.06f, rms(rumble, 4000));
  chain.reset();
  auto speech = sine(1000, 4000, 16000);
  chain.process(speech.data(), speech.size());
  TEST_ASSERT_FLOAT_WITHIN(150, 4000 * 0.707f, rms(speech, 4000));
}

void test_gain_raises_quiet_speech() {
  MicChain chain;
  chain.configure(250, 30);
  auto quiet = sine(1000, 100, 16000);
  chain.process(quiet.data(), quiet.size());
  TEST_ASSERT_FLOAT_WITHIN(150, 100 * 0.707f * 31.6f, rms(quiet, 4000));
}

void test_limiter_keeps_loud_speech_below_the_ceiling() {
  MicChain chain;
  chain.configure(250, 42);
  // Silence, then someone shouts into the microphone: the hardest case is the first peak.
  std::vector<int16_t> signal(8000, 0);
  const auto shout = sine(800, 20000, 16000);
  signal.insert(signal.end(), shout.begin(), shout.end());
  chain.process(signal.data(), signal.size());
  TEST_ASSERT_LESS_THAN(9200, peak(signal, 8000 + 800));
  TEST_ASSERT_GREATER_THAN(7000, peak(signal, 16000));
}

void test_level_readout_follows_the_input() {
  MicChain chain;
  chain.configure(250, 36);
  std::vector<int16_t> silence(512, 0);
  chain.process(silence.data(), silence.size());
  TEST_ASSERT_EQUAL_FLOAT(kDbFloor, chain.levelDb());
  auto loud = sine(1000, 16384, 5120);
  chain.process(loud.data(), loud.size());
  TEST_ASSERT_FLOAT_WITHIN(0.5f, -9.03f, chain.levelDb());
}

void test_resampler_preserves_pitch_and_level() {
  for (const int rate : {8000, 16000, 22050, 24000, 44100, 48000}) {
    Resampler resampler;
    TEST_ASSERT_TRUE(resampler.begin(rate));
    const auto in = sine(1000, 10000, static_cast<size_t>(rate), rate);
    std::vector<int16_t> out(17000);
    size_t consumed = 0;
    size_t produced = 0;
    while (consumed < in.size()) {  // in awkward pieces, as the network delivers them
      const auto p = resampler.process(&in[consumed], std::min<size_t>(77, in.size() - consumed),
                                       &out[produced], 50);
      consumed += p.consumed;
      produced += p.produced;
    }
    TEST_ASSERT_INT_WITHIN(8, 16000, produced);
    out.resize(produced);
    TEST_ASSERT_FLOAT_WITHIN(120, 7071, rms(out, 1000));
    int crossings = 0;
    for (size_t i = 1000; i < out.size(); ++i) crossings += (out[i - 1] < 0 && out[i] >= 0) ? 1 : 0;
    TEST_ASSERT_INT_WITHIN(3, 937, crossings);
  }
}

void test_resampler_suppresses_aliases() {
  Resampler resampler;
  resampler.begin(22050);
  const auto in = sine(10000, 10000, 22050, 22050);  // cannot exist at 16 kHz
  std::vector<int16_t> out(17000);
  out.resize(resampler.process(in.data(), in.size(), out.data(), out.size()).produced);
  TEST_ASSERT_LESS_THAN_FLOAT(100, rms(out, 1000));
}

void test_resampler_refuses_unsupported_rates() {
  Resampler resampler;
  TEST_ASSERT_FALSE(resampler.begin(0));
  TEST_ASSERT_FALSE(resampler.begin(96000));
}

void test_speech_plays_completely_whatever_the_chunk_size() {
  for (const size_t chunk : {1U, 3U, 7U, 2048U}) {
    Playback playback;
    playback.setVolume(100);
    TEST_ASSERT_TRUE(playback.beginSpeech({22050, 2, 1}));
    TEST_ASSERT_TRUE(playback.speaking());
    const auto pcm = sine(500, 10000, chunk < 2048 ? 600 : 44100, 22050);
    const auto heard = playAll(playback, pcm, chunk);
    TEST_ASSERT_FALSE(playback.speaking());
    double energy = 0;
    for (const int16_t s : heard) energy += static_cast<double>(s) * s;
    const double expected = 0.5 * 1e8 * static_cast<double>(pcm.size()) * 16000 / 22050;
    TEST_ASSERT_FLOAT_WITHIN(0.12f, 1.0f, static_cast<float>(energy / expected));
    TEST_ASSERT_EQUAL(0, playback.underruns());
  }
}

void test_stereo_is_mixed_down() {
  Playback playback;
  playback.setVolume(100);
  playback.beginSpeech({16000, 2, 2});
  std::vector<int16_t> pcm(16000);
  for (size_t i = 0; i < pcm.size(); i += 2) {
    pcm[i] = 8000;
    pcm[i + 1] = 4000;
  }
  const auto heard = playAll(playback, pcm, 1023);
  TEST_ASSERT_INT_WITHIN(2, 6000, peak(heard));
}

void test_writer_is_held_back_when_the_buffer_is_full() {
  Playback playback;
  int16_t block[kBlockSamples];
  playback.beginSpeech({16000, 2, 1});
  const std::vector<int16_t> pcm(40000, 1000);
  TEST_ASSERT_EQUAL(0, playback.writeSpeech(bytes(pcm), 100));  // the audio task comes first
  playback.render(block, kBlockSamples);
  const size_t used = playback.writeSpeech(bytes(pcm), pcm.size() * 2);
  TEST_ASSERT_GREATER_THAN(15000, used);
  TEST_ASSERT_LESS_THAN(16001, used);
  TEST_ASSERT_EQUAL(0, playback.writeSpeech(bytes(pcm), 100));
}

void test_abort_silences_at_once_and_a_new_stream_starts_clean() {
  Playback playback;
  playback.setVolume(100);
  int16_t block[kBlockSamples];
  const std::vector<int16_t> old_pcm(8000, 9000);
  playback.beginSpeech({16000, 2, 1});
  playback.render(block, kBlockSamples);
  playback.writeSpeech(bytes(old_pcm), old_pcm.size() * 2);
  for (int i = 0; i < 4; ++i) playback.render(block, kBlockSamples);
  TEST_ASSERT_INT_WITHIN(2, 9000, block[100]);

  playback.abortSpeech();
  TEST_ASSERT_EQUAL(100, playback.writeSpeech(bytes(old_pcm), 100));  // swallowed
  playback.render(block, kBlockSamples);
  TEST_ASSERT_EQUAL(0, block[100]);
  TEST_ASSERT_TRUE(playback.speaking());

  TEST_ASSERT_TRUE(playback.beginSpeech({16000, 2, 1}));  // before the old one ran out
  const auto heard = playAll(playback, std::vector<int16_t>(4000, 3000), 1000);
  TEST_ASSERT_INT_WITHIN(2, 3000, peak(heard));
}

void test_restart_in_the_middle_of_a_stream_drops_the_old_audio() {
  Playback playback;
  playback.setVolume(100);
  int16_t block[kBlockSamples];
  const std::vector<int16_t> old_pcm(8000, 9000);
  playback.beginSpeech({16000, 2, 1});
  playback.render(block, kBlockSamples);
  playback.writeSpeech(bytes(old_pcm), old_pcm.size() * 2);
  playback.render(block, kBlockSamples);
  playback.beginSpeech({16000, 2, 1});
  const auto heard = playAll(playback, std::vector<int16_t>(4000, 3000), 1000);
  TEST_ASSERT_INT_WITHIN(2, 3000, peak(heard));
}

void test_underrun_rebuffers_instead_of_stuttering() {
  Playback playback;
  playback.setVolume(100);
  int16_t block[kBlockSamples];
  const std::vector<int16_t> pcm(4000, 5000);
  playback.beginSpeech({16000, 2, 1});
  playback.render(block, kBlockSamples);
  playback.writeSpeech(bytes(pcm), 8000);
  for (int i = 0; i < 20; ++i) playback.render(block, kBlockSamples);
  TEST_ASSERT_EQUAL(1, playback.underruns());
  TEST_ASSERT_TRUE(playback.speaking());
  playback.writeSpeech(bytes(pcm), 2000);  // too little to resume
  playback.render(block, kBlockSamples);
  TEST_ASSERT_EQUAL(0, block[0]);
  playback.writeSpeech(bytes(pcm), 8000);
  playback.render(block, kBlockSamples);
  TEST_ASSERT_INT_WITHIN(2, 5000, block[0]);
}

void test_volume_and_mute_take_effect_within_one_block() {
  Playback playback;
  int16_t block[2 * kBlockSamples];
  const std::vector<int16_t> pcm(16000, 10000);
  playback.setVolume(100);
  playback.beginSpeech({16000, 2, 1});
  playback.render(block, kBlockSamples);
  playback.writeSpeech(bytes(pcm), pcm.size() * 2);
  playback.render(block, 2 * kBlockSamples);
  TEST_ASSERT_INT_WITHIN(2, 10000, block[2 * kBlockSamples - 1]);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.25f, playback.loudness());
  playback.setVolume(0);
  playback.render(block, 2 * kBlockSamples);
  TEST_ASSERT_EQUAL(0, block[2 * kBlockSamples - 1]);
  playback.render(block, kBlockSamples);
  TEST_ASSERT_EQUAL_FLOAT(0, playback.loudness());  // a muted Furby keeps its mouth shut
}

void test_unsupported_formats_are_refused() {
  Playback playback;
  TEST_ASSERT_FALSE(playback.beginSpeech({16000, 4, 1}));
  TEST_ASSERT_FALSE(playback.beginSpeech({16000, 2, 6}));
  TEST_ASSERT_FALSE(playback.beginSpeech({1, 2, 1}));
  TEST_ASSERT_FALSE(playback.speaking());
}

void test_jingle_plays_alone_and_ducks_under_speech() {
  Playback playback;
  playback.setVolume(100);
  int16_t block[kBlockSamples];
  TEST_ASSERT_FALSE(playback.render(block, kBlockSamples));
  playback.playJingle("t:d=1,o=5,b=60:a");
  std::vector<int16_t> alone;
  for (int i = 0; i < 10; ++i) {
    TEST_ASSERT_TRUE(playback.render(block, kBlockSamples));
    alone.insert(alone.end(), block, block + kBlockSamples);
  }
  TEST_ASSERT_GREATER_THAN(8000, peak(alone));

  playback.beginSpeech({16000, 2, 1});
  playback.render(block, kBlockSamples);
  const std::vector<int16_t> silence(8000, 0);
  playback.writeSpeech(bytes(silence), silence.size() * 2);
  playback.render(block, kBlockSamples);
  playback.render(block, kBlockSamples);
  TEST_ASSERT_LESS_THAN(5000, peak({block, block + kBlockSamples}));
}

void test_rtttl_timing_and_pitch() {
  ToneGenerator tone;
  TEST_ASSERT_TRUE(tone.start("test:d=4,o=4,b=120:a,p,8a5"));  // 0.5 s, 0.5 s, 0.25 s
  std::vector<float> mix(30000, 0.0f);
  tone.render(mix.data(), mix.size(), 1.0f);
  TEST_ASSERT_FALSE(tone.playing());
  const auto crossings = [&](size_t from, size_t to) {
    int n = 0;
    for (size_t i = from + 1; i < to; ++i) n += (mix[i - 1] < 0 && mix[i] >= 0) ? 1 : 0;
    return n;
  };
  TEST_ASSERT_INT_WITHIN(2, 220, crossings(0, 8000));
  TEST_ASSERT_EQUAL(0, crossings(8001, 15999));
  TEST_ASSERT_INT_WITHIN(2, 220, crossings(16000, 20000));
  TEST_ASSERT_EQUAL_FLOAT(0, mix[20100]);
}

void test_rtttl_rejects_nonsense() {
  ToneGenerator tone;
  for (const char* text : {"", "x", "x:d=4", "x:d=3:c", "x:d=4,b=1:c", "x:q=1:c", "x::", "x::h",
                           "x::c9", "x::0c", "x::99999999999999999c"}) {
    TEST_ASSERT_FALSE_MESSAGE(tone.start(text), text);
  }
  for (const char* jingle :
       {jingles::kReady, jingles::kListening, jingles::kError, jingles::kTimer, jingles::kTest}) {
    TEST_ASSERT_TRUE_MESSAGE(tone.start(jingle), jingle);
  }
}

void test_the_end_of_a_jingle_leaves_the_speaker_before_it_is_switched_off() {
  Playback playback;
  playback.setVolume(100);
  int16_t block[kBlockSamples];
  playback.playJingle("t:d=32,o=5,b=200:a");
  int blocks = 0;
  int last_loud = 0;
  while (playback.render(block, kBlockSamples)) {
    ++blocks;
    if (peak(std::vector<int16_t>(block, block + kBlockSamples)) > 100) last_loud = blocks;
  }
  // The drivers queue four blocks.
  TEST_ASSERT_GREATER_OR_EQUAL(4, blocks - last_loud);
  TEST_ASSERT_LESS_THAN(10, blocks - last_loud);
}

void test_capture_only_queues_while_active() {
  Capture capture;
  capture.configure(250, 0);
  auto block = sine(1000, 5000, kBlockSamples);
  capture.feed(block.data(), block.size());
  TEST_ASSERT_EQUAL(0, capture.available());
  TEST_ASSERT_GREATER_THAN_FLOAT(-30, capture.levelDb());  // the level works all the time
  capture.start();
  for (int i = 0; i < 100; ++i) capture.feed(block.data(), block.size());
  TEST_ASSERT_GREATER_THAN(0, capture.overruns());
  int16_t out[100];
  TEST_ASSERT_EQUAL(100, capture.read(out, 100));
  capture.start();
  TEST_ASSERT_EQUAL(0, capture.available());
}

void test_dac_shaping_keeps_what_eight_bits_would_lose() {
  DacShaper shaper;
  double sum = 0;
  for (int i = 0; i < 10000; ++i) sum += shaper.convert(100) * 256.0 + 128 - 32768;
  TEST_ASSERT_FLOAT_WITHIN(2, 100, static_cast<float>(sum / 10000));
  TEST_ASSERT_EQUAL(255, shaper.convert(32767));
  for (int i = 0; i < 5; ++i) shaper.convert(-32768);
  TEST_ASSERT_LESS_THAN(2, shaper.convert(-32768));
}

void test_half_rate_filter() {
  const auto run = [](float hz) {
    HalfRate half;
    std::vector<int16_t> out;
    for (const int16_t s : sine(hz, 10000, 32000, 32000)) {
      int16_t value;
      if (half.push(s, value)) out.push_back(value);
    }
    TEST_ASSERT_EQUAL(16000, out.size());
    return rms(out, 100);
  };
  TEST_ASSERT_FLOAT_WITHIN(200, 7071, run(1000));
  TEST_ASSERT_FLOAT_WITHIN(400, 7071, run(4000));
  TEST_ASSERT_LESS_THAN_FLOAT(200, run(13000));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_highpass_removes_rumble_and_keeps_speech);
  RUN_TEST(test_gain_raises_quiet_speech);
  RUN_TEST(test_limiter_keeps_loud_speech_below_the_ceiling);
  RUN_TEST(test_level_readout_follows_the_input);
  RUN_TEST(test_resampler_preserves_pitch_and_level);
  RUN_TEST(test_resampler_suppresses_aliases);
  RUN_TEST(test_resampler_refuses_unsupported_rates);
  RUN_TEST(test_speech_plays_completely_whatever_the_chunk_size);
  RUN_TEST(test_stereo_is_mixed_down);
  RUN_TEST(test_writer_is_held_back_when_the_buffer_is_full);
  RUN_TEST(test_abort_silences_at_once_and_a_new_stream_starts_clean);
  RUN_TEST(test_restart_in_the_middle_of_a_stream_drops_the_old_audio);
  RUN_TEST(test_underrun_rebuffers_instead_of_stuttering);
  RUN_TEST(test_volume_and_mute_take_effect_within_one_block);
  RUN_TEST(test_unsupported_formats_are_refused);
  RUN_TEST(test_jingle_plays_alone_and_ducks_under_speech);
  RUN_TEST(test_rtttl_timing_and_pitch);
  RUN_TEST(test_rtttl_rejects_nonsense);
  RUN_TEST(test_the_end_of_a_jingle_leaves_the_speaker_before_it_is_switched_off);
  RUN_TEST(test_capture_only_queues_while_active);
  RUN_TEST(test_dac_shaping_keeps_what_eight_bits_would_lose);
  RUN_TEST(test_half_rate_filter);
  return UNITY_END();
}
