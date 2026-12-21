// ============================================================================
//  mock/devices.cpp  --  what the fake devices do, and the simulated clock
// ----------------------------------------------------------------------------
//  The devices themselves are NOT defined here. They come from the team's own
//  robot-config.cpp, compiled unchanged: `motor intake = motor(PORT8, ...)`
//  constructs a mock motor, because vex.h is the mock.
//
//  That leaves one problem. A motor built from robot-config.cpp knows its port
//  but not its name, and the log needs to say "intake", not "a motor on port
//  8". The build reads the names out of robot-config's SYMBOL TABLE -- the list
//  of globals the compiler emitted -- and generates a call to vexsim_name() for
//  each one. No source code is read to find them.
// ============================================================================
#include "vex.h"
#include "recorder.h"

namespace vex {

// ------------------------------------------------------------ sim clock ----
static double clock_ms = 0, waited_ms = 0;
double sim_now_ms() { return clock_ms; }
void   sim_reset()  { clock_ms = 0; waited_ms = 0; }
void   sim_advance_ms(double m) {
  clock_ms += m;
  if (clock_ms > SIM_LIMIT_MS) throw overrun{ clock_ms };
}
void   sim_wait_ms(double m) {
  waited_ms += m;
  sim_advance_ms(m);
  if (waited_ms > WAIT_LIMIT_MS) throw overrun{ clock_ms };
}

// ---------------------------------------------------------------- motor -----
static const char* dir_name(directionType d) { return d == reverse ? "reverse" : "fwd"; }
static const char* unit_name(unitsType u)    { return u == volt ? "volt" : u == rpm ? "rpm" : "pct"; }

static const char* brake_name(brakeType b)   { return b == brake ? "brake" : b == hold ? "hold" : "coast"; }

static void rec_spin(const char* name, directionType d, double value, unitsType u, const src_loc& at) {
  // A negative speed spins the other way; normalise so the log says which.
  directionType eff = value < 0 ? (d == reverse ? fwd : reverse) : d;
  sim::record(sim::J().s("type", "motor").s("name", name).s("action", "spin")
    .s("dir", dir_name(eff)).n("value", value < 0 ? -value : value).s("units", unit_name(u)).str(), at);
}
static void rec_stop(const char* name, const src_loc& at) {
  sim::record(sim::J().s("type", "motor").s("name", name).s("action", "stop").str(), at);
}
static void rec_stop(const char* name, brakeType b, const src_loc& at) {
  sim::record(sim::J().s("type", "motor").s("name", name).s("action", "stop").s("mode", brake_name(b)).str(), at);
}

void motor::spin(directionType d, double value, unitsType u, src_loc at) { rec_spin(name, d, value, u, at); }
void motor::spin(directionType d, src_loc at)  { spin(d, set_v, set_u, at); }
void motor::stop(src_loc at)                   { rec_stop(name, at); }
void motor::stop(brakeType b, src_loc at)      { rec_stop(name, b, at); }

// ---------------------------------------------------------- motor groups ----
// chassis.DriveL.spin(...) drives one side of the robot by hand, which some
// routines do between the template's moves. A group is a side of the drive if
// it starts with the same motor the chassis was given for that side.
static const char* drive_side(const motor_group& g) {
  if (g.side)   return g.side;
  if (!g.first) return nullptr;
  return g.first == sim::geometry.drive_motor ? "left" : g.first == sim::geometry.right_motor ? "right" : nullptr;
}
static void rec_side(const char* side, double volts, const char* mode, const src_loc& at) {
  sim::record(sim::J().s("type", "side_voltage").s("side", side).n("volts", volts).s("mode", mode).str(), at);
}
void motor_group::spin(directionType d, double value, unitsType u, src_loc at) {
  const char* side = drive_side(*this);
  if (!side) { rec_spin(name, d, value, u, at); return; }
  // Percent and rpm are speed commands; as a share of full speed they need
  // about the same share of 12 V.
  double v = u == volt ? value : u == rpm ? 12 * value / first->cartridge_rpm() : 12 * value / 100;
  rec_side(side, d == reverse ? -v : v, "spin", at);
}
void motor_group::spin(directionType d, src_loc at) { spin(d, set_v, set_u, at); }
void motor_group::stop(src_loc at) {
  if (const char* side = drive_side(*this)) rec_side(side, 0, "brake", at);
  else rec_stop(name, at);
}
void motor_group::stop(brakeType b, src_loc at) {
  if (const char* side = drive_side(*this)) rec_side(side, 0, brake_name(b), at);
  else rec_stop(name, b, at);
}

// ---------------------------------------------------------- pneumatics ------
void digital_out::set(bool v, src_loc at) {
  state = v;
  sim::record(sim::J().s("type", "pneumatic").s("name", name).b("state", v).str(), at);
}
void digital_out::set(int v, src_loc at) { set(v != 0, at); }

void pneumatics::set(bool v, src_loc at) {
  state = v;
  sim::record(sim::J().s("type", "pneumatic").s("name", name).b("state", v).str(), at);
}
void pneumatics::open(src_loc at)  { set(true, at); }
void pneumatics::close(src_loc at) { set(false, at); }

// -------------------------------------------------------------- timer ------
timer::timer()        { start_ms = sim_now_ms(); }
void   timer::clear() { start_ms = sim_now_ms(); }
double timer::time()  { return sim_now_ms() - start_ms; }
double timer::time(timeUnits u) {
  double ms = time();
  return u == sec ? ms / 1000.0 : ms;
}

// --------------------------------------------------------------- wait ------
void wait(double amount, timeUnits u, src_loc at) {
  double ms = u == sec ? amount * 1000.0 : amount;
  sim::record(sim::J().s("type", "wait").n("ms", ms).str(), at);
  sim_wait_ms(ms);
}
// Many teams write task::sleep(500) where others write wait(500, msec).
void task::sleep(std::uint32_t ms, src_loc at)             { wait(ms, msec, at); }
void this_thread::sleep_for(std::uint32_t ms, src_loc at)  { wait(ms, msec, at); }

}  // namespace vex

// ------------------------------------------------------------- naming ------
void vexsim_name(vex::motor& d, const char* n)       { d.name = n; }
void vexsim_name(vex::motor_group& d, const char* n) { d.name = n; }
void vexsim_name(vex::digital_out& d, const char* n) { d.name = n; }
void vexsim_name(vex::pneumatics& d, const char* n)  { d.name = n; }
