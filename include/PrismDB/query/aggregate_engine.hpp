#pragma once
#include "query/ast.hpp"
#include "query/executor.hpp"
#include <cstdint>
#include <string>

namespace prism {
class Database;

struct AggregateStats {
  std::string table;
  std::string function = "none";
  std::string column;
  std::string group_by;
  uint64_t input_rows = 0;
  uint64_t groups = 0;
  uint64_t numeric_values = 0;
  uint64_t null_or_non_numeric = 0;
  uint64_t vector_batches = 0;
  uint64_t total_us = 0;
  bool grouped = false;
  bool vectorized = false;
};

class AggregateEngine {
public:
  static QueryResult execute(Database& db, const AggregateStmt& stmt);
  static QueryResult explain(Database& db, const AggregateStmt& stmt, bool analyze);
  static std::string status();
  static AggregateStats last_stats();
};
}
