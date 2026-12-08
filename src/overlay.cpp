#include "overlay.h"

#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>

#include <algorithm>
#include <atomic>

#include "MinHook.h"
#include "config.h"
#include "debug_ui.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "log.h"
#include "minimap.h"
#include "textures.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace snowmap::overlay {

namespace {

using PresentFn = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using CreateTexture2DFn = HRESULT(WINAPI*)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*,
                                           ID3D11Texture2D**);

PresentFn o_present;
ResizeBuffersFn o_resize;
CreateTexture2DFn o_create_texture;
void* present_target;
void* resize_target;
void* create_texture_target;

IDXGISwapChain* swapchain;
ID3D11Device* device;
ID3D11DeviceContext* context;
ID3D11RenderTargetView* rtv;
HWND window;
WNDPROC o_wndproc;
bool imgui_ready;
std::atomic<bool> show_debug;

struct KeyEdge {
  bool down = false;
  bool pressed(int vk) {
    bool now = vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool edge = now && !down;
    down = now;
    return edge;
  }
};
KeyEdge k_toggle, k_reload, k_debug;

bool is_mouse_msg(UINT msg) { return msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST; }

LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (imgui_ready && show_debug) {
    ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp);
    ImGuiIO& io = ImGui::GetIO();
    if ((io.WantCaptureMouse && is_mouse_msg(msg)) ||
        (io.WantCaptureKeyboard && (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR)))
      return 0;
  }
  return CallWindowProcW(o_wndproc, hwnd, msg, wp, lp);
}

DXGI_FORMAT rtv_format(DXGI_FORMAT f) {
  switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
      return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
      return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
      return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
      return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
      return f;
  }
}

void create_rtv() {
  ID3D11Texture2D* back = nullptr;
  if (FAILED(swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)))) return;
  D3D11_TEXTURE2D_DESC bd;
  back->GetDesc(&bd);
  D3D11_RENDER_TARGET_VIEW_DESC rd{};
  rd.Format = rtv_format(bd.Format);
  rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
  if (FAILED(device->CreateRenderTargetView(back, &rd, &rtv))) rtv = nullptr;
  back->Release();
}

bool init_imgui(IDXGISwapChain* sc) {
  if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&device)))) return false;
  device->GetImmediateContext(&context);
  DXGI_SWAP_CHAIN_DESC desc;
  sc->GetDesc(&desc);
  window = desc.OutputWindow;
  swapchain = sc;

  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  if (!ImGui_ImplWin32_Init(window) || !ImGui_ImplDX11_Init(device, context)) {
    LOG("overlay: ImGui backend init failed");
    return false;
  }
  o_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(wndproc)));
  LOG("overlay: ImGui ready (device=%p hwnd=%p)", static_cast<void*>(device), static_cast<void*>(window));
  return true;
}

void poll_keys() {
  if (GetForegroundWindow() != window) return;
  auto& c = cfg();
  if (k_toggle.pressed(c.toggle_key)) minimap::toggle();
  if (k_debug.pressed(c.debug_key)) show_debug = !show_debug;
  if (k_reload.pressed(c.reload_key)) {
    load_config();
    LOG("overlay: config reloaded");
  }
  if (!show_debug || !ImGui::GetIO().WantCaptureKeyboard) {
    if (c.zoom_in_key > 0 && (GetAsyncKeyState(c.zoom_in_key) & 0x8000)) c.zoom = std::min(c.zoom * 1.02f, 64.0f);
    if (c.zoom_out_key > 0 && (GetAsyncKeyState(c.zoom_out_key) & 0x8000)) c.zoom = std::max(c.zoom / 1.02f, 1.0f);
  }
}

void shutdown_imgui() {
  if (!imgui_ready) return;
  if (window && o_wndproc && IsWindow(window)) SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(o_wndproc));
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  if (rtv) rtv->Release();
  if (context) context->Release();
  if (device) device->Release();
  rtv = nullptr;
  context = nullptr;
  device = nullptr;
  swapchain = nullptr;
  window = nullptr;
  o_wndproc = nullptr;
  imgui_ready = false;
}

HRESULT WINAPI hk_present(IDXGISwapChain* sc, UINT sync, UINT flags) {
  static bool failed = false;
  if (imgui_ready && sc != swapchain && !IsWindow(window)) {
    LOG("overlay: game window gone, moving to new swapchain");
    textures::shutdown();
    shutdown_imgui();
    failed = false;
  }
  if (!imgui_ready && !failed) {
    imgui_ready = init_imgui(sc);
    failed = !imgui_ready;
  }
  if (imgui_ready && sc == swapchain) {
    if (!rtv) create_rtv();
    textures::update(device, context);
    poll_keys();

    ImGui::GetIO().MouseDrawCursor = show_debug;
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    minimap::draw();
    if (show_debug) debug_ui::draw();
    ImGui::Render();

    if (rtv) {
      ID3D11RenderTargetView* prev_rtv = nullptr;
      ID3D11DepthStencilView* prev_dsv = nullptr;
      context->OMGetRenderTargets(1, &prev_rtv, &prev_dsv);
      context->OMSetRenderTargets(1, &rtv, nullptr);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      context->OMSetRenderTargets(1, &prev_rtv, prev_dsv);
      if (prev_rtv) prev_rtv->Release();
      if (prev_dsv) prev_dsv->Release();
    }
  }
  return o_present(sc, sync, flags);
}

HRESULT WINAPI hk_resize(IDXGISwapChain* sc, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
  if (sc == swapchain && rtv) {
    rtv->Release();
    rtv = nullptr;
  }
  return o_resize(sc, count, w, h, fmt, flags);
}

HRESULT WINAPI hk_create_texture(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* desc, const D3D11_SUBRESOURCE_DATA* data,
                                 ID3D11Texture2D** out) {
  HRESULT hr = o_create_texture(dev, desc, data, out);
  if (SUCCEEDED(hr) && out && *out) textures::on_create(desc, *out);
  return hr;
}

bool vtable_targets() {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"SnowMapDummy";
  RegisterClassExW(&wc);
  HWND hwnd =
      CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
  if (!hwnd) return false;

  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 1;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hwnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

  IDXGISwapChain* sc = nullptr;
  ID3D11Device* dev = nullptr;
  ID3D11DeviceContext* ctx = nullptr;
  D3D_FEATURE_LEVEL level;
  HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd,
                                             &sc, &dev, &level, &ctx);
  if (SUCCEEDED(hr)) {
    void** sc_vt = *reinterpret_cast<void***>(sc);
    void** dev_vt = *reinterpret_cast<void***>(dev);
    present_target = sc_vt[8];
    resize_target = sc_vt[13];
    create_texture_target = dev_vt[5];
    sc->Release();
    dev->Release();
    ctx->Release();
  } else {
    LOG("overlay: dummy device failed (0x%08lX)", hr);
  }
  DestroyWindow(hwnd);
  UnregisterClassW(wc.lpszClassName, wc.hInstance);
  return SUCCEEDED(hr);
}

bool hook(void* target, void* detour, void** original, const char* name) {
  if (MH_CreateHook(target, detour, original) != MH_OK || MH_EnableHook(target) != MH_OK) {
    LOG("overlay: hook %s failed", name);
    return false;
  }
  return true;
}

}  // namespace

bool install() {
  if (MH_Initialize() != MH_OK) {
    LOG("overlay: MinHook init failed");
    return false;
  }
  if (!vtable_targets()) return false;
  bool ok = hook(create_texture_target, reinterpret_cast<void*>(hk_create_texture), reinterpret_cast<void**>(&o_create_texture),
                 "CreateTexture2D") &&
            hook(resize_target, reinterpret_cast<void*>(hk_resize), reinterpret_cast<void**>(&o_resize), "ResizeBuffers") &&
            hook(present_target, reinterpret_cast<void*>(hk_present), reinterpret_cast<void**>(&o_present), "Present");
  if (ok) LOG("overlay: hooks installed");
  return ok;
}

void uninstall() {
  MH_DisableHook(MH_ALL_HOOKS);
  if (window && o_wndproc && IsWindow(window)) SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(o_wndproc));
  MH_Uninitialize();
}

bool debug_visible() { return show_debug; }
void set_debug_visible(bool v) { show_debug = v; }

}  // namespace snowmap::overlay
