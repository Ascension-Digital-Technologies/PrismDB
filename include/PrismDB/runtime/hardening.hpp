#pragma once
#include <filesystem>
#include <string>

namespace prism {
struct HardeningThresholds {
  double max_lookup_seconds = 0.050;
  double max_range_seconds = 0.010;
  double min_batch_insert_ops = 1000.0;
  double min_cache_set_ops = 1000.0;
};

class HardeningPack {
public:
  static std::string status(const std::filesystem::path& root);
  static std::string soak_status(const std::filesystem::path& root);
  static std::string regression_status(const std::filesystem::path& root);
  static std::string regression_gate(const std::filesystem::path& root);
  static std::string write_marker(const std::filesystem::path& root, const std::string& name);
};
}
