#pragma once
#include "query/ast.hpp"
#include "schema/schema.hpp"
#include "schema/ids.hpp"
#include <string>
#include <vector>

namespace prism {
struct Plan {
  std::string kind;
  std::string detail;
  std::string access_path;
  bool uses_index = false;
  bool range_scan = false;
  bool ordered = false;
  bool parallel_candidate = false;
  bool simd_candidate = false;
  bool simd_used = false;
  uint64_t estimated_rows = 0;
  double estimated_cost = 0.0;
  std::string reason;
  double selectivity = 1.0;
  uint64_t estimated_output_rows = 0;
  bool stats_available = false;
  bool histogram_candidate = false;
  std::vector<std::string> alternatives;
  double full_scan_cost = 0.0;
  double index_cost = 0.0;
  double sort_cost = 0.0;
  std::string plan_confidence = "medium";
  std::string index_advice = "none";
  std::string stability_key;
  bool limit_applied = false;
  bool covering_index = false;
  bool predicate_pushdown = false;
  std::string covering_reason = "none";
  std::string pushdown_reason = "none";
  uint64_t limit_rows = 0;
  bool topn_sort = false;
  bool stats_aware = false;
  std::string execution_hint = "standard";
  TableId table_id = InvalidTableId;
  SchemaVersion schema_version = 0;
  ColumnId predicate_column_id = InvalidColumnId;
  ColumnId order_column_id = InvalidColumnId;
};

class Planner {
public:
  static Plan plan_select(const TableSchema& schema, const SelectStmt& stmt, size_t estimated_rows);
};
}
