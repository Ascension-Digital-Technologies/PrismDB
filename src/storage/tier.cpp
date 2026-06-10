#include "storage/tier.hpp"

namespace prism {
HotCache::HotCache(size_t max_bytes) : max_bytes_(max_bytes) {}

void HotCache::put(const std::string& key, std::vector<uint8_t> value) {
  if (value.size() > max_bytes_) return;
  auto it = map_.find(key);
  if (it != map_.end()) bytes_ -= it->second.size();
  while (bytes_ + value.size() > max_bytes_ && !map_.empty()) {
    auto victim = map_.begin();
    bytes_ -= victim->second.size();
    map_.erase(victim);
  }
  bytes_ += value.size();
  map_[key] = std::move(value);
}

bool HotCache::get(const std::string& key, std::vector<uint8_t>& value) const {
  auto it = map_.find(key);
  if (it == map_.end()) return false;
  value = it->second;
  return true;
}
}
