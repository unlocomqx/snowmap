#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace snowmap::pois {

struct Poi {
  std::string id;
  std::string icon;
  float a = 0;
  float b = 0;
};

std::vector<Poi> parse(const uint8_t* data, size_t size);
void set(std::vector<Poi> list);
std::vector<Poi> current();

}  // namespace snowmap::pois
