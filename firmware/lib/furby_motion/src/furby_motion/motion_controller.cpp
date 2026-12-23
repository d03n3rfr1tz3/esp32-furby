#include "furby_motion/motion_controller.h"

#include <algorithm>
#include <cstdlib>

#include "furby_core/log.h"

namespace furby {
namespace {

constexpr const char* kTag = "motion";
constexpr Millis kPauseMs = 1000;        // rest after the continuous run limit
constexpr Millis kMaxDeadTimeMs = 300;   // reverse anyway if the encoder never goes quiet
constexpr Millis kRehomeDelayMs = 3000;  // let the gearbox rest after a fault
constexpr int kMaxCorrections = 2;
constexpr float kMeasureTolerance = 0.25f;  // measured vs. configured steps per revolution

}  // namespace

const char* toString(MotionState state) {
  switch (state) {
    case MotionState::kDisabled:
      return "disabled";
    case MotionState::kIdle:
      return "idle";
    case MotionState::kHoming:
      return "homing";
    case MotionState::kMoving:
      return "moving";
    case MotionState::kFault:
      return "fault";
  }
  return "?";
}

const char* toString(MotionFault fault) {
  switch (fault) {
    case MotionFault::kNone:
      return "none";
    case MotionFault::kStall:
      return "stall";
    case MotionFault::kSyncMissing:
      return "sync_missing";
    case MotionFault::kLostPosition:
      return "lost_position";
  }
  return "?";
}

MotionController::MotionController(MotorDriver& motor, CamSensor& sensor)
    : motor_(motor), sensor_(sensor) {
  motor_.coast();
}

void MotionController::configure(const Settings::Motion& config) {
  const bool geometry_changed =
      config.steps_per_rev != config_.steps_per_rev || config.inverted != config_.inverted;
  const bool enable = config.enabled && status_.state == MotionState::kDisabled;
  config_ = config;
  const Millis window = static_cast<Millis>(config.window_s) * 1000;
  budget_.configure(window, static_cast<Millis>(config.window_max_ms));
  undocked_budget_.configure(window, static_cast<Millis>(config.window_max_undocked_ms));

  if (!config.enabled || geometry_changed) {
    motor_.coast();
    enter(Phase::kRest);
    rehome_timer_.cancel();
    status_.homed = false;
    status_.measured_steps = 0;
    steps_ = config.steps_per_rev;
    status_.state = config.enabled ? MotionState::kIdle : MotionState::kDisabled;
  }
  if (enable) {
    status_.state = MotionState::kIdle;
    status_.fault = MotionFault::kNone;
    steps_ = config.steps_per_rev;
    rehomes_left_ = config.auto_rehome;
  }
}

void MotionController::setDocked(bool docked) { docked_ = docked; }

void MotionController::tick(Millis now) {
  now_ = now;
  if (first_tick_) {
    first_tick_ = false;
    last_tick_ = now;
    last_edge_at_ = now;
    phase_start_ = now;
    last_reading_ = sensor_.read();
    return;
  }
  trackSensor();
  trackBudget();
  if (rehome_timer_.fire(now) && status_.state == MotionState::kFault) {
    --rehomes_left_;
    FURBY_LOGI(kTag, "homing again after a fault, %d attempts left", rehomes_left_);
    startHoming();
  }
  runPhase();
  last_tick_ = now;
}

void MotionController::trackSensor() {
  const CamSensor::Reading reading = sensor_.read();
  const int32_t delta = static_cast<int32_t>(reading.edges - last_reading_.edges);
  if (delta != 0) {
    status_.position = wrap(status_.position + delta * static_cast<int32_t>(direction_));
    leg_done_ += delta;
    last_edge_at_ = now_;
    silent_run_ = 0;
  }
  if (reading.sync_count != last_reading_.sync_count) onSync(reading);
  if (reading.sync_closed) {
    closed_seen_ = true;
    closed_seen_edges_ = reading.edges;
  }
  last_reading_ = reading;
}

// The zero point is the edge at which the switch closes while running forward. Running backward,
// it closes at the far end of its travel, so those events only serve to filter contact bounce.
void MotionController::onSync(const CamSensor::Reading& reading) {
  if (nearSync(reading.edges_at_sync)) return;  // contact bounce
  const int32_t since_previous = static_cast<int32_t>(reading.edges_at_sync - previous_sync_edges_);
  const bool had_previous = previous_sync_valid_;
  previous_sync_edges_ = reading.edges_at_sync;
  previous_sync_valid_ = true;
  if (direction_ != Direction::kForward) return;

  const int32_t since_sync = static_cast<int32_t>(reading.edges - reading.edges_at_sync);
  if (status_.state == MotionState::kHoming) {
    if (homing_step_ == HomingStep::kFindSync) {
      status_.position = wrap(since_sync);
      homing_step_ = HomingStep::kMeasure;
      leg_done_ = since_sync;
    } else if (homing_step_ == HomingStep::kMeasure && had_previous) {
      status_.measured_steps = since_previous;
      const float ratio =
          static_cast<float>(since_previous) / static_cast<float>(config_.steps_per_rev);
      if (ratio < 1 - kMeasureTolerance || ratio > 1 + kMeasureTolerance) {
        FURBY_LOGE(kTag, "measured %ld steps per revolution, configured are %ld",
                   static_cast<long>(since_previous), static_cast<long>(config_.steps_per_rev));
        raise(MotionFault::kLostPosition);
        return;
      }
      steps_ = since_previous;
      status_.position = wrap(since_sync);
      status_.homed = true;
      cutDrive();
    }
    return;
  }
  if (!status_.homed) return;
  const int32_t drift = shortestPath(0, wrap(status_.position - since_sync));
  if (drift == 0) return;
  if (std::abs(drift) > std::max<int32_t>(2 * config_.tolerance, 2)) {
    FURBY_LOGW(kTag, "sync switch closed %ld steps off", static_cast<long>(drift));
    raise(MotionFault::kLostPosition);
    return;
  }
  ++status_.resyncs;
  status_.position = wrap(since_sync);
  // The rest of the leg is measured in edges, so it has to follow the corrected position.
  if (has_target_ && phase_ == Phase::kDriving) leg_steps_ += drift;
}

void MotionController::trackBudget() {
  budget_.advance(now_);
  undocked_budget_.advance(now_);
  if (phase_ == Phase::kDriving) {
    const Millis run = elapsed(now_, last_tick_);
    silent_run_ += run;
    budget_.addRun(run);
    undocked_budget_.addRun(run);
  }
  status_.load = docked_ ? budget_.load() : std::max(budget_.load(), undocked_budget_.load());
  status_.window_used = budget_.used();
  status_.budget_available = mayRun();
}

void MotionController::runPhase() {
  switch (phase_) {
    case Phase::kRest:
      break;
    case Phase::kDeadTime:
      if ((standingStill(static_cast<Millis>(config_.dead_time_ms)) ||
           elapsed(now_, phase_start_) >= kMaxDeadTimeMs) &&
          mayRun()) {
        leg_done_ = 0;
        beginDrive();
      }
      break;
    case Phase::kPause:
      if (elapsed(now_, phase_start_) >= kPauseMs && mayRun()) beginDrive();
      break;
    case Phase::kDriving:
      drivingTick();
      break;
    case Phase::kSettling:
      if (standingStill(static_cast<Millis>(config_.settle_ms))) onSettled();
      break;
  }
}

void MotionController::drivingTick() {
  if (silent_run_ >= static_cast<Millis>(config_.stall_ms)) {
    raise(MotionFault::kStall);
    return;
  }
  const bool homing = status_.state == MotionState::kHoming;
  if (!mayRun() || elapsed(now_, phase_start_) >= static_cast<Millis>(config_.max_run_ms)) {
    if (homing || mayRun()) {
      motor_.coast();
      enter(Phase::kPause);
    } else {
      has_target_ = false;  // budget spent: give the move up where it is
      cutDrive();
    }
    return;
  }
  if (homing && homing_step_ == HomingStep::kLeaveSync &&
      !nearSync(last_reading_.edges - bounceSteps())) {
    cutDrive();
    return;
  }
  if (leg_done_ >= leg_steps_ - (homing ? 0 : config_.stop_lead)) {
    if (homing) {
      raise(MotionFault::kSyncMissing);
    } else {
      cutDrive();
    }
  }
}

void MotionController::onSettled() {
  motor_.coast();
  enter(Phase::kRest);
  if (status_.state == MotionState::kHoming) {
    if (homing_step_ == HomingStep::kLeaveSync) {
      homing_step_ = HomingStep::kFindSync;
      startLeg(steps_ + steps_ / 4);
      return;
    }
    status_.state = MotionState::kIdle;
    status_.fault = MotionFault::kNone;
    rehomes_left_ = config_.auto_rehome;
    FURBY_LOGI(kTag, "homed, %ld steps per revolution", static_cast<long>(steps_));
    return;
  }
  if (has_target_) {
    const int32_t error = shortestPath(target_, status_.position);
    status_.last_error = error;
    if (std::abs(error) > config_.tolerance && corrections_ < kMaxCorrections && mayRun()) {
      ++corrections_;
      startLeg(-error);
      return;
    }
  }
  has_target_ = false;
  status_.state = MotionState::kIdle;
}

bool MotionController::home() {
  if (status_.state == MotionState::kDisabled) return false;
  rehomes_left_ = config_.auto_rehome;
  silent_run_ = 0;
  startHoming();
  return true;
}

void MotionController::startHoming() {
  rehome_timer_.cancel();
  has_target_ = false;
  previous_sync_valid_ = false;
  status_.homed = false;
  status_.state = MotionState::kHoming;
  if (nearSync(last_reading_.edges)) {
    homing_step_ = HomingStep::kLeaveSync;
    startLeg(-steps_ / 2);
  } else {
    homing_step_ = HomingStep::kFindSync;
    startLeg(steps_ + steps_ / 4);
  }
}

bool MotionController::moveTo(int32_t step) {
  const bool ready = status_.state == MotionState::kIdle || status_.state == MotionState::kMoving;
  if (!ready || !status_.homed || !mayRun()) return false;
  target_ = wrap(step);
  corrections_ = 0;
  const int32_t path = shortestPath(status_.position, target_);
  if (std::abs(path) <= config_.tolerance && phase_ == Phase::kRest) {
    status_.last_error = -path;
    return true;
  }
  has_target_ = true;
  status_.state = MotionState::kMoving;
  startLeg(path);
  return true;
}

bool MotionController::jog(int32_t steps) {
  if (status_.state != MotionState::kIdle || steps == 0 || !mayRun()) return false;
  has_target_ = false;
  status_.state = MotionState::kMoving;
  startLeg(std::clamp(steps, -steps_, steps_));
  return true;
}

void MotionController::stop() {
  rehome_timer_.cancel();
  if (status_.state == MotionState::kHoming || status_.state == MotionState::kMoving) {
    // An interrupted homing must not be mistaken for a finished one once the shaft settles.
    status_.state = MotionState::kMoving;
    has_target_ = false;
    cutDrive();
  }
}

// Starts, extends or reverses a run. A leg in the direction the motor already turns in continues
// without a break, which is what makes interrupting an animation look smooth.
void MotionController::startLeg(int32_t signed_steps) {
  next_direction_ = signed_steps >= 0 ? Direction::kForward : Direction::kBackward;
  leg_steps_ = std::abs(signed_steps);
  leg_done_ = 0;
  if (phase_ == Phase::kPause) return;  // the gearbox gets its rest, whatever is asked for
  if (next_direction_ == direction_) {
    if (phase_ != Phase::kDriving) enter(Phase::kDeadTime);
    return;
  }
  motor_.coast();
  enter(Phase::kDeadTime);
}

void MotionController::beginDrive() {
  if (has_target_) {
    // The shaft may have coasted since the leg was planned.
    const int32_t path = shortestPath(status_.position, target_);
    leg_steps_ = std::abs(path);
    leg_done_ = 0;
    next_direction_ = path >= 0 ? Direction::kForward : Direction::kBackward;
    if (leg_steps_ <= config_.stop_lead) {
      cutDrive();
      return;
    }
  }
  direction_ = next_direction_;
  enter(Phase::kDriving);
  motor_.drive(config_.inverted ? opposite(direction_) : direction_,
               static_cast<uint8_t>(config_.duty));
}

void MotionController::enter(Phase phase) {
  phase_ = phase;
  phase_start_ = now_;
}

void MotionController::cutDrive() {
  if (config_.stop_mode == StopMode::kBrake) {
    motor_.brake();
  } else {
    motor_.coast();
  }
  enter(Phase::kSettling);
}

void MotionController::raise(MotionFault fault) {
  motor_.coast();
  enter(Phase::kRest);
  has_target_ = false;
  status_.homed = false;
  status_.state = MotionState::kFault;
  status_.fault = fault;
  ++status_.faults;
  silent_run_ = 0;
  if (fault == MotionFault::kStall) ++status_.stalls;
  FURBY_LOGE(kTag, "fault: %s", toString(fault));
  if (rehomes_left_ > 0) rehome_timer_.arm(now_, kRehomeDelayMs);
}

// The switch opened so few steps ago that its contacts may still be bouncing.
bool MotionController::nearSync(uint32_t edges) const {
  return closed_seen_ &&
         static_cast<int32_t>(edges - closed_seen_edges_) < static_cast<int32_t>(bounceSteps());
}

uint32_t MotionController::bounceSteps() const {
  return static_cast<uint32_t>(std::max<int32_t>(steps_ / 50, 4));
}

bool MotionController::standingStill(Millis duration) const {
  return elapsed(now_, last_edge_at_) >= duration && elapsed(now_, phase_start_) >= duration;
}

bool MotionController::mayRun() const {
  return budget_.available() && (docked_ || undocked_budget_.available());
}

int32_t MotionController::wrap(int32_t step) const {
  const int32_t remainder = step % steps_;
  return remainder < 0 ? remainder + steps_ : remainder;
}

int32_t MotionController::shortestPath(int32_t from, int32_t to) const {
  const int32_t forward = wrap(to - from);
  return forward > steps_ / 2 ? forward - steps_ : forward;
}

}  // namespace furby
