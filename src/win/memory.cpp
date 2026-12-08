#include "memory.h"

#include <windows.h>

#include <cstring>

namespace snowmap::mem {

bool plausible_pointer(uint64_t v) { return v >= 0x10000 && v < 0x00007FFFFFFF0000ull && (v & 7) == 0; }

bool read(uintptr_t addr, void* out, size_t size) {
  if (addr < 0x10000 || addr >= 0x00007FFFFFFF0000ull) return false;
  SIZE_T got = 0;
  return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), out, size, &got) && got == size;
}

bool game_module(Module& out) {
  auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
  auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;

  out = {};
  out.base = base;
  out.size = nt->OptionalHeader.SizeOfImage;
  out.timestamp = nt->FileHeader.TimeDateStamp;
  auto sec = IMAGE_FIRST_SECTION(nt);
  for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
    char name[9] = {};
    std::memcpy(name, sec->Name, 8);
    Section s{base + sec->VirtualAddress, base + sec->VirtualAddress + sec->Misc.VirtualSize};
    if (!std::strcmp(name, ".rdata"))
      out.rdata = s;
    else if (!std::strcmp(name, ".data"))
      out.data = s;
  }
  return out.rdata.valid() && out.data.valid();
}

}  // namespace snowmap::mem
