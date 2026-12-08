#include "tracker.h"

#include <cmath>

#include "config.h"
#include "log.h"
#include "platform.h"

namespace snowmap::tracker {

namespace {

constexpr const char* kDriveLogic = "_ZZN7combine16SINGLETON_OBJECTINS_11DRIVE_LOGICEE7GetThisEvE6s_this";
constexpr const char* kGetTruckMatrix = "_ZNK7combine5TRUCK14GetTruckMatrixEv";
constexpr size_t kDriveTruckOffset = 0x20;

struct Mat44 {
  float m[16];
};
using GetTruckMatrixFn = Mat44 (*)(const void*);

void* const* drive_logic;
GetTruckMatrixFn get_truck_matrix;

const void* drive_truck() {
  if (!drive_logic || !get_truck_matrix) return nullptr;
  auto logic = static_cast<const char*>(*drive_logic);
  if (!logic) return nullptr;
  return *reinterpret_cast<void* const*>(logic + kDriveTruckOffset);
}

bool truck_matrix(Mat44& out) {
  const void* truck = drive_truck();
  if (!truck) return false;
  out = get_truck_matrix(truck);
  for (float v : out.m)
    if (!std::isfinite(v)) return false;
  return true;
}

}  // namespace

void start() {
  drive_logic = static_cast<void* const*>(mac::game_symbol(kDriveLogic));
  get_truck_matrix = reinterpret_cast<GetTruckMatrixFn>(mac::game_symbol(kGetTruckMatrix));
  LOG("tracker: DRIVE_LOGIC %s, GetTruckMatrix %s", drive_logic ? "found" : "MISSING", get_truck_matrix ? "found" : "MISSING");
}

void stop() {}

void rescan() { start(); }

std::string status() {
  if (!drive_logic || !get_truck_matrix) return "game symbols missing (game updated?)";
  if (!*drive_logic) return "waiting for a map";
  if (!drive_truck()) return "no truck selected";
  return "tracking truck";
}

bool position(Vec3& out) {
  Mat44 m;
  if (!truck_matrix(m)) return false;
  out = {m.m[12], m.m[13], m.m[14]};
  return true;
}

bool basis(Vec3& x_axis, Vec3& z_axis) {
  Mat44 m;
  if (!truck_matrix(m)) return false;
  x_axis = {m.m[0], m.m[1], m.m[2]};
  z_axis = {m.m[8], m.m[9], m.m[10]};
  return true;
}

void horizontal(const Vec3& v, float& a, float& b) {
  a = v.x;
  b = cfg().up_axis == 2 ? v.y : v.z;
}

}  // namespace snowmap::tracker
