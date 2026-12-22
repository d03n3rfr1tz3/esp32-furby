#include "furby_policy/policy.h"

#include <algorithm>

namespace furby {

void Policy::configure(const Settings& settings) {
  quiet_ = settings.quiet;
  eyes_ = settings.eyes;
  audio_ = settings.audio;
  unprompted_gap_ = static_cast<Millis>(quiet_.undocked_speech_gap_s) * 1000;
}

void Policy::update(Millis now, const LocalTime& time, bool docked) {
  now_ = now;
  time_ = time;
  docked_ = docked;
  if (last_unprompted_.expired(now)) last_unprompted_.cancel();
  if (manual_volume_.has_value() && scheduledVolume() != manual_replaces_) manual_volume_.reset();
}

// Windows may span midnight; equal ends mean "never".
bool Policy::inWindow(int32_t from, int32_t to, bool when_unknown) const {
  if (!quiet_.enabled) return true;
  if (!time_.valid) return when_unknown;
  const int32_t minute = time_.minute_of_day;
  return from <= to ? minute >= from && minute < to : minute >= from || minute < to;
}

int Policy::scheduledVolume() const {
  const bool by_day = quiet_.unknown_time == UnknownTime::kDay;
  if (inWindow(quiet_.day_from, quiet_.day_to, by_day)) return quiet_.volume_day_pct;
  if (inWindow(quiet_.shoulder_from, quiet_.shoulder_to, by_day)) {
    return quiet_.volume_shoulder_pct;
  }
  return quiet_.volume_night_pct;
}

void Policy::setVolume(int percent) {
  manual_volume_ = std::clamp(percent, 0, 100);
  manual_replaces_ = scheduledVolume();
}

int Policy::volume() const {
  const int wanted = manual_volume_.value_or(scheduledVolume());
  if (wanted == 0) return 0;  // muted
  return std::clamp<int>(wanted, audio_.volume_min_pct, audio_.volume_max_pct);
}

bool Policy::speechHours() const {
  return inWindow(quiet_.speech_from, quiet_.speech_to, quiet_.unknown_time == UnknownTime::kDay);
}

Verdict Policy::decide(Occasion occasion) const {
  Verdict verdict;
  if (occasion == Occasion::kAlarm) {
    verdict.speech = verdict.motor = true;
    verdict.volume_pct = std::max<int>(quiet_.volume_alarm_pct, volume());
    verdict.eyes = 1;
    return verdict;
  }
  const bool by_day = quiet_.unknown_time == UnknownTime::kDay;
  const bool speech_hours = speechHours();
  verdict.motor = inWindow(quiet_.motor_from, quiet_.motor_to, by_day);
  verdict.volume_pct = volume();
  const float full = static_cast<float>(eyes_.brightness_pct) / 100.0f;
  const float night = static_cast<float>(eyes_.night_pct) / 100.0f;
  if (occasion == Occasion::kDirect) {
    verdict.speech = true;
    // At night the eyes are the only feedback left, so they have to stay visible even when they
    // cannot be dimmed.
    verdict.eyes = speech_hours || !eyes_.pwm_usable ? full : night;
  } else {
    verdict.speech = speech_hours && (docked_ || !last_unprompted_.armed());
    verdict.eyes = speech_hours ? full : (eyes_.pwm_usable ? night : 0);
  }
  return verdict;
}

}  // namespace furby
