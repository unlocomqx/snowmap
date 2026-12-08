#include "log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace snowmap::log {

static FILE* file;
static std::mutex mtx;

void init(const std::wstring& path) {
  std::lock_guard lock(mtx);
  if (!file) file = _wfopen(path.c_str(), L"w");
}

void write(const char* fmt, ...) {
  std::lock_guard lock(mtx);
  if (!file) return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  fprintf(file, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  va_list args;
  va_start(args, fmt);
  vfprintf(file, fmt, args);
  va_end(args);
  fputc('\n', file);
  fflush(file);
}

}  // namespace snowmap::log
