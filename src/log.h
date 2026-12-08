#pragma once
#include <filesystem>

namespace snowmap::log {
void init(const std::filesystem::path& path, bool append = false);
void close();
void write(const char* fmt, ...);
}  // namespace snowmap::log

#define LOG(...) ::snowmap::log::write(__VA_ARGS__)
