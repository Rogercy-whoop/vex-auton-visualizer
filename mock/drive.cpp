// ============================================================================
//  mock/drive.cpp  --  the bodies the linker substitutes for the template's
// ----------------------------------------------------------------------------
//  Each motion function records the command plus EVERY parameter in force when
//  it was called. That matters: routines change exit conditions and timeouts
//  mid-routine, sometimes through set_drive_exit_conditions() and sometimes by
//  writing chassis.drive_timeout directly. A recorder that logged only the
//  explicit arguments would lose what is needed to simulate the move.
//
//  Every function also passes on `at`, the call site the compiler filled in,
//  so each log entry knows which line of the team's code produced it.
//
//  Nothing here reads a sensor back. The recorder runs the routine OPEN-LOOP:
//  get_absolute_heading() and friends return 0, so a routine that branches on a
//  sensor reading will always take the same branch here. Each such reading
//  leaves a note, and the viewer warns about it. The viewer's simulation is
//  where the robot's motion is actually worked out.
// ============================================================================
#include "vex.h"
#include "recorder.h"

using namespace vex;

Drive::Drive(enum ::drive_setup setup, motor_group L, motor_group R, int gyro_port,
             float wheel_diameter, float wheel_ratio, float gyro_scale,
             int LF, int RF, int LB, int RB, int ForwardTracker_port, float, float,
             int SidewaysTracker_port, float, float)
    : wheel_diameter(wheel_diameter), wheel_ratio(wheel_ratio), gyro_scale(gyro_scale),
      // identical to the template: inches travelled per motor degree
      drive_in_to_deg_ratio(wheel_ratio / 360.0 * M_PI * wheel_diameter),
      drive_setup(setup), DriveL(L), DriveR(R), Gyro(gyro_port),
      DriveLF(LF < 0 ? -LF : LF), DriveRF(RF < 0 ? -RF : RF),
      DriveLB(LB < 0 ? -LB : LB), DriveRB(RB < 0 ? -RB : RB),
      R_ForwardTracker(ForwardTracker_port), R_SidewaysTracker(SidewaysTracker_port) {
  // Hand the recorder what the CODE says about the chassis, so the viewer
  // never has to be told the wheel size or gearing separately.
  sim::geometry.wheel_diameter = wheel_diameter;
  sim::geometry.wheel_ratio    = wheel_ratio;
  sim::geometry.gyro_scale     = gyro_scale;
  sim::geometry.drive_motor    = L.first;
  sim::geometry.right_motor    = R.first;
  DriveL.side = "left";
  DriveR.side = "right";
  sim::geometry.odom           = setup != ZERO_TRACKER_NO_ODOM;
}

// ---------------------------------------------------------- configuration ---
// These only change state, but a change in gains mid-routine changes every
// later move, so they are recorded too -- and their line becomes clickable.
static void rec_constants(const char* loop, float mv, float kp, float ki, float kd, float si, const src_loc& at) {
  sim::record(sim::J().s("type", "config").s("loop", loop)
    .n("max_v", mv).n("kp", kp).n("ki", ki).n("kd", kd).n("starti", si).str(), at);
}
static void rec_exit(const char* loop, float se, float st, float to, const src_loc& at) {
  sim::record(sim::J().s("type", "exit").s("loop", loop)
    .n("settle_error", se).n("settle_time", st).n("timeout", to).str(), at);
}

void Drive::set_drive_constants(float mv, float kp, float ki, float kd, float si, src_loc at) {
  drive_max_voltage = mv; drive_kp = kp; drive_ki = ki; drive_kd = kd; drive_starti = si;
  rec_constants("drive", mv, kp, ki, kd, si, at);
}
void Drive::set_heading_constants(float mv, float kp, float ki, float kd, float si, src_loc at) {
  heading_max_voltage = mv; heading_kp = kp; heading_ki = ki; heading_kd = kd; heading_starti = si;
  rec_constants("heading", mv, kp, ki, kd, si, at);
}
void Drive::set_turn_constants(float mv, float kp, float ki, float kd, float si, src_loc at) {
  turn_max_voltage = mv; turn_kp = kp; turn_ki = ki; turn_kd = kd; turn_starti = si;
  rec_constants("turn", mv, kp, ki, kd, si, at);
}
void Drive::set_swing_constants(float mv, float kp, float ki, float kd, float si, src_loc at) {
  swing_max_voltage = mv; swing_kp = kp; swing_ki = ki; swing_kd = kd; swing_starti = si;
  rec_constants("swing", mv, kp, ki, kd, si, at);
}

void Drive::set_drive_exit_conditions(float se, float st, float to, src_loc at) {
  drive_settle_error = se; drive_settle_time = st; drive_timeout = to;
  rec_exit("drive", se, st, to, at);
}
void Drive::set_turn_exit_conditions(float se, float st, float to, src_loc at) {
  turn_settle_error = se; turn_settle_time = st; turn_timeout = to;
  rec_exit("turn", se, st, to, at);
}
void Drive::set_swing_exit_conditions(float se, float st, float to, src_loc at) {
  swing_settle_error = se; swing_settle_time = st; swing_timeout = to;
  rec_exit("swing", se, st, to, at);
}

// ---------------------------------------------------------------- motion ----
// The short overloads forward to the full one exactly as the template does,
// filling in stored member values -- so defaults resolve the same way they do
// on the robot. Each passes `at` along, so the line recorded is the caller's.

//
// One overload differs between releases. Called without a heading, v1.0 holds
// the last heading COMMANDED; v1.2 holds whatever heading the robot is AT. The
// recorder knows the first but not the second, so it flags the move and the
// viewer picks (runDrive in viewer/sim.js).
static bool no_heading_given = false;
void Drive::drive_distance(float d, src_loc at) {
  no_heading_given = true;
  drive_distance(d, desired_heading, drive_max_voltage, heading_max_voltage,
                 drive_settle_error, drive_settle_time, drive_timeout, at);
}
void Drive::drive_distance(float d, float h, src_loc at) {
  drive_distance(d, h, drive_max_voltage, heading_max_voltage,
                 drive_settle_error, drive_settle_time, drive_timeout, at);
}
void Drive::drive_distance(float d, float h, float dv, float hv, src_loc at) {
  drive_distance(d, h, dv, hv, drive_settle_error, drive_settle_time, drive_timeout, at);
}
void Drive::drive_distance(float d, float h, float dv, float hv, float se, float st, float to, src_loc at) {
  drive_distance(d, h, dv, hv, se, st, to, drive_kp, drive_ki, drive_kd, drive_starti,
                 heading_kp, heading_ki, heading_kd, heading_starti, at);
}
void Drive::drive_distance(float d, float h, float dv, float hv, float se, float st, float to,
                           float dkp, float dki, float dkd, float dsi,
                           float hkp, float hki, float hkd, float hsi, src_loc at) {
  desired_heading = h;
  sim::J j;
  j.s("type", "drive")
    .n("distance_in", d).n("heading_deg", h)
    .n("drive_max_v", dv).n("heading_max_v", hv)
    .n("settle_error", se).n("settle_time", st).n("timeout", to)
    .n("drive_kp", dkp).n("drive_ki", dki).n("drive_kd", dkd).n("drive_starti", dsi)
    .n("heading_kp", hkp).n("heading_ki", hki).n("heading_kd", hkd).n("heading_starti", hsi);
  if (no_heading_given) j.b("no_heading", true);
  no_heading_given = false;
  sim::record(j.str(), at);
  // With settle_error = 0 the settle branch of PID::is_settled() cannot fire,
  // so the timeout is the move's exact duration. With any other value it is an
  // upper bound; the viewer's simulation works out the real figure.
  vex::sim_advance_ms(to);
}

void Drive::turn_to_angle(float a, src_loc at) { turn_to_angle(a, turn_max_voltage, at); }
void Drive::turn_to_angle(float a, float mv, src_loc at) {
  turn_to_angle(a, mv, turn_settle_error, turn_settle_time, turn_timeout, at);
}
void Drive::turn_to_angle(float a, float mv, float se, float st, float to, src_loc at) {
  turn_to_angle(a, mv, se, st, to, turn_kp, turn_ki, turn_kd, turn_starti, at);
}
void Drive::turn_to_angle(float a, float mv, float se, float st, float to,
                          float kp, float ki, float kd, float si, src_loc at) {
  desired_heading = a;
  sim::record(sim::J().s("type", "turn")
    .n("heading_deg", a).n("turn_max_v", mv)
    .n("settle_error", se).n("settle_time", st).n("timeout", to)
    .n("turn_kp", kp).n("turn_ki", ki).n("turn_kd", kd).n("turn_starti", si)
    .str(), at);
  // Turns genuinely settle, so the timeout is only an upper bound here.
  vex::sim_advance_ms(to);
}

// Swings. Transcribed with one quirk intact: the template clamps a swing's
// output with turn_max_voltage -- the MEMBER set by set_turn_constants() --
// and never uses its own swing_max_voltage parameter. Both are recorded so the
// simulation can reproduce what the robot actually does.
static void rec_swing(const char* side, float a, float swing_mv, float clamp_v, float se, float st,
                      float to, float kp, float ki, float kd, float si, const src_loc& at) {
  sim::record(sim::J().s("type", "swing").s("side", side).n("heading_deg", a)
    .n("swing_max_v", swing_mv).n("clamp_v", clamp_v)
    .n("settle_error", se).n("settle_time", st).n("timeout", to)
    .n("swing_kp", kp).n("swing_ki", ki).n("swing_kd", kd).n("swing_starti", si).str(), at);
  vex::sim_advance_ms(to);
}
void Drive::left_swing_to_angle(float a, src_loc at) {
  left_swing_to_angle(a, swing_max_voltage, swing_settle_error, swing_settle_time, swing_timeout,
                      swing_kp, swing_ki, swing_kd, swing_starti, at);
}
void Drive::left_swing_to_angle(float a, float mv, float se, float st, float to,
                                float kp, float ki, float kd, float si, src_loc at) {
  desired_heading = a;
  rec_swing("left", a, mv, turn_max_voltage, se, st, to, kp, ki, kd, si, at);
}
void Drive::right_swing_to_angle(float a, src_loc at) {
  right_swing_to_angle(a, swing_max_voltage, swing_settle_error, swing_settle_time, swing_timeout,
                       swing_kp, swing_ki, swing_kd, swing_starti, at);
}
void Drive::right_swing_to_angle(float a, float mv, float se, float st, float to,
                                 float kp, float ki, float kd, float si, src_loc at) {
  desired_heading = a;
  rec_swing("right", a, mv, turn_max_voltage, se, st, to, kp, ki, kd, si, at);
}

// Open-loop voltage: the drive keeps pushing at this voltage until the next
// command, so the viewer applies it through any wait() that follows.
void Drive::drive_with_voltage(float l, float r, src_loc at) {
  sim::record(sim::J().s("type", "voltage").n("left_v", l).n("right_v", r).str(), at);
}
void Drive::drive_stop(brakeType mode, src_loc at) { DriveL.stop(mode, at); DriveR.stop(mode, at); }

// ------------------------------------------------------ heading & odometry ---
// set_heading() re-zeroes the gyro, which shifts the frame every later
// heading is measured in. The viewer needs to know, so it is recorded.
void Drive::set_heading(float orientation_deg, src_loc at) {
  desired_heading = orientation_deg;
  sim::record(sim::J().s("type", "set_heading").n("heading_deg", orientation_deg).str(), at);
}
void Drive::set_coordinates(float x, float y, float orientation_deg, src_loc at) {
  desired_heading = orientation_deg;
  sim::record(sim::J().s("type", "set_coordinates")
    .n("x", x).n("y", y).n("heading_deg", orientation_deg).str(), at);
}

// Moves that steer by odometry. Everything the loops in the template use is
// recorded; the viewer replays them assuming the odometry itself is perfect.
// The two releases order the voltages differently, so both sets of overloads
// end up in one recording function per move, with every value named.
static sim::J point(const char* type, float x, float y, float se, float st, float to) {
  sim::J j; j.s("type", type).n("x", x).n("y", y).n("settle_error", se).n("settle_time", st).n("timeout", to);
  return j;
}
static void gains(sim::J& j, float mn, float dv, float hv, float dkp, float dki, float dkd, float dsi,
                  float hkp, float hki, float hkd, float hsi) {
  j.n("drive_min_v", mn).n("drive_max_v", dv).n("heading_max_v", hv)
   .n("drive_kp", dkp).n("drive_ki", dki).n("drive_kd", dkd).n("drive_starti", dsi)
   .n("heading_kp", hkp).n("heading_ki", hki).n("heading_kd", hkd).n("heading_starti", hsi);
}
#define HEADING_AND_DRIVE_GAINS drive_kp, drive_ki, drive_kd, drive_starti, heading_kp, heading_ki, heading_kd, heading_starti

// v1.2's order: ..., drive_min_voltage, drive_max_voltage, heading_max_voltage, ...
void Drive::drive_to_point(float X, float Y, src_loc at) {
  drive_to_point(X, Y, drive_min_voltage, drive_max_voltage, heading_max_voltage, at);
}
void Drive::drive_to_point(float X, float Y, float mn, float dv, float hv, src_loc at) {
  drive_to_point(X, Y, mn, dv, hv, drive_settle_error, drive_settle_time, drive_timeout, at);
}
void Drive::drive_to_point(float X, float Y, float mn, float dv, float hv, float se, float st, float to, src_loc at) {
  drive_to_point(X, Y, mn, dv, hv, se, st, to, HEADING_AND_DRIVE_GAINS, at);
}
void Drive::drive_to_point(float X, float Y, float mn, float dv, float hv, float se, float st, float to,
                           float dkp, float dki, float dkd, float dsi, float hkp, float hki, float hkd, float hsi, src_loc at) {
  sim::J j = point("drive_to_point", X, Y, se, st, to);
  gains(j, mn, dv, hv, dkp, dki, dkd, dsi, hkp, hki, hkd, hsi);
  sim::record(j.str(), at);
  vex::sim_advance_ms(to);
}
// v1.0's order: no minimum voltage.
void Drive::drive_to_point(float X, float Y, float dv, float hv, src_loc at) {
  drive_to_point(X, Y, 0, dv, hv, at);
}
void Drive::drive_to_point(float X, float Y, float dv, float hv, float se, float st, float to, src_loc at) {
  drive_to_point(X, Y, 0, dv, hv, se, st, to, at);
}
void Drive::drive_to_point(float X, float Y, float dv, float hv, float se, float st, float to,
                           float dkp, float dki, float dkd, float dsi, float hkp, float hki, float hkd, float hsi, src_loc at) {
  drive_to_point(X, Y, 0, dv, hv, se, st, to, dkp, dki, dkd, dsi, hkp, hki, hkd, hsi, at);
}

void Drive::drive_to_pose(float X, float Y, float a, src_loc at) {
  drive_to_pose(X, Y, a, boomerang_lead, boomerang_setback, drive_min_voltage, at);
}
void Drive::drive_to_pose(float X, float Y, float a, float lead, float setback, float mn, src_loc at) {
  drive_to_pose(X, Y, a, lead, setback, mn, drive_max_voltage, heading_max_voltage, at);
}
void Drive::drive_to_pose(float X, float Y, float a, float lead, float setback, float mn, float dv, float hv, src_loc at) {
  drive_to_pose(X, Y, a, lead, setback, mn, dv, hv, drive_settle_error, drive_settle_time, drive_timeout, at);
}
void Drive::drive_to_pose(float X, float Y, float a, float lead, float setback, float mn, float dv, float hv,
                          float se, float st, float to, src_loc at) {
  drive_to_pose(X, Y, a, lead, setback, mn, dv, hv, se, st, to, HEADING_AND_DRIVE_GAINS, at);
}
void Drive::drive_to_pose(float X, float Y, float a, float lead, float setback, float mn, float dv, float hv,
                          float se, float st, float to, float dkp, float dki, float dkd, float dsi,
                          float hkp, float hki, float hkd, float hsi, src_loc at) {
  sim::J j = point("drive_to_pose", X, Y, se, st, to);
  j.n("heading_deg", a).n("lead", lead).n("setback", setback);
  gains(j, mn, dv, hv, dkp, dki, dkd, dsi, hkp, hki, hkd, hsi);
  sim::record(j.str(), at);
  vex::sim_advance_ms(to);
}

void Drive::turn_to_point(float X, float Y, src_loc at) { turn_to_point(X, Y, 0, at); }
void Drive::turn_to_point(float X, float Y, float extra, src_loc at) {
  turn_to_point(X, Y, extra, turn_max_voltage, turn_settle_error, turn_settle_time, turn_timeout, at);
}
void Drive::turn_to_point(float X, float Y, float extra, float mv, float se, float st, float to, src_loc at) {
  turn_to_point(X, Y, extra, mv, se, st, to, turn_kp, turn_ki, turn_kd, turn_starti, at);
}
void Drive::turn_to_point(float X, float Y, float extra, float mv, float se, float st, float to,
                          float kp, float ki, float kd, float si, src_loc at) {
  sim::J j = point("turn_to_point", X, Y, se, st, to);
  j.n("extra_deg", extra).n("turn_max_v", mv)
   .n("turn_kp", kp).n("turn_ki", ki).n("turn_kd", kd).n("turn_starti", si);
  sim::record(j.str(), at);
  vex::sim_advance_ms(to);
}

static void rec_holonomic(float x, float y, float to, const src_loc& at) {
  sim::record(point("holonomic_drive_to_pose", x, y, 0, 0, to).str(), at);
  vex::sim_advance_ms(to);
}
void Drive::holonomic_drive_to_pose(float X, float Y, src_loc at) { rec_holonomic(X, Y, drive_timeout, at); }
void Drive::holonomic_drive_to_pose(float X, float Y, float, src_loc at) { rec_holonomic(X, Y, drive_timeout, at); }
void Drive::holonomic_drive_to_pose(float X, float Y, float, float, float, src_loc at) { rec_holonomic(X, Y, drive_timeout, at); }
void Drive::holonomic_drive_to_pose(float X, float Y, float, float, float, float, float, float to, src_loc at) { rec_holonomic(X, Y, to, at); }
void Drive::holonomic_drive_to_pose(float X, float Y, float, float, float, float, float, float to,
                                    float, float, float, float, float, float, float, float, src_loc at) { rec_holonomic(X, Y, to, at); }

// No sensor ever changes in the recorder (see the note at the top).
static float reading(const char* what, const src_loc& at) { sim::note(what, at); return 0; }
float Drive::get_absolute_heading(src_loc at)         { return reading("the robot's heading", at); }
float Drive::get_left_position_in(src_loc at)         { return reading("the drive encoders", at); }
float Drive::get_right_position_in(src_loc at)        { return reading("the drive encoders", at); }
float Drive::get_X_position(src_loc at)               { return reading("the odometry position", at); }
float Drive::get_Y_position(src_loc at)               { return reading("the odometry position", at); }
float Drive::get_ForwardTracker_position(src_loc at)  { return reading("a tracking wheel", at); }
float Drive::get_SidewaysTracker_position(src_loc at) { return reading("a tracking wheel", at); }
void  Drive::position_track()              {}
int   Drive::position_track_task()         { return 0; }

// Driver control never runs in simulation. Weak, so a team's own definition
// (ours lives in user.cpp) takes precedence when there is one.
__attribute__((weak)) void Drive::control_arcade()    {}
__attribute__((weak)) void Drive::control_tank()      {}
__attribute__((weak)) void Drive::control_holonomic() {}
