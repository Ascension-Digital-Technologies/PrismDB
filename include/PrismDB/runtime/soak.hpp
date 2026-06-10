#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace prism {
struct SoakConfig {
  uint64_t iterations = 100;
  uint64_t rows_per_iteration = 16;
  std::string mode = "short";
};

struct SoakResult {
  uint64_t iterations = 0;
  uint64_t rows_written = 0;
  uint64_t selects = 0;
  uint64_t recoveries = 0;
  uint64_t protocol_checks = 0;
  uint64_t failures = 0;
  double seconds = 0.0;
  std::string report_path;
  std::string verdict = "unknown";
};

class SoakRunner {
public:
  static SoakResult run(const std::filesystem::path& root, const SoakConfig& config);
  static std::string run_text(const std::filesystem::path& root, const SoakConfig& config);
  static std::string latest_status(const std::filesystem::path& root);
};
}
