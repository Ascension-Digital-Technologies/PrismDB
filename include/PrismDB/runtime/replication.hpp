#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace prism {
struct ReplicationConfig {
  std::string role = "primary";
  std::string follow_target;
  bool read_only = false;
  uint64_t applied_lsn = 0;
  uint64_t source_lsn = 0;
};

class ReplicationManager {
public:
  static void load(const std::filesystem::path& root);
  static void save(const std::filesystem::path& root);
  static std::string status(const std::filesystem::path& root);
  static std::string follow(const std::filesystem::path& root, const std::string& target);
  static std::string promote(const std::filesystem::path& root);
  static std::string mark_wal_stream(const std::filesystem::path& root, uint64_t last_lsn, uint64_t records, uint64_t bytes);
  static bool read_only_replica();
  static ReplicationConfig config();
};
}
