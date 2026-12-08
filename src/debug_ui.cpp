#include "debug_ui.h"

#include <cmath>
#include <cstdio>
#include <string>

#include "config.h"
#include "imgui.h"
#include "minimap.h"
#include "overlay.h"
#include "textures.h"
#include "tracker.h"

namespace snowmap::debug_ui {

namespace {

struct ScalePoint {
  bool set = false;
  float a = 0, b = 0, u = 0, v = 0;
};
ScalePoint scale_point;
char chain_buf[128];
bool chain_buf_init = false;

ImTextureRef tex_ref(ID3D11ShaderResourceView* srv) {
  return ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(srv)));
}

const char* format_name(DXGI_FORMAT f) {
  switch (f) {
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC1_TYPELESS:
      return "BC1";
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC2_TYPELESS:
      return "BC2";
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC3_TYPELESS:
      return "BC3";
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
    case DXGI_FORMAT_BC4_TYPELESS:
      return "BC4";
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM:
    case DXGI_FORMAT_BC5_TYPELESS:
      return "BC5";
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB:
    case DXGI_FORMAT_BC7_TYPELESS:
      return "BC7";
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
      return "RGBA8";
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
      return "BGRA8";
    default:
      return "other";
  }
}

void world_center_for(float a, float b, float u, float v, MapCalibration& cal) {
  float x = u - 0.5f, y = v - 0.5f;
  for (int i = 0; i < (cal.rotation & 3); ++i) {
    float t = x;
    x = y;
    y = -t;
  }
  cal.center_x = a - x * cal.world_size * (cal.flip_x ? -1.0f : 1.0f);
  cal.center_y = b - y * cal.world_size * (cal.flip_y ? -1.0f : 1.0f);
}

void status_tab() {
  ImGui::Text("Tracker: %s", tracker::status().c_str());
  ImGui::Text("TRUCK_CONTROL: 0x%llX", static_cast<unsigned long long>(tracker::root()));
  ImGui::Text("Position chain: %s", cfg().position_chain.empty() ? "(none)" : format_chain(cfg().position_chain).c_str());
  tracker::Vec3 p;
  if (tracker::position(p))
    ImGui::Text("Position: %.2f  %.2f  %.2f", p.x, p.y, p.z);
  else
    ImGui::TextDisabled("Position: unavailable");
  ImGui::Text("Heading: %.1f deg", minimap::heading() * 57.2958f);
  uint64_t fp = 0;
  ImGui::Text("Map texture: %s (fp %016llx)", textures::current(&fp) ? "selected" : "none", static_cast<unsigned long long>(fp));
  if (ImGui::Button("Rescan offsets")) tracker::rescan();
}

void map_tab() {
  auto& c = cfg();
  uint64_t fp = 0;
  ID3D11ShaderResourceView* srv = textures::current(&fp);

  if (srv) {
    MapCalibration cal;
    find_calibration(fp, cal);
    bool changed = false;

    ImGui::SeparatorText("Calibration");
    ImGui::TextWrapped(
        "Click your truck's real spot on the preview to align. For scale: click once, drive far away, enable 'scale mode', click "
        "again.");
    const float preview = 360.0f;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Image(tex_ref(srv), {preview, preview});
    ImDrawList* dl = ImGui::GetWindowDrawList();

    tracker::Vec3 pos;
    bool have_pos = tracker::position(pos);
    float a = 0, b = 0;
    if (have_pos) tracker::horizontal(pos, a, b);

    minimap::MapPoint uv;
    for (size_t i = 0; i < cal.waypoints.size(); ++i) {
      minimap::MapPoint w = minimap::world_to_uv(cal.waypoints[i].a, cal.waypoints[i].b);
      dl->AddCircleFilled({origin.x + w.u * preview, origin.y + w.v * preview}, 4.0f, IM_COL32(60, 200, 255, 255));
    }
    if (minimap::player_uv(uv))
      dl->AddCircleFilled({origin.x + uv.u * preview, origin.y + uv.v * preview}, 5.0f, IM_COL32(255, 60, 60, 255));
    if (scale_point.set)
      dl->AddCircle({origin.x + scale_point.u * preview, origin.y + scale_point.v * preview}, 6.0f, IM_COL32(60, 200, 255, 255),
                    0, 2.0f);

    static bool scale_mode = false;
    if (ImGui::IsItemClicked() && have_pos) {
      ImVec2 m = ImGui::GetIO().MousePos;
      float u = (m.x - origin.x) / preview, v = (m.y - origin.y) / preview;
      if (scale_mode && scale_point.set) {
        float dw = std::hypot(a - scale_point.a, b - scale_point.b);
        float du = std::hypot(u - scale_point.u, v - scale_point.v);
        if (dw > 20.0f && du > 0.01f) cal.world_size = dw / du;
        scale_mode = false;
      }
      scale_point = {true, a, b, u, v};
      world_center_for(a, b, u, v, cal);
      changed = true;
    }
    ImGui::Checkbox("Scale mode (next click sets size)", &scale_mode);

    changed |= ImGui::DragFloat("World size (m)", &cal.world_size, 4.0f, 100.0f, 20000.0f, "%.0f");
    changed |= ImGui::DragFloat("Center X", &cal.center_x, 1.0f);
    changed |= ImGui::DragFloat("Center Y", &cal.center_y, 1.0f);
    changed |= ImGui::Checkbox("Flip X", &cal.flip_x);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Flip Y", &cal.flip_y);
    const char* rots[] = {"0", "90", "180", "270"};
    changed |= ImGui::Combo("Rotation", &cal.rotation, rots, 4);
    if (changed) set_calibration(fp, cal);
    if (ImGui::Button("Save calibration")) save_calibrations();
    ImGui::SameLine();
    if (ImGui::Button("Drop texture")) textures::unselect();

    ImGui::SeparatorText("Waypoints");
    ImGui::Text("Add at truck: F8 (waypoint_key), clear all: F9 (clear_waypoints_key)");
    if (ImGui::Button("Add at truck")) minimap::add_waypoint();
    ImGui::SameLine();
    if (ImGui::Button("Clear all")) minimap::clear_waypoints();
    for (size_t i = 0; i < cal.waypoints.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      float dist = have_pos ? std::hypot(cal.waypoints[i].a - a, cal.waypoints[i].b - b) : 0.0f;
      ImGui::Text("%zu: %.0f, %.0f  (%.0f m)", i + 1, cal.waypoints[i].a, cal.waypoints[i].b, dist);
      ImGui::SameLine();
      if (ImGui::SmallButton("Delete")) minimap::remove_waypoint(i);
      ImGui::PopID();
    }
  } else {
    ImGui::TextWrapped("No map texture selected. Open the in-game map once so the game loads it, then pick it below.");
  }

  ImGui::SeparatorText("Captured square textures (newest first)");
  ImGui::Text("Size filter: %d - %d px", c.min_capture_size_px, c.max_capture_size_px);
  for (const auto& t : textures::list()) {
    ImGui::PushID(t.id);
    if (t.srv)
      ImGui::Image(tex_ref(t.srv), {96, 96});
    else
      ImGui::Dummy({96, 96});
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::Text("#%d  %ux%u  %s  mips %u", t.id, t.width, t.height, format_name(t.format), t.mips);
    if (t.hashed)
      ImGui::Text("fp %016llx%s", static_cast<unsigned long long>(t.fingerprint), t.calibrated ? "  (known map)" : "");
    else
      ImGui::TextDisabled("hashing...");
    ImGui::BeginDisabled(!t.srv);
    if (ImGui::Button("Use as map")) textures::select(t.id);
    ImGui::EndDisabled();
    ImGui::EndGroup();
    ImGui::PopID();
  }
}

void finder_tab() {
  auto& c = cfg();
  ImGui::TextWrapped(
      "1. Start 'Record driving' and drive around for 20-30 s.\n2. Stop the truck, start 'Record stopped' and rotate the camera "
      "for 10 s "
      "(this drops camera positions).\n3. Pick a candidate that matches your truck and press Use.");
  auto ph = tracker::phase();
  if (!tracker::root()) ImGui::TextColored({1, 0.5f, 0.3f, 1}, "TRUCK_CONTROL not found yet; load a map first.");

  if (ImGui::RadioButton("Idle", ph == tracker::Phase::Idle)) tracker::set_phase(tracker::Phase::Idle);
  ImGui::SameLine();
  if (ImGui::RadioButton("Record driving", ph == tracker::Phase::Driving)) tracker::set_phase(tracker::Phase::Driving);
  ImGui::SameLine();
  if (ImGui::RadioButton("Record stopped", ph == tracker::Phase::Stationary)) tracker::set_phase(tracker::Phase::Stationary);
  ImGui::SameLine();
  if (ImGui::Button("Reset")) tracker::reset_finder();
  ImGui::Text("Samples: %d", tracker::finder_samples());

  if (ImGui::BeginTable("cands", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY, {0, 260})) {
    ImGui::TableSetupColumn("Chain");
    ImGui::TableSetupColumn("Live value");
    ImGui::TableSetupColumn("Driven m");
    ImGui::TableSetupColumn("");
    ImGui::TableHeadersRow();
    int i = 0;
    for (const auto& cand : tracker::top_candidates(40)) {
      ImGui::PushID(i++);
      tracker::Vec3 live;
      bool ok = tracker::resolve(cand.chain, live);
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(format_chain(cand.chain).c_str());
      ImGui::TableNextColumn();
      if (ok)
        ImGui::Text("%.1f %.1f %.1f", live.x, live.y, live.z);
      else
        ImGui::TextDisabled("-");
      ImGui::TableNextColumn();
      ImGui::Text("%.0f", cand.traveled);
      ImGui::TableNextColumn();
      if (ImGui::SmallButton("Use")) {
        c.position_chain = cand.chain;
        chain_buf_init = false;
        save_config();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  ImGui::SeparatorText("Manual chain");
  if (!chain_buf_init) {
    snprintf(chain_buf, sizeof chain_buf, "%s", format_chain(c.position_chain).c_str());
    chain_buf_init = true;
  }
  ImGui::InputText("Offsets (ptr,...,float3)", chain_buf, sizeof chain_buf);
  if (ImGui::Button("Apply")) {
    std::vector<int32_t> parsed;
    if (parse_chain(chain_buf, parsed)) {
      c.position_chain = parsed;
      save_config();
    }
  }
  ImGui::SameLine();
  const char* axes[] = {"", "Y up (use X,Z)", "Z up (use X,Y)"};
  if (ImGui::Combo("Up axis", &c.up_axis, axes, 3) && c.up_axis == 0) c.up_axis = 1;
}

void options_tab() {
  auto& c = cfg();
  const char* anchors[] = {"Top left", "Top right", "Bottom left", "Bottom right"};
  ImGui::Combo("Anchor", &c.anchor, anchors, 4);
  ImGui::DragFloat("Offset X", &c.position_x, 1.0f, 0.0f, 4000.0f, "%.0f");
  ImGui::DragFloat("Offset Y", &c.position_y, 1.0f, 0.0f, 4000.0f, "%.0f");
  ImGui::DragFloat("Size", &c.size_px, 1.0f, 64.0f, 2000.0f, "%.0f");
  ImGui::SliderFloat("Zoom", &c.zoom, 1.0f, 64.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
  ImGui::SliderFloat("Opacity", &c.opacity, 0.1f, 1.0f);
  ImGui::Checkbox("Rotate map with truck", &c.rotate_with_player);
  ImGui::Checkbox("Show truck arrow", &c.show_player_arrow);
  if (ImGui::Button("Save options")) save_config();
  ImGui::SameLine();
  if (ImGui::Button("Reload options")) load_config();
}

}  // namespace

void draw() {
  ImGui::SetNextWindowSize({560, 640}, ImGuiCond_FirstUseEver);
  bool open = true;
  if (ImGui::Begin("SnowMap", &open)) {
    if (ImGui::BeginTabBar("tabs")) {
      if (ImGui::BeginTabItem("Status")) {
        status_tab();
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Map")) {
        map_tab();
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Position")) {
        finder_tab();
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Options")) {
        options_tab();
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
  }
  ImGui::End();
  if (!open) overlay::set_debug_visible(false);
}

}  // namespace snowmap::debug_ui
