#include <windows.h>

#include <string>

#include "config.h"
#include "log.h"
#include "overlay.h"
#include "tracker.h"

namespace {

std::wstring module_dir(HMODULE mod) {
  wchar_t path[MAX_PATH];
  DWORD n = GetModuleFileNameW(mod, path, MAX_PATH);
  std::wstring s(path, n);
  size_t slash = s.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"" : s.substr(0, slash + 1);
}

DWORD WINAPI init(LPVOID mod) {
  std::filesystem::path dir = module_dir(static_cast<HMODULE>(mod)) + L"SnowMap";
  CreateDirectoryW(dir.c_str(), nullptr);
  snowmap::set_data_dir(dir);
  snowmap::log::init(dir / "snowmap.log");
  LOG("SnowMap loaded");
  snowmap::load_config();
  if (!snowmap::overlay::install()) LOG("overlay install failed; minimap disabled");
  snowmap::tracker::start();
  return 0;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(inst);
    if (HANDLE t = CreateThread(nullptr, 0, init, inst, 0, nullptr)) CloseHandle(t);
  }
  return TRUE;
}
