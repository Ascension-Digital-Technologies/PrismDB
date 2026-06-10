#include "core/database.hpp"
#include "query/ast.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

static double seconds_since(std::chrono::steady_clock::time_point start) {
  using namespace std::chrono;
  return duration_cast<duration<double>>(steady_clock::now() - start).count();
}

static std::vector<prism::Row> make_rows(uint64_t first, uint64_t count) {
  std::vector<prism::Row> rows;
  rows.reserve(count);
  for (uint64_t i = 0; i < count; ++i) {
    const auto id = first + i;
    prism::Row row;
    row.values = {static_cast<int64_t>(id), std::string("user") + std::to_string(id), std::string("user") + std::to_string(id) + "@example.com", static_cast<double>(id % 1000)};
    rows.push_back(std::move(row));
  }
  return rows;
}

int main(int argc, char** argv) {
  const uint64_t rows = argc > 1 ? std::stoull(argv[1]) : 10000;
  const uint64_t batch = argc > 2 ? std::stoull(argv[2]) : 1000;
  auto root = std::filesystem::temp_directory_path() / "prismdb_throughput_bench";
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

  auto start = std::chrono::steady_clock::now();
  uint64_t inserted = 0;
  while (inserted < rows) {
    const auto n = std::min<uint64_t>(batch, rows - inserted);
    db.insert_many("users", make_rows(inserted, n));
    inserted += n;
  }
  const double insert_s = seconds_since(start);

  prism::Condition lookup{"id", "==", static_cast<int64_t>(rows / 2)};
  start = std::chrono::steady_clock::now();
  auto found = db.select_index_equal("users", lookup);
  const double lookup_s = seconds_since(start);

  prism::Condition range{"id", ">=", static_cast<int64_t>(rows - (rows / 10))};
  start = std::chrono::steady_clock::now();
  auto range_rows = db.select_index_range("users", range);
  const double range_s = seconds_since(start);

  start = std::chrono::steady_clock::now();
  const auto compact_report = db.compact("users");
  const double compact_s = seconds_since(start);

  std::cout << "prismdb throughput bench\n";
  std::cout << "rows=" << rows << "\n";
  std::cout << "batch=" << batch << "\n";
  std::cout << "insert_seconds=" << insert_s << "\n";
  std::cout << "insert_rows_per_sec=" << (insert_s > 0.0 ? rows / insert_s : 0.0) << "\n";
  std::cout << "indexed_lookup_seconds=" << lookup_s << " found=" << found.size() << "\n";
  std::cout << "indexed_range_seconds=" << range_s << " found=" << range_rows.size() << "\n";
  std::cout << "compact_seconds=" << compact_s << "\n";
  std::cout << compact_report << "\n";
  std::filesystem::remove_all(root);
  return found.size() == 1 && !range_rows.empty() ? 0 : 2;
}
