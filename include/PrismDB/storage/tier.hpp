#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism {
class HotCache {
public:
  explicit HotCache(size_t max_bytes = 64 * 1024 * 1024);
  void put(const std::string& key, std::vector<uint8_t> value);
  bool get(const std::string& key, std::vector<uint8_t>& value) const;
  size_t bytes() const { return bytes_; }

private:
  size_t max_bytes_;
  size_t bytes_ = 0;
  std::unordered_map<std::string, std::vector<uint8_t>> map_;
};
}
