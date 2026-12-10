#include "minimap.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "config.h"
#include "imgui.h"
#include "log.h"
#include "overlay.h"
#include "textures.h"
#include "tracker.h"

#ifdef __APPLE__
#include "gamewaypoints.h"
#include "pois.h"
#endif

namespace snowmap::minimap {

MapPoint to_uv(float a, float b, const MapCalibration& cal) {
  float size = cal.world_size > 1.0f ? cal.world_size : 1.0f;
  float x = (a - cal.center_x) / size * (cal.flip_x ? -1.0f : 1.0f);
  float y = (b - cal.center_y) / size * (cal.flip_y ? -1.0f : 1.0f);
  for (int i = 0; i < (cal.rotation & 3); ++i) {
    float t = x;
    x = -y;
    y = t;
  }
  return {x + 0.5f, y + 0.5f};
}

namespace {

bool shown = true;
MapPoint last_uv;
bool has_last = false;
float heading_rad = 0;
float last_wa = 0, last_wb = 0;

int axis_votes[4];
#ifdef __APPLE__
int locked_axis = 0;
#else
int locked_axis = -1;
#endif

ImVec2 rotate(ImVec2 p, float a) {
  float c = std::cos(a), s = std::sin(a);
  return {p.x * c - p.y * s, p.x * s + p.y * c};
}

uint64_t current_fp() {
  uint64_t fp = 0;
  textures::current(&fp);
  return fp;
}

MapCalibration calibration() {
  MapCalibration cal;
  find_calibration(current_fp(), cal);
  return cal;
}

void store(uint64_t fp, const MapCalibration& cal) {
  set_calibration(fp, cal);
  if (fp) save_calibrations();
}

bool axis_dir(int axis, float& da, float& db) {
  tracker::Vec3 x, z;
  if (!tracker::basis(x, z)) return false;
  tracker::horizontal(axis < 2 ? x : z, da, db);
  if (axis & 1) {
    da = -da;
    db = -db;
  }
  float len = std::hypot(da, db);
  if (len < 1e-4f) return false;
  da /= len;
  db /= len;
  return true;
}

void vote_axis(float ma, float mb) {
  if (locked_axis >= 0) return;
  float len = std::hypot(ma, mb);
  if (len < 1e-4f) return;
  ma /= len;
  mb /= len;
  for (int axis = 0; axis < 4; ++axis) {
    float da, db;
    if (axis_dir(axis, da, db) && da * ma + db * mb > 0.9f) ++axis_votes[axis];
  }
  int total = axis_votes[0] + axis_votes[1] + axis_votes[2] + axis_votes[3];
  if (total < 40) return;
  int best = static_cast<int>(std::max_element(axis_votes, axis_votes + 4) - axis_votes);
  if (axis_votes[best] * 10 >= total * 8) {
    locked_axis = best;
    LOG("minimap: heading axis %d locked", best);
  } else if (total > 400) std::fill(axis_votes, axis_votes + 4, 0);
}

bool axis_heading(float wa, float wb, const MapCalibration& cal, float& out) {
  float da, db;
  if (locked_axis < 0 || !axis_dir(locked_axis, da, db)) return false;
  MapPoint p0 = to_uv(wa, wb, cal), p1 = to_uv(wa + da * 10.0f, wb + db * 10.0f, cal);
  out = std::atan2(p1.u - p0.u, -(p1.v - p0.v));
  return true;
}

void update_heading(float wa, float wb, const MapPoint& uv, const MapCalibration& cal) {
  float exact;
  if (axis_heading(wa, wb, cal, exact)) heading_rad = exact;
  if (!has_last) {
    last_uv = uv;
    last_wa = wa;
    last_wb = wb;
    has_last = true;
    return;
  }
  float moved = std::hypot(wa - last_wa, wb - last_wb);
  if (moved < 0.4f) return;
  if (moved < 50.0f) {
    vote_axis(wa - last_wa, wb - last_wb);
    if (locked_axis >= 0) {
      last_uv = uv;
      last_wa = wa;
      last_wb = wb;
      return;
    }
    float target = std::atan2(uv.u - last_uv.u, -(uv.v - last_uv.v));
    float diff = std::remainder(target - heading_rad, 2.0f * 3.14159265f);
    heading_rad += diff * 0.35f;
  }
  last_uv = uv;
  last_wa = wa;
  last_wb = wb;
}

ImVec2 marker_pos(const Waypoint& w, const MapCalibration& cal, const MapPoint& uv, ImVec2 center, float size, float half,
                  float rot, bool& inside) {
  const float limit = size * 0.5f - 7.0f;
  MapPoint p = to_uv(w.a, w.b, cal);
  ImVec2 d = rotate({(p.u - uv.u) / half * size * 0.5f, (p.v - uv.v) / half * size * 0.5f}, -rot);
  float m = std::max(std::fabs(d.x), std::fabs(d.y));
  inside = m <= limit;
  if (!inside) {
    d.x *= limit / m;
    d.y *= limit / m;
  }
  return {center.x + d.x, center.y + d.y};
}

void draw_waypoints(ImDrawList* dl, const MapCalibration& cal, const std::vector<Waypoint>& game, const MapPoint& uv, float a,
                    float b, ImVec2 center, float size, float half, float rot, ImU32 alpha) {
  float nearest = -1.0f;
  auto track = [&](const Waypoint& w) {
    float dist = std::hypot(w.a - a, w.b - b);
    if (nearest < 0 || dist < nearest) nearest = dist;
  };
  for (const auto& w : game) {
    bool inside;
    ImVec2 c = marker_pos(w, cal, uv, center, size, half, rot, inside);
    float r = inside ? 6.0f : 4.5f;
    dl->AddCircleFilled(c, r, inside ? IM_COL32(255, 140, 30, alpha) : IM_COL32(255, 140, 30, alpha / 2));
    dl->AddCircle(c, r, IM_COL32(10, 10, 10, alpha), 0, 1.0f);
    track(w);
  }
  for (size_t i = 0; i < cal.waypoints.size(); ++i) {
    const auto& w = cal.waypoints[i];
    bool inside;
    ImVec2 c = marker_pos(w, cal, uv, center, size, half, rot, inside);
    float r = inside ? 6.0f : 4.5f;
    ImVec2 pts[4] = {{c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}};
    dl->AddConvexPolyFilled(pts, 4, inside ? IM_COL32(60, 200, 255, alpha) : IM_COL32(60, 200, 255, alpha / 2));
    dl->AddPolyline(pts, 4, IM_COL32(10, 10, 10, alpha), ImDrawFlags_Closed, 1.0f);
    char label[8];
    snprintf(label, sizeof label, "%zu", i + 1);
    dl->AddText({c.x + r + 2.0f, c.y - 7.0f}, IM_COL32(255, 255, 255, alpha), label);
    track(w);
  }
  if (nearest >= 0) {
    char text[32];
    if (nearest >= 1000.0f)
      snprintf(text, sizeof text, "WP %.1f km", nearest / 1000.0f);
    else
      snprintf(text, sizeof text, "WP %.0f m", nearest);
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImVec2 pos{center.x - ts.x * 0.5f, center.y + size * 0.5f - ts.y - 4.0f};
    dl->AddRectFilled({pos.x - 4, pos.y - 1}, {pos.x + ts.x + 4, pos.y + ts.y + 1}, IM_COL32(0, 0, 0, 160), 3.0f);
    dl->AddText(pos, IM_COL32(255, 255, 255, 255), text);
  }
}

#ifdef __APPLE__
struct Icon {
  ImDrawList* dl;
  ImVec2 c, fwd, right;
  float k;

  ImVec2 at(float x, float y) const { return {c.x + (right.x * x + fwd.x * y) * k, c.y + (right.y * x + fwd.y * y) * k}; }

  void box(float x0, float y0, float x1, float y1, ImU32 fill, ImU32 outline) const {
    ImVec2 pts[4] = {at(x0, y0), at(x1, y0), at(x1, y1), at(x0, y1)};
    dl->AddConvexPolyFilled(pts, 4, fill);
    if (outline) dl->AddPolyline(pts, 4, outline, ImDrawFlags_Closed, 1.0f);
  }

  void wheels(std::initializer_list<float> ys, float half_w, ImU32 col) const {
    for (float y : ys) {
      box(-half_w - 1.2f, y - 1.0f, -half_w + 0.3f, y + 1.0f, col, 0);
      box(half_w - 0.3f, y - 1.0f, half_w + 1.2f, y + 1.0f, col, 0);
    }
  }
};

void draw_pois(ImDrawList* dl, const MapCalibration& cal, const MapPoint& uv, ImVec2 center, float size, float half, float rot,
               ImU32 alpha) {
  const float limit = size * 0.5f - 8.0f;
  const ImU32 outline = IM_COL32(10, 10, 10, alpha);
  const ImU32 wood = IM_COL32(235, 205, 150, alpha);
  const ImU32 roof = IM_COL32(200, 70, 50, alpha);
  const float k = std::max(1.0f, size * 0.0035f);
  const ImU32 white = IM_COL32(255, 255, 255, alpha);
  for (const auto& p : pois::current()) {
    int kind = p.icon == "watchTowerImg"    ? 0
               : p.icon == "garageImg"      ? 1
               : p.icon == "fuelStationImg" ? 2
               : p.icon == "trailerShopImg" ? 3
               : p.icon == "upgradeCreateImg" ? 4
                                              : -1;
    if (kind < 0) continue;
    MapPoint q = to_uv(p.a, p.b, cal);
    ImVec2 d = rotate({(q.u - uv.u) / half * size * 0.5f, (q.v - uv.v) / half * size * 0.5f}, -rot);
    if (std::fabs(d.x) > limit || std::fabs(d.y) > limit) continue;
    const ImVec2 c{center.x + d.x, center.y + d.y};
    auto at = [&](float x, float y) { return ImVec2{c.x + x * k, c.y + y * k}; };
    if (kind > 0) {
      static const ImU32 fills[] = {0, IM_COL32(40, 110, 220, 255), IM_COL32(225, 60, 45, 255), IM_COL32(150, 80, 210, 255),
                                    IM_COL32(60, 170, 70, 255)};
      const ImU32 fill = (fills[kind] & 0x00ffffff) | (alpha << 24);
      dl->AddRectFilled(at(-5.5f, -5.5f), at(5.5f, 5.5f), fill, 2.0f * k);
      dl->AddRect(at(-5.5f, -5.5f), at(5.5f, 5.5f), outline, 2.0f * k, 0, 1.0f);
      if (kind == 1) {
        dl->AddTriangleFilled(at(-4.0f, -0.5f), at(0.0f, -4.0f), at(4.0f, -0.5f), white);
        dl->AddRectFilled(at(-2.8f, -0.5f), at(2.8f, 3.8f), white);
        dl->AddRectFilled(at(-1.2f, 1.0f), at(1.2f, 3.8f), fill);
      } else if (kind == 2) {
        dl->AddRectFilled(at(-3.2f, -3.8f), at(1.0f, 3.8f), white);
        dl->AddRectFilled(at(-2.4f, -2.8f), at(0.2f, -0.8f), fill);
        dl->AddLine(at(1.0f, -2.0f), at(3.0f, -0.5f), white, 1.2f * k);
        dl->AddLine(at(3.0f, -0.5f), at(3.0f, 2.8f), white, 1.2f * k);
      } else if (kind == 3) {
        dl->AddRectFilled(at(-4.0f, -2.8f), at(2.5f, 1.8f), white);
        dl->AddLine(at(2.5f, 0.5f), at(4.2f, 0.5f), white, 1.2f * k);
        dl->AddCircleFilled(at(-2.0f, 2.8f), 1.3f * k, white);
        dl->AddCircleFilled(at(0.5f, 2.8f), 1.3f * k, white);
      } else {
        dl->AddTriangleFilled(at(0.0f, -4.2f), at(4.0f, 0.2f), at(-4.0f, 0.2f), white);
        dl->AddRectFilled(at(-1.6f, 0.2f), at(1.6f, 4.0f), white);
      }
      continue;
    }
    for (float w : {2.6f, 1.2f}) {
      const ImU32 col = w > 2.0f ? outline : wood;
      dl->AddLine(at(-2.5f, 0.0f), at(-4.5f, 7.0f), col, w);
      dl->AddLine(at(2.5f, 0.0f), at(4.5f, 7.0f), col, w);
      dl->AddLine(at(-3.4f, 3.5f), at(3.4f, 3.5f), col, w);
    }
    dl->AddRectFilled(at(-3.5f, -4.0f), at(3.5f, 0.5f), wood);
    dl->AddRect(at(-3.5f, -4.0f), at(3.5f, 0.5f), outline, 0.0f, 0, 1.0f);
    dl->AddRectFilled(at(-2.0f, -3.0f), at(2.0f, -1.2f), outline);
    ImVec2 tri[3] = {at(-5.0f, -4.0f), at(0.0f, -8.0f), at(5.0f, -4.0f)};
    dl->AddTriangleFilled(tri[0], tri[1], tri[2], roof);
    dl->AddTriangle(tri[0], tri[1], tri[2], outline, 1.0f);
  }
}

bool vehicle_dir(const tracker::Vehicle& v, const MapCalibration& cal, const MapPoint& p, float rot, ImVec2& out) {
  if (locked_axis < 0) return false;
  float da = locked_axis < 2 ? v.xa : v.za, db = locked_axis < 2 ? v.xb : v.zb;
  if (locked_axis & 1) {
    da = -da;
    db = -db;
  }
  float len = std::hypot(da, db);
  if (len < 1e-4f) return false;
  MapPoint q = to_uv(v.a + da / len * 10.0f, v.b + db / len * 10.0f, cal);
  ImVec2 dir = rotate({q.u - p.u, q.v - p.v}, -rot);
  float n = std::hypot(dir.x, dir.y);
  if (n < 1e-9f) return false;
  out = {dir.x / n, dir.y / n};
  return true;
}

void draw_vehicles(ImDrawList* dl, const MapCalibration& cal, const MapPoint& uv, ImVec2 center, float size, float half, float rot,
                   ImU32 alpha) {
  const float limit = size * 0.5f - 10.0f;
  const ImU32 outline = IM_COL32(10, 10, 10, alpha);
  const ImU32 tyre = IM_COL32(20, 20, 20, alpha);
  for (const auto& v : tracker::vehicles()) {
    MapPoint p = to_uv(v.a, v.b, cal);
    ImVec2 d = rotate({(p.u - uv.u) / half * size * 0.5f, (p.v - uv.v) / half * size * 0.5f}, -rot);
    if (std::fabs(d.x) > limit || std::fabs(d.y) > limit) continue;
    ImVec2 fwd{0.0f, -1.0f};
    vehicle_dir(v, cal, p, rot, fwd);
    Icon icon{dl, {center.x + d.x, center.y + d.y}, fwd, {-fwd.y, fwd.x}, 1.35f};
    if (v.trailer) {
      const ImU32 body = IM_COL32(190, 120, 255, alpha);
      dl->AddLine(icon.at(0.0f, 3.0f), icon.at(0.0f, 6.5f), outline, 2.5f);
      dl->AddLine(icon.at(0.0f, 3.0f), icon.at(0.0f, 6.0f), body, 1.2f);
      icon.wheels({-5.0f, -2.6f}, 3.0f, tyre);
      icon.box(-3.0f, -6.5f, 3.0f, 3.0f, body, outline);
      continue;
    }
    const ImU32 body = IM_COL32(80, 220, 110, alpha);
    icon.wheels({4.6f, -2.0f, -4.6f}, 3.2f, tyre);
    icon.box(-3.2f, -6.5f, 3.2f, 1.8f, IM_COL32(50, 160, 80, alpha), outline);
    icon.box(-3.2f, 2.6f, 3.2f, 7.0f, body, outline);
    icon.box(-2.4f, 5.4f, 2.4f, 6.4f, IM_COL32(200, 240, 255, alpha), 0);
  }
}
#endif

void draw_arrow(ImDrawList* dl, ImVec2 c, float angle, float size) {
  ImVec2 pts[4] = {{0, -size}, {size * 0.6f, size * 0.7f}, {0, size * 0.35f}, {-size * 0.6f, size * 0.7f}};
  for (auto& p : pts) {
    p = rotate(p, angle);
    p.x += c.x;
    p.y += c.y;
  }
  dl->AddConcavePolyFilled(pts, 4, IM_COL32(255, 210, 40, 255));
  dl->AddPolyline(pts, 4, IM_COL32(20, 20, 20, 255), ImDrawFlags_Closed, 1.5f);
}

void handle_drag(ImVec2& tl, float size) {
  auto& c = cfg();
  ImGuiIO& io = ImGui::GetIO();
  ImGui::SetNextWindowPos(tl);
  ImGui::SetNextWindowSize({size, size});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
  if (ImGui::Begin("##minimap_drag", nullptr, flags)) {
    ImGui::InvisibleButton("##drag", {size, size});
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    if (ImGui::IsItemActive() && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
      tl.x = std::clamp(tl.x + io.MouseDelta.x, 0.0f, std::max(0.0f, io.DisplaySize.x - size));
      tl.y = std::clamp(tl.y + io.MouseDelta.y, 0.0f, std::max(0.0f, io.DisplaySize.y - size));
      if (c.anchor == 4) c.anchor = 0;
      c.position_x = (c.anchor & 1) ? io.DisplaySize.x - tl.x - size : tl.x;
      c.position_y = (c.anchor & 2) ? io.DisplaySize.y - tl.y - size : tl.y;
    }
    if (ImGui::IsItemDeactivated()) save_config();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

}  // namespace

void toggle() { shown = !shown; }
bool visible() { return shown; }
float heading() { return heading_rad; }
bool heading_locked() { return locked_axis >= 0; }

MapPoint world_to_uv(float a, float b) { return to_uv(a, b, calibration()); }

void add_waypoint() {
  tracker::Vec3 p;
  if (!tracker::position(p)) return;
  float a, b;
  tracker::horizontal(p, a, b);
  uint64_t fp = current_fp();
  MapCalibration cal;
  find_calibration(fp, cal);
  cal.waypoints.push_back({a, b});
  store(fp, cal);
}

void clear_waypoints() {
  uint64_t fp = current_fp();
  MapCalibration cal;
  if (!find_calibration(fp, cal) || cal.waypoints.empty()) return;
  cal.waypoints.clear();
  store(fp, cal);
}

void remove_waypoint(size_t index) {
  uint64_t fp = current_fp();
  MapCalibration cal;
  if (!find_calibration(fp, cal) || index >= cal.waypoints.size()) return;
  cal.waypoints.erase(cal.waypoints.begin() + static_cast<std::ptrdiff_t>(index));
  store(fp, cal);
}

bool player_uv(MapPoint& out) {
  tracker::Vec3 p;
  if (!tracker::position(p)) return false;
  float a, b;
  tracker::horizontal(p, a, b);
  out = to_uv(a, b, calibration());
  return true;
}

void draw() {
  tracker::Vec3 pos;
  bool have_pos = tracker::position(pos);
  MapCalibration cal = calibration();
  MapPoint uv;
  float a = 0, b = 0;
  if (have_pos) {
    tracker::horizontal(pos, a, b);
    uv = to_uv(a, b, cal);
    update_heading(a, b, uv, cal);
  }
  if (!shown) return;

  auto& c = cfg();
  ImGuiIO& io = ImGui::GetIO();
  float size = c.size_px;
  ImVec2 tl{c.anchor == 4 ? (io.DisplaySize.x - size) * 0.5f : (c.anchor & 1) ? io.DisplaySize.x - c.position_x - size : c.position_x,
            (c.anchor & 2) ? io.DisplaySize.y - c.position_y - size : c.position_y};
  if (overlay::debug_visible()) handle_drag(tl, size);
  ImVec2 br{tl.x + size, tl.y + size};
  ImVec2 center{tl.x + size * 0.5f, tl.y + size * 0.5f};
  ImU32 alpha = static_cast<ImU32>(std::clamp(c.opacity, 0.0f, 1.0f) * 255.0f);
  ImDrawList* dl = ImGui::GetBackgroundDrawList();

  dl->AddRectFilled(tl, br, IM_COL32(15, 18, 22, alpha));
  ImTextureID tex = textures::current();

  if (tex && have_pos) {
    float rot = c.rotate_with_player ? heading_rad : 0.0f;
    float half = 0.5f / std::max(c.zoom, 1.0f);
    ImVec2 corners[4] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    ImVec2 screen[4], uvs[4];
    for (int i = 0; i < 4; ++i) {
      screen[i] = {center.x + corners[i].x * size * 0.5f, center.y + corners[i].y * size * 0.5f};
      ImVec2 o = rotate({corners[i].x * half, corners[i].y * half}, rot);
      uvs[i] = {uv.u + o.x, uv.v + o.y};
    }
    dl->AddImageQuad(ImTextureRef(tex), screen[0], screen[1], screen[2],
                     screen[3], uvs[0], uvs[1], uvs[2], uvs[3], IM_COL32(255, 255, 255, alpha));
#ifdef __APPLE__
    draw_pois(dl, cal, uv, center, size, half, rot, alpha);
    draw_vehicles(dl, cal, uv, center, size, half, rot, alpha);
    draw_waypoints(dl, cal, gamewaypoints::current(), uv, a, b, center, size, half, rot, alpha);
#else
    draw_waypoints(dl, cal, {}, uv, a, b, center, size, half, rot, alpha);
#endif
    if (c.show_player_arrow) draw_arrow(dl, center, c.rotate_with_player ? 0.0f : heading_rad, std::max(7.0f, size * 0.035f));
  } else {
    const char* msg = !tex ? "No map texture\nPress F7 to pick one" : "No truck position\nPress F7 to find it";
    ImVec2 ts = ImGui::CalcTextSize(msg);
    dl->AddText({center.x - ts.x * 0.5f, center.y - ts.y * 0.5f}, IM_COL32(220, 220, 220, 255), msg);
  }
  dl->AddRect(tl, br, IM_COL32(230, 230, 230, alpha), 0.0f, 0, 2.0f);
}

}  // namespace snowmap::minimap
