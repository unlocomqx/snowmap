#include <windows.h>

static HMODULE real_dll;

static FARPROC real(const char* name) {
  if (!real_dll) {
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n == 0 || n + 14 >= MAX_PATH) return nullptr;
    lstrcatW(path, L"\\dinput8.dll");
    real_dll = LoadLibraryW(path);
  }
  return real_dll ? GetProcAddress(real_dll, name) : nullptr;
}

extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE inst, DWORD ver, REFIID riid, LPVOID* out, LPUNKNOWN outer) {
  using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
  auto fn = reinterpret_cast<Fn>(real("DirectInput8Create"));
  return fn ? fn(inst, ver, riid, out, outer) : E_FAIL;
}

STDAPI DllCanUnloadNow() {
  auto fn = reinterpret_cast<HRESULT(WINAPI*)()>(real("DllCanUnloadNow"));
  return fn ? fn() : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* out) {
  auto fn = reinterpret_cast<HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*)>(real("DllGetClassObject"));
  return fn ? fn(clsid, riid, out) : CLASS_E_CLASSNOTAVAILABLE;
}

STDAPI DllRegisterServer() {
  auto fn = reinterpret_cast<HRESULT(WINAPI*)()>(real("DllRegisterServer"));
  return fn ? fn() : E_FAIL;
}

STDAPI DllUnregisterServer() {
  auto fn = reinterpret_cast<HRESULT(WINAPI*)()>(real("DllUnregisterServer"));
  return fn ? fn() : E_FAIL;
}

static DWORD WINAPI load_mod(LPVOID self) {
  wchar_t path[MAX_PATH];
  DWORD n = GetModuleFileNameW(static_cast<HMODULE>(self), path, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return 1;
  wchar_t* slash = wcsrchr(path, L'\\');
  if (!slash || (slash - path) + 13 >= MAX_PATH) return 1;
  lstrcpyW(slash + 1, L"SnowMap.asi");
  LoadLibraryW(path);
  return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(inst);
    if (HANDLE t = CreateThread(nullptr, 0, load_mod, inst, 0, nullptr)) CloseHandle(t);
  }
  return TRUE;
}
