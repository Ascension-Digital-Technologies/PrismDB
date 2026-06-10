#pragma once
#include <filesystem>
#include <cstddef>
#include <string>

namespace prism {
struct TunerConfig {
  bool enabled = false;
  std::string profile = "balanced";
  unsigned workers = 0;
  std::size_t scan_threshold = 4096;
  std::size_t emit_threshold = 4096;
  std::size_t min_rows_per_tile = 1024;
  std::size_t write_batch_size = 1000;
  std::size_t compaction_threshold_rows = 10000;
  std::size_t wal_group_interval_ms = 2;
};

class RuntimeTuner {
public:
  static void load(const std::filesystem::path& root);
  static void save(const std::filesystem::path& root);
  static std::string status(const std::filesystem::path& root);
  static std::string enable(const std::filesystem::path& root, bool value);
  static std::string set_profile(const std::filesystem::path& root, const std::string& profile);
  static unsigned workers(unsigned fallback);
  static std::size_t scan_threshold(std::size_t fallback);
  static std::size_t emit_threshold(std::size_t fallback);
  static std::size_t min_rows_per_tile(std::size_t fallback);
  static std::size_t write_batch_size(std::size_t fallback);
  static std::size_t compaction_threshold_rows(std::size_t fallback);
  static std::size_t wal_group_interval_ms(std::size_t fallback);
  static TunerConfig config();
};
}
