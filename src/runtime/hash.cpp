#include "runtime/hash.hpp"
#include <iomanip>
#include <sstream>

namespace prism {
uint64_t fnv1a64(std::span<const uint8_t> data) {
  uint64_t h = 1469598103934665603ull;
  for (auto b : data) {
    h ^= b;
    h *= 1099511628211ull;
  }
  return h;
}

uint64_t fnv1a64(const std::string& text) {
  return fnv1a64(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

std::string hex64(uint64_t value) {
  std::ostringstream out;
  out << std::hex << std::setw(16) << std::setfill('0') << value;
  return out.str();
}

std::vector<uint8_t> bytes_of(const std::string& text) {
  return {text.begin(), text.end()};
}
}
