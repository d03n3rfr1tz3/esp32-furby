#include <unity.h>

#include <vector>

#include "furby_core/random.h"
#include "furby_ir/codec.h"

using namespace furby;

namespace {

const Settings::Ir kTiming;

std::vector<IrPulse> pulses(const IrFrame& frame) {
  return {frame.pulses.begin(), frame.pulses.begin() + frame.count};
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_all_sixteen_messages_round_trip() {
  for (int n = 0; n < kIrMessages; ++n) {
    const IrFrame frame = encodeIr(n, kTiming);
    TEST_ASSERT_EQUAL_MESSAGE(14, frame.count, "every frame has 14 marks");
    const auto decoded = decodeIr(frame.pulses.data(), frame.count, kTiming);
    TEST_ASSERT_TRUE(decoded.has_value());
    TEST_ASSERT_EQUAL(n, *decoded);
  }
}

// The two frames documented in docs/FSD.md Appendix A3, as raw mark/gap timings.
void test_the_documented_raw_frames_match() {
  const uint16_t message2[] = {275, 275, 275, 275, 275, 850, 275, 275, 275, 275, 275, 850, 275, 850,
                               275, 275, 275, 275, 275, 850, 275, 275, 275, 275, 275, 275, 275};
  const uint16_t message8[] = {275, 275, 275, 275, 275, 850, 275, 850, 275, 850, 275, 275, 275, 275,
                               275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275};
  const struct {
    int number;
    const uint16_t* raw;
  } cases[] = {{2, message2}, {8, message8}};
  for (const auto& c : cases) {
    const IrFrame frame = encodeIr(c.number, kTiming);
    for (size_t i = 0; i < frame.count; ++i) {
      TEST_ASSERT_EQUAL(c.raw[2 * i], frame.pulses[i].mark_us);
      if (i + 1 < frame.count) TEST_ASSERT_EQUAL(c.raw[2 * i + 1], frame.pulses[i].gap_us);
    }
  }
}

void test_jitter_and_a_noisy_start_are_tolerated() {
  Random random(3);
  for (int round = 0; round < 500; ++round) {
    const int n = round % kIrMessages;
    std::vector<IrPulse> capture = {{120, 4000}};
    for (IrPulse p : pulses(encodeIr(n, kTiming))) {
      p.mark_us = static_cast<uint16_t>(p.mark_us + random.between(0, 160) - 80);
      if (p.gap_us != 0) p.gap_us = static_cast<uint16_t>(p.gap_us + random.between(0, 160) - 80);
      capture.push_back(p);
    }
    const auto decoded = decodeIr(capture.data(), capture.size(), kTiming);
    TEST_ASSERT_TRUE(decoded.has_value());
    TEST_ASSERT_EQUAL(n, *decoded);
  }
}

void test_glitches_are_ignored() {
  const Settings::Ir timing;
  const IrFrame frame = encodeIr(9, timing);
  const auto us = [](int value) { return static_cast<uint16_t>(value); };
  for (size_t at = 0; at < frame.count; ++at) {
    std::vector<IrPulse> torn;
    std::vector<IrPulse> spiky;
    for (size_t i = 0; i < frame.count; ++i) {
      const IrPulse pulse = frame.pulses[i];
      if (i == at) {
        torn.push_back({us(pulse.mark_us / 2), 8});
        torn.push_back({us(pulse.mark_us / 2 - 8), pulse.gap_us});
        spiky.push_back({pulse.mark_us, us(pulse.gap_us == 0 ? 90 : pulse.gap_us / 2)});
        spiky.push_back({8, us(pulse.gap_us == 0 ? 0 : pulse.gap_us / 2 - 8)});
      } else {
        torn.push_back(pulse);
        spiky.push_back(pulse);
      }
    }
    TEST_ASSERT_EQUAL(9, decodeIr(torn.data(), torn.size(), timing).value_or(-1));
    TEST_ASSERT_EQUAL(9, decodeIr(spiky.data(), spiky.size(), timing).value_or(-1));
  }
}

void test_a_flipped_bit_is_rejected() {
  for (int n = 0; n < kIrMessages; ++n) {
    for (int flip = 1; flip < 9; ++flip) {
      const int byte = (((~n & 15) << 4) | n) ^ (1 << (flip - 1));
      const int bits = byte << 1 | 1;
      std::vector<IrPulse> capture;
      for (int b = 0; b < 9; ++b) {
        if ((bits >> b & 1) != 0) {
          capture.push_back({275, 275});
          capture.push_back({275, 275});
        } else {
          capture.push_back({275, 850});
        }
      }
      capture.back().gap_us = 0;
      TEST_ASSERT_FALSE(decodeIr(capture.data(), capture.size(), kTiming).has_value());
    }
  }
}

void test_household_remotes_are_rejected() {
  Random random(99);
  // NEC: 9 ms leader, 32 bits of 560/560 or 560/1690. RC5: 889 us half bits.
  for (int round = 0; round < 2000; ++round) {
    std::vector<IrPulse> nec = {{9000, 4500}};
    for (int i = 0; i < 32; ++i) {
      nec.push_back({560, static_cast<uint16_t>(random.between(0, 1) != 0 ? 1690 : 565)});
    }
    nec.push_back({560, 0});
    TEST_ASSERT_FALSE(decodeIr(nec.data(), nec.size(), kTiming).has_value());
    std::vector<IrPulse> rc5;
    for (int i = 0; i < 14; ++i) {
      rc5.push_back({static_cast<uint16_t>(random.between(0, 1) != 0 ? 889 : 1778),
                     static_cast<uint16_t>(random.between(0, 1) != 0 ? 889 : 1778)});
    }
    rc5.back().gap_us = 0;
    TEST_ASSERT_FALSE(decodeIr(rc5.data(), rc5.size(), kTiming).has_value());
  }
}

void test_random_input_never_crashes() {
  Random random(5);
  for (int round = 0; round < 20000; ++round) {
    std::vector<IrPulse> noise(random.between(0, 40));
    for (IrPulse& p : noise) {
      p = {static_cast<uint16_t>(random.next()), static_cast<uint16_t>(random.next() % 1500)};
    }
    decodeIr(noise.data(), noise.size(), kTiming);
  }
}

void test_six_repeats_are_one_event() {
  IrDeduplicator dedupe;
  int events = 0;
  uint32_t now = 1000;
  for (int i = 0; i < kIrRepeats; ++i) events += dedupe.isNew(5, now += 93) ? 1 : 0;
  TEST_ASSERT_EQUAL(1, events);
  TEST_ASSERT_TRUE(dedupe.isNew(6, now + 10));
  TEST_ASSERT_TRUE(dedupe.isNew(6, now + 2000));
}

void test_names_round_trip() {
  for (int n = 0; n < kIrMessages; ++n) TEST_ASSERT_EQUAL(n, *irMessageFromName(irMessageName(n)));
  TEST_ASSERT_FALSE(irMessageFromName("nope").has_value());
  TEST_ASSERT_EQUAL_STRING("invalid", irMessageName(16));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_all_sixteen_messages_round_trip);
  RUN_TEST(test_the_documented_raw_frames_match);
  RUN_TEST(test_jitter_and_a_noisy_start_are_tolerated);
  RUN_TEST(test_glitches_are_ignored);
  RUN_TEST(test_a_flipped_bit_is_rejected);
  RUN_TEST(test_household_remotes_are_rejected);
  RUN_TEST(test_random_input_never_crashes);
  RUN_TEST(test_six_repeats_are_one_event);
  RUN_TEST(test_names_round_trip);
  return UNITY_END();
}
