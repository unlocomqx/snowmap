#include "textures_d3d.h"

#include <windows.h>

#include <algorithm>
#include <mutex>

#include "config.h"
#include "log.h"

namespace snowmap::textures {

namespace {

struct Candidate {
  int id = 0;
  ID3D11Texture2D* tex = nullptr;
  ID3D11ShaderResourceView* srv = nullptr;
  D3D11_TEXTURE2D_DESC desc{};
  uint64_t fingerprint = 0;
  bool hashed = false;
  bool srv_failed = false;
  int hash_tries = 0;
  DWORD next_hash = 0;
};

std::mutex mtx;
std::vector<Candidate> candidates;
Candidate selected;
int next_id = 1;

bool is_bc(DXGI_FORMAT f) {
  return (f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) ||
         (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB);
}

UINT block_bytes(DXGI_FORMAT f) {
  switch (f) {
    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
      return 8;
    default:
      return 16;
  }
}

DXGI_FORMAT view_format(DXGI_FORMAT f) {
  switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
      return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
      return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
      return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
      return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_BC1_TYPELESS:
      return DXGI_FORMAT_BC1_UNORM;
    case DXGI_FORMAT_BC2_TYPELESS:
      return DXGI_FORMAT_BC2_UNORM;
    case DXGI_FORMAT_BC3_TYPELESS:
      return DXGI_FORMAT_BC3_UNORM;
    case DXGI_FORMAT_BC4_TYPELESS:
      return DXGI_FORMAT_BC4_UNORM;
    case DXGI_FORMAT_BC5_TYPELESS:
      return DXGI_FORMAT_BC5_UNORM;
    case DXGI_FORMAT_BC6H_TYPELESS:
      return DXGI_FORMAT_BC6H_UF16;
    case DXGI_FORMAT_BC7_TYPELESS:
      return DXGI_FORMAT_BC7_UNORM;
    default:
      return f;
  }
}

ImTextureID tex_id(ID3D11ShaderResourceView* srv) { return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(srv)); }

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

void release(Candidate& c) {
  if (c.srv) c.srv->Release();
  if (c.tex) c.tex->Release();
  c = {};
}

uint64_t fnv(const uint8_t* p, size_t n, uint64_t h) {
  for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

bool hash_texture(ID3D11Device* dev, ID3D11DeviceContext* ctx, Candidate& c) {
  const auto& d = c.desc;
  UINT mip = 0;
  while (mip + 1 < d.MipLevels && std::max(d.Width >> (mip + 1), d.Height >> (mip + 1)) >= 64) ++mip;
  UINT w = std::max(d.Width >> mip, 1u);
  UINT h = std::max(d.Height >> mip, 1u);
  if (w > 1024 || h > 1024) return false;

  D3D11_TEXTURE2D_DESC sd{};
  sd.Width = w;
  sd.Height = h;
  sd.MipLevels = 1;
  sd.ArraySize = 1;
  sd.Format = d.Format;
  sd.SampleDesc.Count = 1;
  sd.Usage = D3D11_USAGE_STAGING;
  sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  ID3D11Texture2D* staging = nullptr;
  if (FAILED(dev->CreateTexture2D(&sd, nullptr, &staging))) return false;

  ctx->CopySubresourceRegion(staging, 0, 0, 0, 0, c.tex, D3D11CalcSubresource(mip, 0, d.MipLevels), nullptr);
  D3D11_MAPPED_SUBRESOURCE map{};
  bool ok = false;
  if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
    UINT rows = is_bc(d.Format) ? (h + 3) / 4 : h;
    auto bytes = static_cast<const uint8_t*>(map.pData);
    size_t total = static_cast<size_t>(map.RowPitch) * rows;
    bool all_zero = std::all_of(bytes, bytes + total, [](uint8_t b) { return b == 0; });
    if (!all_zero) {
      uint64_t hv = 1469598103934665603ull;
      hv = fnv(reinterpret_cast<const uint8_t*>(&d.Width), sizeof d.Width, hv);
      hv = fnv(reinterpret_cast<const uint8_t*>(&d.Height), sizeof d.Height, hv);
      hv = fnv(reinterpret_cast<const uint8_t*>(&d.Format), sizeof d.Format, hv);
      UINT row_bytes = is_bc(d.Format) ? std::min<UINT>(map.RowPitch, ((w + 3) / 4) * block_bytes(d.Format))
                                       : std::min<UINT>(map.RowPitch, w * 4);
      for (UINT r = 0; r < rows; ++r) hv = fnv(bytes + static_cast<size_t>(r) * map.RowPitch, row_bytes, hv);
      c.fingerprint = hv;
      ok = true;
    }
    ctx->Unmap(staging, 0);
  }
  staging->Release();
  return ok;
}

}  // namespace

void on_create(const D3D11_TEXTURE2D_DESC* desc, ID3D11Texture2D* tex) {
  const auto& c = cfg();
  if (!desc || !tex) return;
  if (desc->Width != desc->Height) return;
  if (desc->Width < static_cast<UINT>(c.min_capture_size_px) || desc->Width > static_cast<UINT>(c.max_capture_size_px)) return;
  if (desc->ArraySize != 1 || desc->SampleDesc.Count != 1) return;
  if (!(desc->BindFlags & D3D11_BIND_SHADER_RESOURCE)) return;
  if (desc->BindFlags & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_UNORDERED_ACCESS)) return;
  if (desc->MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE) return;
  if (desc->Usage == D3D11_USAGE_STAGING) return;

  std::lock_guard lock(mtx);
  tex->AddRef();
  Candidate cand;
  cand.id = next_id++;
  cand.tex = tex;
  cand.desc = *desc;
  cand.next_hash = GetTickCount() + 3000;
  candidates.push_back(cand);
  while (candidates.size() > static_cast<size_t>(std::max(1, c.max_candidates))) {
    release(candidates.front());
    candidates.erase(candidates.begin());
  }
}

static void prepare(ID3D11Device* dev, ID3D11DeviceContext* ctx, Candidate& c, DWORD now) {
  if (!c.tex) return;
  if (!c.srv && !c.srv_failed) {
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = view_format(c.desc.Format);
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = static_cast<UINT>(-1);
    if (FAILED(dev->CreateShaderResourceView(c.tex, &sd, &c.srv))) {
      c.srv = nullptr;
      c.srv_failed = true;
    }
  }
  if (!c.hashed && c.hash_tries < 10 && now >= c.next_hash) {
    ++c.hash_tries;
    c.hashed = hash_texture(dev, ctx, c);
    c.next_hash = now + 5000;
  }
}

static void ensure_calibration(const Candidate& c) {
  MapCalibration cal;
  if (!c.hashed || find_calibration(c.fingerprint, cal)) return;
  set_calibration(c.fingerprint, cal);
  save_calibrations();
}

void update(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
  std::lock_guard lock(mtx);
  DWORD now = GetTickCount();
  for (auto& c : candidates) prepare(dev, ctx, c, now);
  bool was_hashed = selected.hashed;
  prepare(dev, ctx, selected, now);
  if (!was_hashed && selected.hashed) ensure_calibration(selected);

  for (auto it = candidates.begin(); it != candidates.end(); ++it) {
    MapCalibration cal;
    if (!it->hashed || !it->srv || !find_calibration(it->fingerprint, cal)) continue;
    if (selected.tex && selected.fingerprint == it->fingerprint) break;
    LOG("textures: auto-selected known map %016llx", static_cast<unsigned long long>(it->fingerprint));
    release(selected);
    selected = *it;
    candidates.erase(it);
    break;
  }
}

std::vector<Info> list() {
  std::lock_guard lock(mtx);
  std::vector<Info> out;
  MapCalibration cal;
  for (auto it = candidates.rbegin(); it != candidates.rend(); ++it)
    out.push_back({it->id, tex_id(it->srv), it->desc.Width, it->desc.Height, it->desc.MipLevels, format_name(it->desc.Format),
                   it->fingerprint, it->hashed, it->hashed && find_calibration(it->fingerprint, cal)});
  return out;
}

bool select(int id) {
  std::lock_guard lock(mtx);
  auto it = std::find_if(candidates.begin(), candidates.end(), [&](const Candidate& c) { return c.id == id; });
  if (it == candidates.end() || !it->srv) return false;
  release(selected);
  selected = *it;
  candidates.erase(it);
  ensure_calibration(selected);
  LOG("textures: selected %ux%u fp=%016llx", selected.desc.Width, selected.desc.Height,
      static_cast<unsigned long long>(selected.fingerprint));
  return true;
}

void unselect() {
  std::lock_guard lock(mtx);
  release(selected);
}

ImTextureID current(uint64_t* fingerprint) {
  std::lock_guard lock(mtx);
  if (fingerprint) *fingerprint = selected.fingerprint;
  return tex_id(selected.srv);
}

void shutdown() {
  std::lock_guard lock(mtx);
  for (auto& c : candidates) release(c);
  candidates.clear();
  release(selected);
}

}  // namespace snowmap::textures
