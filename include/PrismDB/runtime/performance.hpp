#pragma once
#include <chrono>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace prism {

struct PerfCaseResult {
  std::string name;
  uint64_t operations = 0;
  uint64_t rows = 0;
  double seconds = 0.0;
  double ops_per_second = 0.0;
  double rows_per_second = 0.0;
  std::string note;
};

class PerfTimer {
public:
  PerfTimer();
  double seconds() const;
private:
  std::chrono::steady_clock::time_point started_;
};

class PerfReport {
public:
  void add(PerfCaseResult result);
  const std::vector<PerfCaseResult>& cases() const { return cases_; }
  std::string to_text() const;
  std::string to_json() const;
private:
  std::vector<PerfCaseResult> cases_;
};

PerfCaseResult make_perf_result(std::string name, uint64_t operations, uint64_t rows, double seconds, std::string note = {});
std::string json_escape(std::string_view value);

} // namespace prism
