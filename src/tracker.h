#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace snowmap::tracker {

struct Vec3 {
  float x = 0, y = 0, z = 0;
};

enum class Phase { Idle, Driving, Stationary };

struct Candidate {
  std::vector<int32_t> chain;
  Vec3 value;
  float traveled = 0;
  float still_move = 0;
  int jumps = 0;
};

void start();
void stop();

uintptr_t root();
std::string status();
void rescan();

bool resolve(const std::vector<int32_t>& chain, Vec3& out);
bool position(Vec3& out);
void horizontal(const Vec3& v, float& a, float& b);

Phase phase();
void set_phase(Phase p);
void reset_finder();
int finder_samples();
std::vector<Candidate> top_candidates(size_t n);

}  // namespace snowmap::tracker
