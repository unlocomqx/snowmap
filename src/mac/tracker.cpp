#include "tracker.h"

#include <cmath>

#include "config.h"
#include "log.h"
#include "platform.h"

namespace snowmap::tracker {

namespace {

constexpr const char* kDriveLogic = "_ZZN7combine16SINGLETON_OBJECTINS_11DRIVE_LOGICEE7GetThisEvE6s_this";
constexpr const char* kGetTruckMatrix = "_ZNK7combine5TRUCK14GetTruckMatrixEv";
constexpr const char* kGetTrucks = "_ZN7combine5TRUCK9GetTrucksEv";
constexpr const char* kIsTrailer = "_ZNK7combine5TRUCK9IsTrailerEv";
constexpr const char* kIsInWorld = "_ZNK7combine5TRUCK9IsInWorldEv";
constexpr size_t kDriveTruckOffset = 0x20;
constexpr size_t kMaxTrucks = 512;
constexpr size_t kTruckModelOffset = 0x70;

struct Mat44 {
  float m[16];
};
using GetTruckMatrixFn = Mat44 (*)(const void*);
using GetTrucksFn = void* const* (*)();
using TruckFlagFn = bool (*)(const void*);

void* const* drive_logic;
GetTruckMatrixFn get_truck_matrix;
GetTrucksFn get_trucks;
TruckFlagFn is_trailer;
TruckFlagFn is_in_world;
size_t logged_count = SIZE_MAX;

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
  get_trucks = reinterpret_cast<GetTrucksFn>(mac::game_symbol(kGetTrucks));
  is_trailer = reinterpret_cast<TruckFlagFn>(mac::game_symbol(kIsTrailer));
  is_in_world = reinterpret_cast<TruckFlagFn>(mac::game_symbol(kIsInWorld));
  LOG("tracker: DRIVE_LOGIC %s, GetTruckMatrix %s, GetTrucks %s", drive_logic ? "found" : "MISSING",
      get_truck_matrix ? "found" : "MISSING", get_trucks && is_trailer && is_in_world ? "found" : "MISSING");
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

std::vector<Vehicle> vehicles() {
  std::vector<Vehicle> out;
  if (!get_trucks || !is_trailer || !is_in_world || !get_truck_matrix || !drive_logic || !*drive_logic) return out;
  void* const* list = get_trucks();
  if (!list) return out;
  auto begin = static_cast<void* const*>(list[0]);
  auto end = static_cast<void* const*>(list[1]);
  if (!begin || end < begin || static_cast<size_t>(end - begin) > kMaxTrucks) return out;
  const void* driven = drive_truck();
  size_t count = static_cast<size_t>(end - begin);
  bool log_all = count != logged_count;
  logged_count = count;
  size_t trucks = 0, trailers = 0;
  for (auto it = begin; it != end; ++it) {
    const void* truck = *it;
    if (!truck || truck == driven) continue;
    if (!*reinterpret_cast<void* const*>(static_cast<const char*>(truck) + kTruckModelOffset)) continue;
    Mat44 m = get_truck_matrix(truck);
    bool finite = true;
    for (float v : m.m) finite = finite && std::isfinite(v);
    Vehicle v;
    horizontal({m.m[12], m.m[13], m.m[14]}, v.a, v.b);
    v.trailer = is_trailer(truck);
    bool sane = finite && std::fabs(v.a) < 20000.0f && std::fabs(v.b) < 20000.0f && (v.a != 0.0f || v.b != 0.0f);
    if (log_all)
      LOG("tracker: vehicle %p trailer=%d in_world=%d pos %.1f, %.1f%s", truck, v.trailer, is_in_world(truck), v.a, v.b,
          sane ? "" : " (skipped)");
    if (!sane) continue;
    horizontal({m.m[0], m.m[1], m.m[2]}, v.xa, v.xb);
    horizontal({m.m[8], m.m[9], m.m[10]}, v.za, v.zb);
    (v.trailer ? trailers : trucks)++;
    out.push_back(v);
  }
  if (log_all) LOG("tracker: %zu vehicles in level, %zu trucks and %zu trailers shown", count, trucks, trailers);
  return out;
}

void horizontal(const Vec3& v, float& a, float& b) {
  a = v.x;
  b = cfg().up_axis == 2 ? v.y : v.z;
}

}  // namespace snowmap::tracker
