#pragma once
#include <string>

namespace snowmap::log {
void init(const std::wstring& path);
void write(const char* fmt, ...);
}  // namespace snowmap::log

#define LOG(...) ::snowmap::log::write(__VA_ARGS__)
