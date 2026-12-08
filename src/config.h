#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace snowmap {

struct Config {
  int anchor = 1;
  float position_x = 20.0f;
  float position_y = 20.0f;
  float size_px = 320.0f;
  float zoom = 4.0f;
  float opacity = 0.85f;
  bool rotate_with_player = true;
  bool show_player_arrow = true;

#ifdef __APPLE__
  int toggle_key = 0x60;
  int reload_key = 0x61;
  int debug_key = 0x62;
  int zoom_in_key = 0x18;
  int zoom_out_key = 0x1B;
  int waypoint_key = 0x64;
  int clear_waypoints_key = 0x65;
#else
  int toggle_key = 0x74;
  int reload_key = 0x75;
  int debug_key = 0x76;
  int zoom_in_key = 0xBB;
  int zoom_out_key = 0xBD;
  int waypoint_key = 0x77;
  int clear_waypoints_key = 0x78;
#endif

  int pad_modifier_btn = 0;
  int pad_toggle_btn = 0;
  int pad_debug_btn = 0;
  int pad_zoom_in_btn = 0;
  int pad_zoom_out_btn = 0;
  int pad_waypoint_btn = 0;
  int pad_clear_waypoints_btn = 0;

  int min_capture_size_px = 1024;
  int max_capture_size_px = 8192;
  int max_candidates = 12;

  int up_axis = 1;
  std::vector<int32_t> position_chain;
};

struct Waypoint {
  float a = 0;
  float b = 0;
};

struct MapCalibration {
  float world_size = 2048.0f;
  float center_x = 0.0f;
  float center_y = 0.0f;
  bool flip_x = false;
  bool flip_y = true;
  int rotation = 0;
  std::vector<Waypoint> waypoints;
};

Config& cfg();
const std::filesystem::path& data_dir();
void set_data_dir(const std::filesystem::path& dir);

bool load_config();
bool save_config();

bool find_calibration(uint64_t fingerprint, MapCalibration& out);
void set_calibration(uint64_t fingerprint, const MapCalibration& cal);
bool save_calibrations();

std::string format_chain(const std::vector<int32_t>& chain);
bool parse_chain(const std::string& text, std::vector<int32_t>& out);

}  // namespace snowmap
