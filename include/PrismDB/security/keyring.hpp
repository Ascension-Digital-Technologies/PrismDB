#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace prism {
struct KeyringRuntimeStats {
  uint64_t cache_hits = 0;
  uint64_t cache_misses = 0;
  uint64_t file_loads = 0;
};

class Keyring {
public:
  explicit Keyring(std::filesystem::path root);
  bool initialized() const;
  void initialize_local_dev_key();
  std::string key_id() const;
  uint64_t key_material() const;
  std::string status() const;
  static KeyringRuntimeStats runtime_stats();
  static std::string runtime_status();
  static void invalidate_cache(const std::filesystem::path& root);

private:
  std::filesystem::path path_;
};
}
