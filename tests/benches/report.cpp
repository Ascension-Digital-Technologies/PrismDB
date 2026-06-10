#include "core/database.hpp"
#include "query/ast.hpp"
#include "cli/shell.hpp"
#include "runtime/benchmark_history.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;

struct Measurement {
  std::string name;
  uint64_t operations = 0;
  double seconds = 0.0;
  double ops_per_second = 0.0;
  std::string detail;
};

double elapsed_seconds(Clock::time_point start) {
  using namespace std::chrono;
  return duration_cast<duration<double>>(Clock::now() - start).count();
}

std::vector<prism::Row> make_rows(uint64_t first, uint64_t count) {
  std::vector<prism::Row> rows;
  rows.reserve(count);
  for (uint64_t i = 0; i < count; ++i) {
    const auto id = first + i;
    prism::Row row;
    row.values = {
      static_cast<int64_t>(id),
      std::string("user") + std::to_string(id),
      std::string("user") + std::to_string(id) + "@example.com",
      static_cast<double>(id % 1000)
    };
    rows.push_back(std::move(row));
  }
  return rows;
}

std::string json_escape(const std::string& in) {
  std::string out;
  out.reserve(in.size() + 8);
  for (char c : in) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out += c; break;
    }
  }
  return out;
}

void write_reports(const std::filesystem::path& dir, const std::vector<Measurement>& measurements, uint64_t rows, uint64_t batch) {
  std::filesystem::create_directories(dir);
  {
    std::ofstream csv(dir / "benchmark.csv");
    csv << "name,operations,seconds,ops_per_second,detail\n";
    for (const auto& m : measurements) {
      csv << m.name << ',' << m.operations << ',' << std::setprecision(10) << m.seconds << ',' << m.ops_per_second << ",\"" << m.detail << "\"\n";
    }
  }
  {
    std::ofstream json(dir / "benchmark.json");
    json << "{\n  \"version\": \"0.55.0\",\n  \"rows\": " << rows << ",\n  \"batch\": " << batch << ",\n  \"measurements\": [\n";
    for (std::size_t i = 0; i < measurements.size(); ++i) {
      const auto& m = measurements[i];
      json << "    {\"name\": \"" << json_escape(m.name) << "\", \"operations\": " << m.operations
           << ", \"seconds\": " << std::setprecision(10) << m.seconds
           << ", \"ops_per_second\": " << m.ops_per_second
           << ", \"detail\": \"" << json_escape(m.detail) << "\"}" << (i + 1 == measurements.size() ? "" : ",") << "\n";
    }
    json << "  ]\n}\n";
  }
  {
    std::ofstream md(dir / "benchmark.md");
    md << "# PrismDB v0.83 Benchmark Report\n\n";
    md << "Rows: " << rows << "  \nBatch: " << batch << "\n\n";
    md << "| Test | Operations | Seconds | Ops/sec | Detail |\n";
    md << "|---|---:|---:|---:|---|\n";
    for (const auto& m : measurements) {
      md << "| " << m.name << " | " << m.operations << " | " << std::fixed << std::setprecision(6) << m.seconds
         << " | " << std::setprecision(2) << m.ops_per_second << " | " << m.detail << " |\n";
    }
  }
}
}

int main(int argc, char** argv) {
  const uint64_t rows = argc > 1 ? std::stoull(argv[1]) : 5000;
  const uint64_t batch = argc > 2 ? std::stoull(argv[2]) : 1000;
  const std::filesystem::path report_dir = argc > 3 ? std::filesystem::path(argv[3]) : std::filesystem::path("reports");
  auto root = std::filesystem::temp_directory_path() / "prismdb_benchmark_report";
  std::filesystem::remove_all(root);

  prism::Database db(root);
  db.open();
  prism::TableSchema users;
  users.name = "users";
  users.columns = {
    {"id", prism::ValueType::Int, true, true, true, false},
    {"name", prism::ValueType::String, false, false, true, false},
    {"email", prism::ValueType::String, false, true, false, false},
    {"balance", prism::ValueType::Decimal, false, false, false, false},
  };
  db.create_table(users);

  std::vector<Measurement> measurements;
  uint64_t inserted = 0;
  auto start = Clock::now();
  while (inserted < rows) {
    const auto n = std::min<uint64_t>(batch, rows - inserted);
    db.insert_many("users", make_rows(inserted, n));
    inserted += n;
  }
  double seconds = elapsed_seconds(start);
  measurements.push_back({"batch_insert", rows, seconds, seconds > 0.0 ? rows / seconds : 0.0, "insert_many batched write path"});

  prism::Condition lookup{"id", "==", static_cast<int64_t>(rows / 2)};
  start = Clock::now();
  auto found = db.select_index_equal("users", lookup);
  seconds = elapsed_seconds(start);
  measurements.push_back({"indexed_lookup", 1, seconds, seconds > 0.0 ? 1.0 / seconds : 0.0, "found=" + std::to_string(found.size())});

  prism::Condition range{"id", ">=", static_cast<int64_t>(rows - (rows / 10))};
  start = Clock::now();
  auto range_rows = db.select_index_range("users", range);
  seconds = elapsed_seconds(start);
  measurements.push_back({"indexed_range", static_cast<uint64_t>(range_rows.size()), seconds, seconds > 0.0 ? range_rows.size() / seconds : 0.0, "last 10 percent range scan"});

  prism::Condition scan{"balance", ">", static_cast<double>(900)};
  start = Clock::now();
  auto scan_rows = db.select_scan_where("users", scan);
  seconds = elapsed_seconds(start);
  measurements.push_back({"vectorized_scan", static_cast<uint64_t>(scan_rows.size()), seconds, seconds > 0.0 ? scan_rows.size() / seconds : 0.0, db.vector_status()});

  prism::Shell shell(db);
  start = Clock::now();
  for (uint64_t i = 0; i < rows / 10; ++i) {
    shell.eval("cache set \"bench:" + std::to_string(i) + "\" \"value\" ttl 60;");
  }
  seconds = elapsed_seconds(start);
  measurements.push_back({"cache_set", rows / 10, seconds, seconds > 0.0 ? (rows / 10) / seconds : 0.0, "ttl string writes"});

  start = Clock::now();
  const auto compact_report = db.compact("users");
  seconds = elapsed_seconds(start);
  measurements.push_back({"compact", rows, seconds, seconds > 0.0 ? rows / seconds : 0.0, compact_report});

  write_reports(report_dir, measurements, rows, batch);
  const auto run_id = std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
  std::vector<prism::BenchmarkHistoryEntry> history;
  history.reserve(measurements.size());
  for (const auto& m : measurements) {
    history.push_back({"0.83.0", run_id, m.name, rows, batch, m.operations, m.seconds, m.ops_per_second, m.detail});
  }
  prism::BenchmarkHistory(report_dir).append(history);
  for (const auto& m : measurements) {
    std::cout << m.name << " seconds=" << m.seconds << " ops_per_sec=" << m.ops_per_second << " detail=" << m.detail << '\n';
  }
  std::cout << "reports=" << report_dir.string() << '\n';
  std::cout << "history_csv=" << (report_dir / "benchmark-history.csv").string() << '\n';
  std::filesystem::remove_all(root);
  return found.size() == 1 && !range_rows.empty() ? 0 : 2;
}
