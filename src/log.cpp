#include "log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>

namespace snowmap::log {

static FILE* file;
static std::mutex mtx;

void init(const std::filesystem::path& path, bool append) {
  std::lock_guard lock(mtx);
#ifdef _WIN32
  if (!file) file = _wfopen(path.c_str(), append ? L"a" : L"w");
#else
  if (!file) file = fopen(path.c_str(), append ? "a" : "w");
#endif
}

void close() {
  std::lock_guard lock(mtx);
  if (file) fclose(file);
  file = nullptr;
}

void write(const char* fmt, ...) {
  std::lock_guard lock(mtx);
  if (!file) return;
  auto now = std::chrono::system_clock::now();
  std::time_t t = std::chrono::system_clock::to_time_t(now);
  int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  fprintf(file, "[%02d:%02d:%02d.%03d] ", tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
  va_list args;
  va_start(args, fmt);
  vfprintf(file, fmt, args);
  va_end(args);
  fputc('\n', file);
  fflush(file);
}

}  // namespace snowmap::log
