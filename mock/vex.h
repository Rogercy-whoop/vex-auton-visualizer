#pragma once
// ============================================================================
//  mock/vex.h  --  a stand-in for VEX Robotics' vex.h, for host-side simulation
// ----------------------------------------------------------------------------
//  The real vex.h pulls in v5.h and v5_vcs.h, which are proprietary and only
//  compile for the V5 brain's ARM processor. This file declares the SAME NAMES
//  so the same source compiles on a laptop. Nothing here touches hardware:
//  anything that would move something is recorded instead (recorder.h).
//
//  THE SEAM IS THREE FILES WIDE. A team's project is compiled exactly as
//  written, except that three files are swapped for stand-ins:
//
//      vex.h                      -> this file
//      <template>/drive.h         -> mock/auto-Template/drive.h
//      <template>/drive.cpp       -> mock/drive.cpp
//
//  (<template> is whatever folder the project keeps it in: JAR-Template in a
//  fresh download, auto-Template in ours. The build finds it.)
//
//  Everything else -- autons.cpp, robot-config.cpp, main.cpp, the team's own
//  helpers, and the rest of the template (PID, odom, util) -- is the team's
//  real code, compiled unchanged. That is what lets another team use this by
//  filling in a robot profile rather than writing any code.
//
//  The API surface below covers what template-based projects normally use:
//  motors, pneumatics, sensors, the controller, the brain's screen, tasks and
//  the competition object.
//
//  A sensor here always reads zero, because nothing is really moving. That is
//  harmless when a robot merely HAS a distance sensor, and wrong when a routine
//  acts on one. So every reading taken inside a routine leaves a NOTE in the
//  log with its line number, and the viewer lists them as warnings: a
//  limitation the user can see, instead of a fake number they cannot.
// ============================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <source_location>
#include <string>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// Where a call came from. It is used as a DEFAULT ARGUMENT, and C++ evaluates
// default arguments at the CALL SITE -- so inside the mock, `at` holds the file
// and line in autons.cpp that made the call, not a line in this file. That is
// the whole mechanism behind "click a move, see its line of code", and
// autons.cpp is still not edited: it calls with exactly the arguments it always
// did, and the extra one is filled in by the compiler.
using src_loc = std::source_location;

namespace sim {
// "This routine used something the simulator does not model, here." Recorded
// once per line of code; the viewer turns each into a warning.
void note(const char* what, const std::source_location& at);
}

namespace vex {

// ---------------------------------------------------------------- enums ----
// The real SDK spreads these over many enum types; one per role is enough
// here. What matters is that the NAMES exist.
enum directionType { fwd, reverse, forward = fwd };
enum unitsType     { pct, percent = pct, volt, rpm, dps, deg, degrees = deg, rev, turns = rev };
enum timeUnits     { sec, seconds = sec, msec };
enum distanceUnits { mm, in, inches = in, cm };
enum brakeType     { coast, brake, hold };
enum gearSetting   { ratio36_1, ratio18_1, ratio6_1 };
enum class ledState { on, off };
using velocityUnits = unitsType;      // the SDK's names for the same few units:
using percentUnits  = unitsType;      // velocityUnits::pct, rotationUnits::deg,
using rotationUnits = unitsType;      // voltageUnits::volt ...
using voltageUnits  = unitsType;
enum controllerType { primary, partner };
enum fontType {
  mono12, mono15, mono20, mono30, mono40, mono60, monoS, monoM, monoL, monoXL, monoXXL,
  prop20, prop30, prop40, prop60, propM, propL, propXL, propXXL
};
enum portType {
  PORT1 = 1, PORT2,  PORT3,  PORT4,  PORT5,  PORT6,  PORT7,  PORT8,
  PORT9,     PORT10, PORT11, PORT12, PORT13, PORT14, PORT15, PORT16,
  PORT17,    PORT18, PORT19, PORT20, PORT21, PORT22
};

struct color { unsigned rgb; };
inline constexpr color black{0x000000}, white{0xFFFFFF}, red{0xFF0000}, green{0x00FF00},
  blue{0x0000FF}, yellow{0xFFFF00}, orange{0xFFA500}, purple{0xFF00FF},
  cyan{0x00FFFF}, transparent{0};

// ------------------------------------------------------------ sim clock ----
// Simulated match time in ms. Every mock action that takes time on the robot
// advances it, which is why Tauto.time() prints a meaningful number.
double sim_now_ms();
void   sim_advance_ms(double ms);        // a move: advances by its timeout
void   sim_wait_ms(double ms);           // a wait, sleep or waitUntil()
void   sim_reset();

// Thrown when a routine runs far past any real match length. In simulation no
// sensor ever changes, so a waitUntil() on one -- or a while(true) with a wait
// inside -- would otherwise run forever. The harness catches this, keeps what
// was recorded up to that point, and flags the routine.
//
// Waiting and moving are limited separately. The recorder does not know how
// long a move really takes, only its timeout, and the public template allows
// 5 s a move -- so forty honest moves add up to more than three minutes here.
struct overrun { double at_ms; };
inline constexpr double WAIT_LIMIT_MS = 180000;   // 3 min spent waiting; skills is 60 s
inline constexpr double SIM_LIMIT_MS  = 1800000;  // 30 min in all

// ------------------------------------------------------------- 3-wire ------
struct triport {
  struct port { };
  port A, B, C, D, E, F, G, H;
  port Port[8];
  triport(int = 0) {}
};

// ---------------------------------------------------------------- timer ----
// Reads the SIMULATED clock: Tauto.time() reports how long the routine would
// take on the field, not how long the laptop took to run it.
class timer {
  double start_ms = 0;
public:
  timer();
  void   clear();
  void   reset() { clear(); }
  double time();
  double time(timeUnits u);
  double value() { return time(sec); }
};

// ----------------------------------------------------- brain, controller ----
// Screen output has no effect on the path, so every method accepts anything
// and does nothing.
struct _screen {
  template <typename... A> void setCursor(A...) {}
  template <typename... A> void setFont(A...) {}
  template <typename... A> void setFillColor(A...) {}
  template <typename... A> void setPenColor(A...) {}
  template <typename... A> void setPenWidth(A...) {}
  template <typename... A> void print(A...) {}
  template <typename... A> void printAt(A...) {}
  template <typename... A> void drawRectangle(A...) {}
  template <typename... A> void drawCircle(A...) {}
  template <typename... A> void drawLine(A...) {}
  void clearScreen() {}
  void clearLine(int = 0) {}
  void newLine() {}
  void render() {}
  bool pressing() { return false; }
  int  xPosition() { return 0; }
  int  yPosition() { return 0; }
  template <typename F> void pressed(F) {}
};

struct _battery {
  template <typename... A> double capacity(A...) { return 100; }
  template <typename... A> double voltage(A...)  { return 12.8; }
  template <typename... A> double current(A...)  { return 0; }
};

struct _sdcard {
  bool isInserted() { return false; }
  template <typename... A> int loadfile(A...)   { return 0; }
  template <typename... A> int savefile(A...)   { return 0; }
  template <typename... A> int appendfile(A...) { return 0; }
};

class brain {
public:
  _screen    Screen;
  triport    ThreeWirePort;
  vex::timer Timer;
  _battery   Battery;
  _sdcard    SDcard;
  double timer(timeUnits u) { return Timer.time(u); }
  void   resetTimer()       { Timer.clear(); }
};

class controller {
public:
  struct button {
    bool pressing() const { return false; }
    template <typename F> void pressed(F) {}
    template <typename F> void released(F) {}
  };
  struct axis {
    int  value() const { return 0; }
    template <typename... A> int position(A...) const { return 0; }
    template <typename F> void changed(F) {}
  };
  axis   Axis1, Axis2, Axis3, Axis4;
  button ButtonL1, ButtonL2, ButtonR1, ButtonR2;
  button ButtonA, ButtonB, ButtonX, ButtonY;
  button ButtonUp, ButtonDown, ButtonLeft, ButtonRight;
  _screen Screen;
  controller(controllerType = primary) {}
  void rumble(const char*) {}
};

// ---------------------------------------------------------------- motor ----
class motor {
public:
  const char* name = "motor";      // filled in from robot-config.cpp's symbol table
  int         port = 0;
  gearSetting gearing = ratio18_1;

  motor(int port = 0, gearSetting g = ratio18_1, bool reversed = false)
    : port(port), gearing(g) { (void)reversed; }
  motor(int port, bool reversed) : port(port) { (void)reversed; }

  void spin(directionType d, double value, unitsType u, src_loc at = src_loc::current());
  void spin(directionType d, src_loc at = src_loc::current());
  void stop(src_loc at = src_loc::current());
  void stop(brakeType b, src_loc at = src_loc::current());

  // spinFor() and friends turn a motor by an angle or for a time. How long that
  // takes depends on its load, so they are noted, not simulated.
  template <typename T> bool spinFor(directionType, T, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U> bool spinFor(T, U, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U> bool spinFor(directionType, T, U, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U> bool spinFor(directionType, T, U, bool, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U, typename V, typename W> bool spinFor(directionType, T, U, V, W, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U, typename V, typename W> bool spinFor(directionType, T, U, V, W, bool, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U, typename V, typename W> bool spinFor(T, U, V, W, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U> bool spinToPosition(T, U, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U> bool spinToPosition(T, U, bool, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U, typename V, typename W> bool spinToPosition(T, U, V, W, src_loc at = src_loc::current()) { return unmodelled(at); }
  template <typename T, typename U, typename V, typename W> bool spinToPosition(T, U, V, W, bool, src_loc at = src_loc::current()) { return unmodelled(at); }
  double position(unitsType = deg, src_loc at = src_loc::current())  { sim::note("a motor's position", at); return 0; }
  double velocity(unitsType = pct, src_loc at = src_loc::current())  { sim::note("a motor's velocity", at); return 0; }
  template <typename... A> double current(A...)     { return 0; }
  template <typename... A> double torque(A...)      { return 0; }
  template <typename... A> double power(A...)       { return 0; }
  template <typename... A> double efficiency(A...)  { return 0; }
  template <typename... A> double temperature(A...) { return 25; }
  template <typename... A> void setPosition(A...) {}
  template <typename... A> void setReversed(A...) {}
  template <typename... A> void setBrake(A...) {}
  void setVelocity(double v, unitsType u) { set_v = v; set_u = u; }     // used by a later bare spin()
  template <typename... A> void setStopping(A...) {}
  template <typename... A> void setMaxTorque(A...) {}
  template <typename... A> void setTimeout(A...) {}
  void resetPosition() {}
  bool isSpinning() { return false; }

  bool isDone() { return true; }
  bool installed() { return true; }

  // Free speed of the cartridge, rpm.
  double cartridge_rpm() const { return gearing == ratio6_1 ? 600 : gearing == ratio18_1 ? 200 : 100; }

  double    set_v = 100;           // what setVelocity() last asked for
  unitsType set_u = pct;
private:
  bool unmodelled(const src_loc& at) { sim::note("spinFor() or spinToPosition()", at); return true; }
};

// A motor_group answers one question for the simulation -- which cartridge its
// motors use -- and records spin() and stop() like a single motor does, so an
// intake built from two motors is still seen. If the group is one side of the
// drive, the voltage goes to that side of the chassis instead (devices.cpp).
//
// It keeps a POINTER to its first motor and asks
// later, rather than copying the cartridge now -- the drive motors are defined
// in robot-config.cpp and the chassis in main.cpp, and C++ does not promise
// which file's globals are constructed first.
class motor_group {
public:
  const motor* first = nullptr;
  const char*  name  = "motor group";    // from robot-config.cpp's symbol table
  const char*  side  = nullptr;          // "left" or "right" on the chassis's own two groups
  motor_group() {}
  // The first parameter is spelled out as a motor on purpose. A fully generic
  // `template <typename... M> motor_group(M&...)` would also match COPYING a
  // motor_group -- a better match than the copy constructor for a non-const
  // argument -- and silently take the group's address as if it were a motor.
  template <typename... M> motor_group(motor& m0, M&...) : first(&m0) {}
  void spin(directionType d, double value, unitsType u, src_loc at = src_loc::current());
  void spin(directionType d, src_loc at = src_loc::current());
  void stop(src_loc at = src_loc::current());
  void stop(brakeType b, src_loc at = src_loc::current());
  template <typename... A> bool spinFor(A... a) { motor m; return m.spinFor(a...); }
  template <typename... A> bool spinToPosition(A... a) { motor m; return m.spinToPosition(a...); }
  double position(unitsType = deg, src_loc at = src_loc::current()) { sim::note("a motor's position", at); return 0; }
  double velocity(unitsType = pct, src_loc at = src_loc::current()) { sim::note("a motor's velocity", at); return 0; }
  template <typename... A> double current(A...)     { return 0; }
  template <typename... A> double temperature(A...) { return 25; }
  void setVelocity(double v, unitsType u) { set_v = v; set_u = u; }
  template <typename... A> void setStopping(A...) {}
  template <typename... A> void setPosition(A...) {}
  template <typename... A> void setTimeout(A...) {}
  template <typename... A> void setMaxTorque(A...) {}
  void resetPosition() {}
  bool isSpinning() { return false; }
  bool isDone() { return true; }
  int  count() { return 0; }
  double    set_v = 100;
  unitsType set_u = pct;
};

// --------------------------------------------------------------- sensors ---
// Every reading is zero and leaves a note (see the top of this file).
#define VEXSIM_READS(ret, method, what, ...) \
  ret method(__VA_ARGS__ __VA_OPT__(,) src_loc at = src_loc::current()) { sim::note(what, at); return ret{}; }

class inertial {
public:
  inertial(int = 0) {}
  template <typename T> inertial(int, T) {}
  VEXSIM_READS(double, rotation, "the inertial sensor", unitsType = deg)
  VEXSIM_READS(double, heading,  "the inertial sensor", unitsType = deg)
  VEXSIM_READS(double, angle,    "the inertial sensor", unitsType = deg)
  VEXSIM_READS(double, yaw,      "the inertial sensor", unitsType = deg)
  template <typename... A> double pitch(A...)    { return 0; }
  template <typename... A> double roll(A...)     { return 0; }
  template <typename... A> double acceleration(A...) { return 0; }
  template <typename... A> void setRotation(A...) {}
  template <typename... A> void setHeading(A...) {}
  template <typename... A> void calibrate(A...) {}
  bool isCalibrating() { return false; }
  void resetRotation() {}
  void resetHeading() {}
  bool installed() { return true; }
};

class rotation {
public:
  rotation(int = 0, bool = false) {}
  VEXSIM_READS(double, position, "a rotation sensor", unitsType = deg)
  VEXSIM_READS(double, angle,    "a rotation sensor", unitsType = deg)
  VEXSIM_READS(double, velocity, "a rotation sensor", unitsType = dps)
  template <typename... A> void setPosition(A...) {}
  void resetPosition() {}
  void setReversed(bool) {}
  bool installed() { return true; }
};

class encoder {
public:
  encoder() {}
  encoder(triport::port&) {}
  VEXSIM_READS(double, position, "an encoder", unitsType = deg)
  VEXSIM_READS(double, rotation, "an encoder", unitsType = deg)
  VEXSIM_READS(double, velocity, "an encoder", unitsType = dps)
  template <typename... A> void setPosition(A...) {}
  template <typename... A> void setRotation(A...) {}
  void resetRotation() {}
};

class distance {
public:
  distance(int = 0) {}
  VEXSIM_READS(double, objectDistance,   "a distance sensor", distanceUnits = mm)
  VEXSIM_READS(double, value,            "a distance sensor")
  VEXSIM_READS(double, objectVelocity,   "a distance sensor")
  VEXSIM_READS(int,    objectRawSize,    "a distance sensor")
  VEXSIM_READS(bool,   isObjectDetected, "a distance sensor")
  template <typename... A> void changed(A...) {}
  bool installed() { return true; }
};

class optical {
public:
  template <typename... A> optical(A...) {}
  VEXSIM_READS(double,     hue,          "an optical sensor")
  VEXSIM_READS(double,     brightness,   "an optical sensor", bool = false)
  VEXSIM_READS(vex::color, color,        "an optical sensor")
  VEXSIM_READS(bool,       isNearObject, "an optical sensor")
  template <typename... A> void setLight(A...) {}
  template <typename... A> void setLightPower(A...) {}
  template <typename... A> void integrationTime(A...) {}
  template <typename... A> void objectDetected(A...) {}
  template <typename... A> void objectLost(A...) {}
  template <typename... A> void objectDetectThreshold(A...) {}
  template <typename... A> void gestureEnable(A...) {}
  void gestureDisable() {}
  bool installed() { return true; }
};

class gps {
public:
  gps(int = 0) {}
  template <typename... A> gps(int, double, A...) {}
  VEXSIM_READS(double, xPosition, "the GPS sensor", distanceUnits = mm)
  VEXSIM_READS(double, yPosition, "the GPS sensor", distanceUnits = mm)
  VEXSIM_READS(double, heading,   "the GPS sensor", unitsType = deg)
  VEXSIM_READS(double, rotation,  "the GPS sensor", unitsType = deg)
  VEXSIM_READS(int,    quality,   "the GPS sensor")
  template <typename... A> void setOrigin(A...) {}
  template <typename... A> void setLocation(A...) {}
  template <typename... A> void setHeading(A...) {}
  template <typename... A> void setRotation(A...) {}
  template <typename... A> void calibrate(A...) {}
  bool isCalibrating() { return false; }
  bool installed() { return true; }
};

// Three-wire inputs.
#define VEXSIM_SWITCH(type, what)                                     \
  struct type {                                                       \
    type(triport::port&) {}                                           \
    VEXSIM_READS(int, pressing, what)                                 \
    VEXSIM_READS(int, value, what, unitsType = pct)                   \
    template <typename F> void pressed(F) {}                          \
    template <typename F> void released(F) {}                         \
    template <typename F> void changed(F) {}                          \
  };
VEXSIM_SWITCH(digital_in, "a digital input")
VEXSIM_SWITCH(limit,      "a limit switch")
VEXSIM_SWITCH(bumper,     "a bumper switch")
VEXSIM_SWITCH(analog_in,  "an analog input")
VEXSIM_SWITCH(line,       "a line tracker")
VEXSIM_SWITCH(light,      "a light sensor")
#undef VEXSIM_SWITCH

struct pot {
  pot(triport::port&) {}
  VEXSIM_READS(double, angle, "a potentiometer", unitsType = deg)
  VEXSIM_READS(double, value, "a potentiometer", unitsType = pct)
  template <typename F> void changed(F) {}
};
struct potV2 : pot { using pot::pot; };

struct led {
  led(triport::port&) {}
  void on() {}
  void off() {}
};

// ------------------------------------------------------------ pneumatics ---
class digital_out {
public:
  const char* name = "solenoid";   // filled in from robot-config.cpp's symbol table
  bool state = false;
  digital_out() {}
  digital_out(triport::port&) {}
  void set(bool v, src_loc at = src_loc::current());
  void set(int  v, src_loc at = src_loc::current());
  int  value() const { return state ? 1 : 0; }
};

// The newer SDK wrapper around a solenoid. Recorded exactly like digital_out.
class pneumatics {
public:
  const char* name = "pneumatics";
  bool state = false;
  pneumatics(triport::port&) {}
  void open(src_loc at = src_loc::current());
  void close(src_loc at = src_loc::current());
  void set(bool v, src_loc at = src_loc::current());
  int  value() const { return state ? 1 : 0; }
};

// ---------------------------------------------------------------- vision ---
// Only referenced by name in VEXcode's generated robot-config.cpp.
struct vision {
  struct signature { template <typename... A> signature(A...) {} };
  struct code      { template <typename... A> code(A...) {} };
  template <typename... A> vision(A...) {}
};

// ------------------------------------------------------ tasks, competition --
// A task body never runs: main.cpp starts a display loop as a task, and that
// is an infinite loop. Creating the task object is harmless; running it would
// hang the simulator.
//
// Started from inside a routine, though, a task may well be running the intake
// -- so that leaves a note. Sleeping is waiting: it uses match time.
inline constexpr const char* BACKGROUND = "a background task or thread";
class task {
public:
  task() {}
  task(int (*)(), src_loc at = src_loc::current()) { sim::note(BACKGROUND, at); }
  task(int (*)(), std::int32_t, src_loc at = src_loc::current()) { sim::note(BACKGROUND, at); }
  task(int (*)(void*), void*, src_loc at = src_loc::current()) { sim::note(BACKGROUND, at); }
  static void sleep(std::uint32_t ms, src_loc at = src_loc::current());
  void stop() {}
  void suspend() {}
  void resume() {}
};
class thread {
public:
  thread() {}
  thread(int (*)(), src_loc at = src_loc::current()) { sim::note(BACKGROUND, at); }
  thread(void (*)(), src_loc at = src_loc::current()) { sim::note(BACKGROUND, at); }
  thread(int (*)(void*), void*, src_loc at = src_loc::current()) { sim::note(BACKGROUND, at); }
  thread(void (*)(void*), void*, src_loc at = src_loc::current()) { sim::note(BACKGROUND, at); }
  void interrupt() {}
  void join() {}
  void detach() {}
};
namespace this_thread {
  void sleep_for(std::uint32_t ms, src_loc at = src_loc::current());
  inline void yield() {}
}

class competition {
public:
  void autonomous(void (*)()) {}
  void drivercontrol(void (*)()) {}
  bool isEnabled()          { return true; }
  bool isAutonomous()       { return true; }
  bool isDriverControl()    { return false; }
  bool isCompetitionSwitch(){ return false; }
  bool isFieldControl()     { return false; }
};

// -------------------------------------------------------- free functions ---
// wait() advances the simulated clock and is recorded: waiting consumes match
// time, so it belongs on the timeline.
void wait(double amount, timeUnits u, src_loc at = src_loc::current());

}  // namespace vex

// Filled in by the build from robot-config.cpp's symbol table: gives each
// device the name it was declared with, so the log can say "intake" rather
// than "a motor on port 8". Overloads for anything that records; everything
// else (the brain, the controller) is accepted and ignored.
void vexsim_name(vex::motor& d, const char* n);
void vexsim_name(vex::motor_group& d, const char* n);
void vexsim_name(vex::digital_out& d, const char* n);
void vexsim_name(vex::pneumatics& d, const char* n);
template <typename T> void vexsim_name(T&, const char*) {}

// The team's OWN vex.h, staged by the build under this name. It includes their
// robot-config.h, the template's headers and autons.h -- and anything the team
// has added to it since -- in their order. The two proprietary headers it opens
// with, v5.h and v5_vcs.h, are empty files here: everything they would have
// declared is above.
#include "team_vex.h"
