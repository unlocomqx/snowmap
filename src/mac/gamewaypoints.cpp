#include "gamewaypoints.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

#include "json.hpp"
#include "log.h"

namespace snowmap::gamewaypoints {

namespace {

namespace fs = std::filesystem;
using nlohmann::json;
using Clock = std::chrono::steady_clock;

constexpr float kSaveScale = 150.0f;

std::mutex mtx;
std::string level;
std::vector<Waypoint> points;
fs::path loaded_path;
fs::file_time_type loaded_time;
std::string loaded_level;
Clock::time_point next_poll;

fs::path newest_save() {
  const char* home = std::getenv("HOME");
  if (!home) return {};
  std::error_code ec;
  fs::path root = fs::path(home) / "Library/Application Support/Steam/userdata";
  fs::path best;
  fs::file_time_type best_time{};
  for (const auto& user : fs::directory_iterator(root, ec)) {
    fs::path remote = user.path() / "1465360/remote";
    for (const auto& f : fs::directory_iterator(remote, ec)) {
      std::string name = f.path().filename().string();
      if (name.rfind("CompleteSave", 0) != 0 || f.path().extension() != ".cfg") continue;
      auto t = f.last_write_time(ec);
      if (!ec && (best.empty() || t > best_time)) {
        best = f.path();
        best_time = t;
      }
    }
  }
  return best;
}

bool parse(const fs::path& path, const std::string& lvl, std::vector<Waypoint>& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  while (!raw.empty() && raw.back() == '\0') raw.pop_back();
  json j = json::parse(raw, nullptr, false);
  if (j.is_discarded()) return false;
  const json* wps = nullptr;
  for (const char* key : {"CompleteSave", "CompleteSave1", "CompleteSave2", "CompleteSave3"}) {
    if (j.contains(key) && j[key].contains("SslValue") && j[key]["SslValue"].contains("waypoints")) {
      wps = &j[key]["SslValue"]["waypoints"];
      break;
    }
  }
  out.clear();
  if (!wps || !wps->contains(lvl) || !(*wps)[lvl].is_array()) return true;
  for (const auto& w : (*wps)[lvl]) {
    if (!w.contains("point")) continue;
    const auto& p = w["point"];
    if (!p.contains("x") || !p.contains("z") || !p["x"].is_number() || !p["z"].is_number()) continue;
    out.push_back({p["x"].get<float>() * kSaveScale, p["z"].get<float>() * kSaveScale});
  }
  return true;
}

}  // namespace

void set_level(const std::string& lvl) {
  std::lock_guard lock(mtx);
  if (lvl != level) points.clear();
  level = lvl;
  next_poll = {};
}

void poll() {
  auto now = Clock::now();
  std::string lvl;
  {
    std::lock_guard lock(mtx);
    if (now < next_poll) return;
    next_poll = now + std::chrono::seconds(2);
    lvl = level;
  }
  if (lvl.empty()) return;
  fs::path path = newest_save();
  if (path.empty()) return;
  std::error_code ec;
  auto t = fs::last_write_time(path, ec);
  if (ec || (path == loaded_path && t == loaded_time && lvl == loaded_level)) return;
  std::vector<Waypoint> found;
  if (!parse(path, lvl, found)) return;
  loaded_path = path;
  loaded_time = t;
  loaded_level = lvl;
  LOG("gamewaypoints: %zu waypoints for %s from %s", found.size(), lvl.c_str(), path.filename().c_str());
  std::lock_guard lock(mtx);
  points = std::move(found);
}

std::vector<Waypoint> current() {
  std::lock_guard lock(mtx);
  return points;
}

}  // namespace snowmap::gamewaypoints
