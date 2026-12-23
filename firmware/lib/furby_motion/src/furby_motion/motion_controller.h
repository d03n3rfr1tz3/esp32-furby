// Closed-loop control of the camshaft (F-10) with its safety limits (F-72).
//
// The camshaft is one axis: a position in encoder steps, 0 at the sync switch, wrapping at one
// revolution. The encoder has a single channel, so it cannot tell direction; every edge is
// attributed to the direction the motor was last driven in, including while it coasts.
//
// `tick()` runs every millisecond from one task. All other calls must come from the same task or
// go through `SharedMotion`.
#pragma once

#include <cstdint>

#include "furby_config/settings.h"
#include "furby_core/time.h"
#include "furby_motion/hardware.h"
#include "furby_motion/motor_budget.h"

namespace furby {

enum class MotionState : uint8_t { kDisabled, kIdle, kHoming, kMoving, kFault };
enum class MotionFault : uint8_t { kNone, kStall, kSyncMissing, kLostPosition };

const char* toString(MotionState state);
const char* toString(MotionFault fault);

struct MotionStatus {
  MotionState state = MotionState::kDisabled;
  MotionFault fault = MotionFault::kNone;  // the last one; cleared by a successful homing
  bool homed = false;
  int32_t position = 0;        // 0 .. steps_per_rev-1, meaningful only when homed
  int32_t measured_steps = 0;  // edges between two sync events, 0 until seen
  int32_t last_error = 0;      // signed distance from the target after the last move
  uint32_t stalls = 0;
  uint32_t faults = 0;
  uint32_t resyncs = 0;  // small drifts corrected while passing the sync switch
  float load = 0;        // share of the duty budget used, 0..1
  Millis window_used = 0;
  bool budget_available = true;
};

class MotionController {
 public:
  MotionController(MotorDriver& motor, CamSensor& sensor);

  void configure(const Settings::Motion& config);
  void setDocked(bool docked);
  void tick(Millis now);

  // Commands return false when they cannot be carried out now (disabled, not homed, budget
  // spent). A new move replaces the current one.
  bool home();
  bool moveTo(int32_t step);
  // Relative move for calibration; works without a homed position.
  bool jog(int32_t steps);
  void stop();

  bool idle() const { return status_.state == MotionState::kIdle; }
  const MotionStatus& status() const { return status_; }

 private:
  enum class Phase : uint8_t {
    kRest,      // no drive, nothing pending
    kDeadTime,  // waiting for standstill before driving in the other direction
    kDriving,   // motor on
    kPause,     // the run limit or the budget interrupted a leg that will be resumed
    kSettling,  // motor off, waiting for the shaft to stand still
  };
  enum class HomingStep : uint8_t { kLeaveSync, kFindSync, kMeasure };

  void trackSensor();
  void onSync(const CamSensor::Reading& reading);
  void trackBudget();
  void runPhase();
  void drivingTick();
  void onSettled();

  void startLeg(int32_t signed_steps);
  void startHoming();
  void beginDrive();
  void enter(Phase phase);
  void cutDrive();
  void raise(MotionFault fault);
  bool nearSync(uint32_t edges) const;
  uint32_t bounceSteps() const;
  bool standingStill(Millis duration) const;
  bool mayRun() const;
  int32_t wrap(int32_t step) const;
  int32_t shortestPath(int32_t from, int32_t to) const;

  MotorDriver& motor_;
  CamSensor& sensor_;
  Settings::Motion config_;
  MotorBudget budget_;
  MotorBudget undocked_budget_;
  bool docked_ = true;
  int32_t steps_ = 416;  // per revolution: configured, then replaced by the measured value

  MotionStatus status_;
  Millis now_ = 0;
  bool first_tick_ = true;

  Phase phase_ = Phase::kRest;
  Millis phase_start_ = 0;
  Millis last_edge_at_ = 0;
  Millis last_tick_ = 0;
  Millis silent_run_ = 0;  // time driven since the last edge, across legs and reversals
  Direction direction_ = Direction::kForward;  // last driven, and thus the sign of every edge
  Direction next_direction_ = Direction::kForward;
  int32_t leg_steps_ = 0;  // length of the current leg; for homing, its upper limit
  int32_t leg_done_ = 0;   // edges seen since it started

  bool has_target_ = false;  // moveTo has an absolute target, jog has none
  int32_t target_ = 0;
  int corrections_ = 0;

  HomingStep homing_step_ = HomingStep::kFindSync;
  int rehomes_left_ = 0;
  Timer rehome_timer_;

  CamSensor::Reading last_reading_;
  uint32_t previous_sync_edges_ = 0;
  bool previous_sync_valid_ = false;
  uint32_t closed_seen_edges_ = 0;  // `edges` when the switch was last seen closed
  bool closed_seen_ = false;
};

}  // namespace furby
