#pragma once
#include "query/ast.hpp"
#include "query/executor.hpp"
#include <cstdint>
#include <string>

namespace prism {
class Database;

struct JoinStats {
  std::string algorithm = "none";
  std::string left_table;
  std::string right_table;
  std::string left_column;
  std::string right_column;
  uint64_t left_rows = 0;
  uint64_t right_rows = 0;
  uint64_t build_rows = 0;
  uint64_t probe_rows = 0;
  uint64_t output_rows = 0;
  uint64_t hash_buckets = 0;
  uint64_t comparisons = 0;
  uint64_t planning_us = 0;
  uint64_t build_us = 0;
  uint64_t probe_us = 0;
  uint64_t total_us = 0;
  bool indexed_candidate = false;
  bool hash_join = false;
  bool reordered = false;
  std::string build_side = "none";
  std::string probe_side = "none";
  std::string chosen_reason = "not planned";
  double estimated_cost = 0.0;
};

class JoinEngine {
public:
  static QueryResult execute(Database& db, const JoinStmt& stmt);
  static QueryResult explain(Database& db, const JoinStmt& stmt, bool analyze);
  static std::string status();
  static JoinStats last_stats();
};
}
