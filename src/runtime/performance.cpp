#include "runtime/performance.hpp"
#include <iomanip>

namespace prism {

PerfTimer::PerfTimer() : started_(std::chrono::steady_clock::now()) {}

double PerfTimer::seconds() const {
  using namespace std::chrono;
  return duration_cast<duration<double>>(steady_clock::now() - started_).count();
}

PerfCaseResult make_perf_result(std::string name, uint64_t operations, uint64_t rows, double seconds, std::string note) {
  PerfCaseResult result;
  result.name = std::move(name);
  result.operations = operations;
  result.rows = rows;
  result.seconds = seconds;
  result.ops_per_second = seconds > 0.0 ? static_cast<double>(operations) / seconds : 0.0;
  result.rows_per_second = seconds > 0.0 ? static_cast<double>(rows) / seconds : 0.0;
  result.note = std::move(note);
  return result;
}

std::string json_escape(std::string_view value) {
  std::ostringstream out;
  for (const char c : value) {
    switch (c) {
      case '\\': out << "\\\\"; break;
      case '"': out << "\\\""; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default: out << c; break;
    }
  }
  return out.str();
}

void PerfReport::add(PerfCaseResult result) {
  cases_.push_back(std::move(result));
}

std::string PerfReport::to_text() const {
  std::ostringstream out;
  out << "perf_report=v71\n";
  out << "case_count=" << cases_.size() << "\n";
  for (const auto& c : cases_) {
    out << "case=" << c.name
        << " operations=" << c.operations
        << " rows=" << c.rows
        << " seconds=" << std::fixed << std::setprecision(6) << c.seconds
        << " ops_per_sec=" << std::fixed << std::setprecision(2) << c.ops_per_second
        << " rows_per_sec=" << std::fixed << std::setprecision(2) << c.rows_per_second;
    if (!c.note.empty()) out << " note=" << c.note;
    out << "\n";
  }
  return out.str();
}

std::string PerfReport::to_json() const {
  std::ostringstream out;
  out << "{\n  \"perf_report\": \"v63\",\n  \"cases\": [\n";
  for (std::size_t i = 0; i < cases_.size(); ++i) {
    const auto& c = cases_[i];
    out << "    {\"name\": \"" << json_escape(c.name) << "\", "
        << "\"operations\": " << c.operations << ", "
        << "\"rows\": " << c.rows << ", "
        << "\"seconds\": " << std::fixed << std::setprecision(6) << c.seconds << ", "
        << "\"ops_per_second\": " << std::fixed << std::setprecision(2) << c.ops_per_second << ", "
        << "\"rows_per_second\": " << std::fixed << std::setprecision(2) << c.rows_per_second << ", "
        << "\"note\": \"" << json_escape(c.note) << "\"}";
    if (i + 1 != cases_.size()) out << ",";
    out << "\n";
  }
  out << "  ]\n}\n";
  return out.str();
}

} // namespace prism
