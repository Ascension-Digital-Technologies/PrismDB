#include "runtime/benchmark_history.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace prism {
namespace {
std::string escape_csv(const std::string& in) {
  std::string out;
  out.reserve(in.size() + 8);
  out.push_back('"');
  for (char c : in) {
    if (c == '"') out += "\"\"";
    else out.push_back(c);
  }
  out.push_back('"');
  return out;
}
std::string escape_json(const std::string& in) {
  std::string out;
  out.reserve(in.size() + 8);
  for (char c : in) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out.push_back(c); break;
    }
  }
  return out;
}
}

BenchmarkHistory::BenchmarkHistory(std::filesystem::path report_dir)
  : report_dir_(std::move(report_dir)),
    csv_path_(report_dir_ / "benchmark-history.csv"),
    jsonl_path_(report_dir_ / "benchmark-history.jsonl") {}

void BenchmarkHistory::append(const std::vector<BenchmarkHistoryEntry>& entries) const {
  std::filesystem::create_directories(report_dir_);
  const bool need_header = !std::filesystem::exists(csv_path_) || std::filesystem::file_size(csv_path_) == 0;
  std::ofstream csv(csv_path_, std::ios::app);
  if (need_header) csv << "version,run_id,test,rows,batch,operations,seconds,ops_per_second,detail\n";
  std::ofstream jsonl(jsonl_path_, std::ios::app);
  for (const auto& e : entries) {
    csv << escape_csv(e.version) << ',' << escape_csv(e.run_id) << ',' << escape_csv(e.test) << ','
        << e.rows << ',' << e.batch << ',' << e.operations << ',' << std::setprecision(12) << e.seconds << ','
        << e.ops_per_second << ',' << escape_csv(e.detail) << '\n';
    jsonl << "{\"version\":\"" << escape_json(e.version) << "\",\"run_id\":\"" << escape_json(e.run_id)
          << "\",\"test\":\"" << escape_json(e.test) << "\",\"rows\":" << e.rows
          << ",\"batch\":" << e.batch << ",\"operations\":" << e.operations
          << ",\"seconds\":" << std::setprecision(12) << e.seconds
          << ",\"ops_per_second\":" << e.ops_per_second
          << ",\"detail\":\"" << escape_json(e.detail) << "\"}\n";
  }
}

std::string BenchmarkHistory::summary(std::size_t tail) const {
  std::ostringstream out;
  out << "benchmark_history=enabled\n";
  out << "csv=" << csv_path_.string() << "\n";
  out << "jsonl=" << jsonl_path_.string() << "\n";
  if (!std::filesystem::exists(csv_path_)) {
    out << "entries=0\n";
    return out.str();
  }
  std::ifstream in(csv_path_);
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(in, line)) if (!line.empty()) lines.push_back(line);
  out << "entries=" << (lines.empty() ? 0 : lines.size() - 1) << "\n";
  const std::size_t begin = lines.size() > tail ? lines.size() - tail : 0;
  for (std::size_t i = begin; i < lines.size(); ++i) out << lines[i] << "\n";
  return out.str();
}
}
