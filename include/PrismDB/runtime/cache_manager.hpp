#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace prism {
struct CacheManagerConfig {
  std::string profile = "balanced";
  std::uint64_t memory_budget_mb = 256;
  std::uint64_t index_payload_blocks = 256;
  std::uint64_t table_metadata_entries = 100000;
  std::uint64_t cache_store_entries = 100000;
};

class CacheManager {
public:
  static void load(const std::filesystem::path& root);
  static void save(const std::filesystem::path& root);
  static std::string set_profile(const std::filesystem::path& root, const std::string& profile);
  static std::string clear(const std::filesystem::path& root);
  static std::string status(const std::filesystem::path& root,
                            const std::string& cache_store_status,
                            const std::string& table_cache_status,
                            const std::string& index_cache_status,
                            const std::string& key_cache_status,
                            const std::string& tuner_status);
  static CacheManagerConfig config();
};
}
