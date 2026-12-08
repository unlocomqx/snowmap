#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace snowmap::tracker {

struct Vec3 {
  float x = 0, y = 0, z = 0;
};

void start();
void stop();

std::string status();
void rescan();

bool position(Vec3& out);
bool basis(Vec3& x_axis, Vec3& z_axis);
void horizontal(const Vec3& v, float& a, float& b);

#ifdef __APPLE__
struct Vehicle {
  float a = 0, b = 0;
  float xa = 0, xb = 0, za = 0, zb = 0;
  bool trailer = false;
};

std::vector<Vehicle> vehicles();
#endif

#ifdef _WIN32
enum class Phase { Idle, Driving, Stationary };

struct Candidate {
  std::vector<int32_t> chain;
  Vec3 value;
  float traveled = 0;
  float still_move = 0;
  int jumps = 0;
};

uintptr_t root();
bool resolve(const std::vector<int32_t>& chain, Vec3& out);
Phase phase();
void set_phase(Phase p);
void reset_finder();
int finder_samples();
std::vector<Candidate> top_candidates(size_t n);
#endif

}  // namespace snowmap::tracker
