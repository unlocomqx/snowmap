#include "tracker.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "config.h"
#include "log.h"
#include "memory.h"
#include "scanner.h"

namespace snowmap::tracker {

namespace {

constexpr const char* kTruckControl = ".?AVTRUCK_CONTROL@combine@@";
constexpr size_t kNodeBytes = 0x400;
constexpr int kMaxDepth = 3;
constexpr size_t kMaxNodes = 2500;
constexpr float kMaxStep = 80.0f;

struct Entry {
  std::vector<int32_t> chain;
  Vec3 last;
  float traveled = 0;
  float still_move = 0;
  float max_abs = 0;
  int jumps = 0;
  int last_sample = -1;
};

std::atomic<bool> running;
std::atomic<bool> want_rescan;
std::atomic<uintptr_t> root_addr;
std::atomic<Phase> current_phase{Phase::Idle};
std::thread worker;

std::mutex status_mtx;
std::string status_text = "starting";

std::mutex finder_mtx;
std::unordered_map<std::string, Entry> entries;
int samples = 0;
int stationary_samples = 0;

void set_status(const char* fmt, ...) {
  char buf[256];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  std::lock_guard lock(status_mtx);
  if (status_text != buf) {
    status_text = buf;
    LOG("tracker: %s", buf);
  }
}

bool plausible_coord(float v) { return std::isfinite(v) && std::fabs(v) < 20000.0f && (v == 0.0f || std::fabs(v) > 1e-3f); }

std::string key_of(const std::vector<int32_t>& chain) {
  return std::string(reinterpret_cast<const char*>(chain.data()), chain.size() * sizeof(int32_t));
}

struct Hit {
  std::vector<int32_t> chain;
  Vec3 value;
};

std::vector<Hit> walk(uintptr_t root) {
  struct Node {
    uintptr_t addr;
    std::vector<int32_t> path;
  };
  std::deque<Node> queue{{root, {}}};
  std::unordered_set<uintptr_t> visited{root};
  std::vector<uint8_t> buf(kNodeBytes);
  std::vector<Hit> hits;
  size_t nodes = 0;

  while (!queue.empty() && nodes < kMaxNodes) {
    Node node = std::move(queue.front());
    queue.pop_front();
    size_t len = kNodeBytes;
    if (!mem::read(node.addr, buf.data(), len)) {
      len = 0x100;
      if (!mem::read(node.addr, buf.data(), len)) continue;
    }
    ++nodes;

    for (size_t off = 0; off + 12 <= len; off += 4) {
      float v[3];
      std::memcpy(v, buf.data() + off, sizeof v);
      if (!plausible_coord(v[0]) || !plausible_coord(v[1]) || !plausible_coord(v[2])) continue;
      if (v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f) continue;
      Hit h{node.path, {v[0], v[1], v[2]}};
      h.chain.push_back(static_cast<int32_t>(off));
      hits.push_back(std::move(h));
    }

    if (static_cast<int>(node.path.size()) >= kMaxDepth) continue;
    for (size_t off = 0; off + 8 <= len; off += 8) {
      uint64_t p;
      std::memcpy(&p, buf.data() + off, sizeof p);
      if (!mem::plausible_pointer(p) || !visited.insert(p).second) continue;
      Node child{p, node.path};
      child.path.push_back(static_cast<int32_t>(off));
      queue.push_back(std::move(child));
    }
  }
  return hits;
}

void snapshot(uintptr_t root, Phase ph) {
  std::vector<Hit> hits = walk(root);

  std::lock_guard lock(finder_mtx);
  const int sample = samples++;
  if (ph == Phase::Stationary) ++stationary_samples;

  for (auto& h : hits) {
    Entry& e = entries[key_of(h.chain)];
    const Vec3& cur = h.value;
    if (e.last_sample < 0) {
      e.chain = std::move(h.chain);
    } else {
      float a0, b0, a1, b1;
      horizontal(e.last, a0, b0);
      horizontal(cur, a1, b1);
      float d = std::hypot(a1 - a0, b1 - b0);
      if (ph == Phase::Stationary)
        e.still_move += d;
      else if (d > kMaxStep)
        ++e.jumps;
      else
        e.traveled += d;
    }
    e.max_abs = std::max({e.max_abs, std::fabs(cur.x), std::fabs(cur.y), std::fabs(cur.z)});
    e.last = cur;
    e.last_sample = sample;
  }

  for (auto it = entries.begin(); it != entries.end();) {
    if (sample - it->second.last_sample > 2)
      it = entries.erase(it);
    else
      ++it;
  }
}

void run() {
  mem::Module mod;
  if (!mem::game_module(mod)) {
    set_status("could not parse game module headers");
    return;
  }

  scanner::Offsets off;
  bool have_vtable = false;
  if (scanner::load_cache(mod, off)) {
    have_vtable = true;
    LOG("tracker: using cached offsets");
  }

  DWORD next_scan = 0;
  DWORD next_snapshot = 0;
  while (running) {
    DWORD now = GetTickCount();
    if (want_rescan.exchange(false)) {
      off = {};
      have_vtable = false;
      root_addr = 0;
      next_scan = 0;
    }

    if (!have_vtable) {
      if (now >= next_scan) {
        have_vtable = scanner::find_vtable(mod, kTruckControl, off.vtable_rva);
        if (!have_vtable) set_status("TRUCK_CONTROL RTTI not found in this build");
        next_scan = now + 10000;
      }
    } else {
      uintptr_t r = scanner::resolve(mod, off);
      if (!r && now >= next_scan) {
        off.global_rva = 0;
        if (scanner::find_global(mod, off)) {
          scanner::save_cache(mod, off);
          r = scanner::resolve(mod, off);
        } else {
          set_status("waiting for TRUCK_CONTROL (leave the garage / load a map)");
        }
        next_scan = now + 3000;
      }
      root_addr = r;
      if (r) set_status("TRUCK_CONTROL at 0x%llX", static_cast<unsigned long long>(r));
    }

    Phase ph = current_phase;
    uintptr_t r = root_addr;
    if (ph != Phase::Idle && r && now >= next_snapshot) {
      snapshot(r, ph);
      next_snapshot = now + 500;
    }
    Sleep(100);
  }
}

}  // namespace

void start() {
  if (running.exchange(true)) return;
  worker = std::thread(run);
}

void stop() {
  if (!running.exchange(false)) return;
  if (worker.joinable()) worker.join();
}

uintptr_t root() { return root_addr; }

std::string status() {
  std::lock_guard lock(status_mtx);
  return status_text;
}

void rescan() { want_rescan = true; }

void horizontal(const Vec3& v, float& a, float& b) {
  a = v.x;
  b = cfg().up_axis == 2 ? v.y : v.z;
}

bool resolve(const std::vector<int32_t>& chain, Vec3& out) {
  uintptr_t addr = root_addr;
  if (!addr || chain.empty()) return false;
  for (size_t i = 0; i + 1 < chain.size(); ++i) {
    uint64_t next;
    if (!mem::read(addr + chain[i], next) || !mem::plausible_pointer(next)) return false;
    addr = next;
  }
  float v[3];
  if (!mem::read(addr + chain.back(), v)) return false;
  if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) return false;
  out = {v[0], v[1], v[2]};
  return true;
}

bool basis(Vec3&, Vec3&) { return false; }

bool position(Vec3& out) { return resolve(cfg().position_chain, out); }

Phase phase() { return current_phase; }
void set_phase(Phase p) { current_phase = p; }

void reset_finder() {
  std::lock_guard lock(finder_mtx);
  entries.clear();
  samples = 0;
  stationary_samples = 0;
}

int finder_samples() {
  std::lock_guard lock(finder_mtx);
  return samples;
}

std::vector<Candidate> top_candidates(size_t n) {
  std::vector<const Entry*> good;
  float best = 0;
  std::lock_guard lock(finder_mtx);
  for (auto& [k, e] : entries) {
    if (e.jumps || e.traveled < 5.0f || e.max_abs <= 1.01f) continue;
    if (stationary_samples > 1 && e.still_move > 1.0f) continue;
    good.push_back(&e);
    best = std::max(best, e.traveled);
  }
  std::erase_if(good, [&](const Entry* e) { return e->traveled < best * 0.5f; });
  std::sort(good.begin(), good.end(), [](const Entry* a, const Entry* b) {
    if (a->chain.size() != b->chain.size()) return a->chain.size() < b->chain.size();
    if (std::fabs(a->traveled - b->traveled) > 1.0f) return a->traveled > b->traveled;
    return a->chain < b->chain;
  });
  if (good.size() > n) good.resize(n);

  std::vector<Candidate> out;
  out.reserve(good.size());
  for (auto* e : good) out.push_back({e->chain, e->last, e->traveled, e->still_move, e->jumps});
  return out;
}

}  // namespace snowmap::tracker
