#include "recorder.h"
#include "vex.h"
#include <cstdio>
#include <set>
#include <sstream>

namespace sim {

Geometry geometry;
const char* template_version = "1.0";

// Function-local, so they exist before the team's globals are constructed: a
// global like  task a(display);  leaves a note while the program is starting.
static std::vector<std::string>& actions() { static std::vector<std::string> v; return v; }
static std::set<std::string>&    noted()   { static std::set<std::string> v;    return v; }

// JSON strings here are identifiers and file names, but escape the two
// characters that could break the output anyway.
static std::string esc(const std::string& s) {
  std::string o;
  for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
  return o;
}

void J::comma() { if (!body.empty()) body += ","; }

J& J::s(const char* key, const std::string& value) {
  comma();
  body += "\"" + std::string(key) + "\":\"" + esc(value) + "\"";
  return *this;
}

J& J::n(const char* key, double value) {
  comma();
  // %.6g: short and readable, and well inside float precision (~7 digits).
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.6g", value);
  body += "\"" + std::string(key) + "\":" + buf;
  return *this;
}

J& J::b(const char* key, bool value) {
  comma();
  body += "\"" + std::string(key) + "\":" + (value ? "true" : "false");
  return *this;
}

std::string J::str() const { return "{" + body + "}"; }

// "C:\...\src\autons.cpp" -> "autons.cpp". The viewer shows files by name.
static std::string base_name(const char* path) {
  std::string p(path);
  size_t k = p.find_last_of("/\\");
  return k == std::string::npos ? p : p.substr(k + 1);
}

void record(const std::string& json_object, const std::source_location& at) {
  J head;
  head.n("i", (double)actions().size())
      .n("t_ms", vex::sim_now_ms())
      .s("file", base_name(at.file_name()))
      .n("line", at.line());
  std::string merged = head.str();
  merged.pop_back();                        // drop the closing brace
  merged += "," + json_object.substr(1);    // splice on the body
  actions().push_back(merged);
}

void note(const char* what, const std::source_location& at) {
  const std::string where = std::string(what) + "@" + at.file_name() + ":" + std::to_string(at.line());
  if (noted().insert(where).second) record(J().s("type", "note").s("what", what).str(), at);
}

bool did_something(bool drive_only) {
  // Everything else -- gains, exit conditions, waits, notes -- moves nothing.
  static const char* moving[] = { "drive", "turn", "swing", "voltage", "side_voltage", "drive_to_point",
                                  "drive_to_pose", "turn_to_point", "holonomic_drive_to_pose", "motor", "pneumatic" };
  const size_t n = drive_only ? 9 : 11;
  for (const std::string& a : actions())
    for (size_t i = 0; i < n; ++i)
      if (a.find("\"type\":\"" + std::string(moving[i]) + "\"") != std::string::npos) return true;
  return false;
}

std::string build_json(const std::string& routine_name, bool overran) {
  const double rpm = geometry.drive_motor ? geometry.drive_motor->cartridge_rpm() : 0;
  std::ostringstream out;
  out << "{\n";
  out << "  \"routine\": \"" << esc(routine_name) << "\",\n";
  out << "  \"duration_ms\": " << vex::sim_now_ms() << ",\n";
  out << "  \"overran\": " << (overran ? "true" : "false") << ",\n";
  out << "  \"geometry\": {"
      << "\"wheel_diameter_in\":" << geometry.wheel_diameter
      << ",\"wheel_ratio\":"      << geometry.wheel_ratio
      << ",\"gyro_scale\":"       << geometry.gyro_scale
      << ",\"cartridge_rpm\":"    << rpm
      << ",\"template\":\""       << template_version << "\""
      << ",\"odom\":"             << (geometry.odom ? "true" : "false")
      << "},\n";
  out << "  \"actions\": [\n";
  for (size_t i = 0; i < actions().size(); ++i)
    out << "    " << actions()[i] << (i + 1 < actions().size() ? "," : "") << "\n";
  out << "  ]\n}";
  return out.str();
}

void reset() {
  actions().clear();
  noted().clear();
  vex::sim_reset();
}

size_t action_count() { return actions().size(); }

}  // namespace sim
