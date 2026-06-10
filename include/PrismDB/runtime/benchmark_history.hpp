#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace prism {
struct BenchmarkHistoryEntry {
  std::string version;
  std::string run_id;
  std::string test;
  uint64_t rows = 0;
  uint64_t batch = 0;
  uint64_t operations = 0;
  double seconds = 0.0;
  double ops_per_second = 0.0;
  std::string detail;
};

class BenchmarkHistory {
public:
  explicit BenchmarkHistory(std::filesystem::path report_dir);
  void append(const std::vector<BenchmarkHistoryEntry>& entries) const;
  std::string summary(std::size_t tail = 20) const;
  const std::filesystem::path& csv_path() const { return csv_path_; }
  const std::filesystem::path& jsonl_path() const { return jsonl_path_; }
private:
  std::filesystem::path report_dir_;
  std::filesystem::path csv_path_;
  std::filesystem::path jsonl_path_;
};
}
