#include "query/planner.hpp"
#include "runtime/tile.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace prism {
namespace {
bool is_indexed(const TableSchema& schema, const std::string& column_name) {
  auto idx = schema.column_index(column_name);
  if (!idx) return false;
  const auto& column = schema.columns[*idx];
  return column.primary || column.unique || column.indexed;
}

bool simple_column_projection(const TableSchema& schema, const SelectStmt& stmt) {
  if (stmt.projection.empty()) return false;
  for (const auto& projected : stmt.projection) {
    if (!schema.column_index(projected)) return false;
  }
  return true;
}

bool projection_covered_by_access_column(const TableSchema& schema, const SelectStmt& stmt, const std::string& access_column) {
  if (!simple_column_projection(schema, stmt)) return false;
  for (const auto& projected : stmt.projection) {
    if (projected != access_column) return false;
  }
  return true;
}
}

Plan Planner::plan_select(const TableSchema& schema, const SelectStmt& stmt, size_t estimated_rows) {
  Plan plan;
  plan.kind = "table_scan";
  plan.detail = "sequential row scan";
  plan.access_path = "table";
  plan.estimated_rows = static_cast<uint64_t>(estimated_rows);
  plan.estimated_cost = static_cast<double>(estimated_rows);
  plan.reason = "default full table scan";
  plan.selectivity = 1.0;
  plan.estimated_output_rows = static_cast<uint64_t>(estimated_rows);
  plan.alternatives = {"table_scan"};
  plan.full_scan_cost = std::max(1.0, static_cast<double>(estimated_rows));
  plan.index_cost = 0.0;
  plan.sort_cost = stmt.order_by ? std::max(1.0, static_cast<double>(estimated_rows) * std::log2(static_cast<double>(estimated_rows + 1))) : 0.0;
  plan.plan_confidence = estimated_rows > 0 ? "medium" : "low";
  plan.table_id = schema.id;
  plan.schema_version = schema.version;

  if (stmt.where) {
    plan.predicate_pushdown = true;
    plan.pushdown_reason = "where predicate is evaluated before projection and sort";
  }

  if (stmt.where) {
    auto idx = schema.column_index(stmt.where->column);
    if (idx) {
      const auto& column = schema.columns[*idx];
      plan.predicate_column_id = column.id;
      const bool indexed = column.primary || column.unique || column.indexed;
      if (indexed && stmt.where->op == "==") {
        plan.kind = column.primary ? "primary_index_lookup" : "secondary_index_lookup";
        plan.detail = "persistent equality index lookup on " + schema.name + "." + column.name;
        plan.access_path = column.primary ? "primary_index" : "secondary_index";
        plan.uses_index = true;
        plan.index_cost = std::max(1.0, std::log2(static_cast<double>(estimated_rows + 1)) + 1.0);
        plan.estimated_cost = plan.index_cost;
        plan.reason = "equality predicate can use persistent index";
        plan.selectivity = column.primary || column.unique ? (estimated_rows ? 1.0 / static_cast<double>(estimated_rows) : 1.0) : 0.10;
        plan.estimated_output_rows = std::max<uint64_t>(1, static_cast<uint64_t>(std::ceil(static_cast<double>(estimated_rows) * plan.selectivity)));
        plan.alternatives = {"primary_index_lookup", "secondary_index_lookup", "table_scan"};
        plan.plan_confidence = column.primary || column.unique ? "high" : "medium";
      } else if (indexed && (stmt.where->op == ">" || stmt.where->op == "<" || stmt.where->op == ">=" || stmt.where->op == "<=")) {
        plan.kind = "index_range_scan";
        plan.detail = "persistent range index scan on " + schema.name + "." + column.name;
        plan.access_path = "range_index";
        plan.uses_index = true;
        plan.range_scan = true;
        plan.index_cost = std::max(4.0, static_cast<double>(estimated_rows) * 0.25);
        plan.estimated_cost = plan.index_cost;
        plan.reason = "range predicate can use ordered index scan";
        plan.selectivity = 0.25;
        plan.estimated_output_rows = std::max<uint64_t>(1, static_cast<uint64_t>(std::ceil(static_cast<double>(estimated_rows) * plan.selectivity)));
        plan.alternatives = {"index_range_scan", "vectorized_table_scan", "table_scan"};
        plan.plan_confidence = "medium";
      }
    }
  }

  if (stmt.order_by && is_indexed(schema, stmt.order_by->column)) {
    if(auto oid = schema.column_id(stmt.order_by->column)) plan.order_column_id = *oid;
    plan.ordered = true;
    if (!plan.uses_index && !stmt.where) {
      plan.kind = "ordered_index_scan";
      plan.detail = "ordered scan through persistent index on " + schema.name + "." + stmt.order_by->column;
      plan.access_path = "ordered_index";
      plan.uses_index = true;
      plan.index_cost = std::max(4.0, static_cast<double>(estimated_rows) * 0.35);
      plan.estimated_cost = plan.index_cost;
      plan.reason = "order by can use ordered index traversal";
      plan.selectivity = 1.0;
      plan.estimated_output_rows = static_cast<uint64_t>(estimated_rows);
      plan.alternatives = {"ordered_index_scan", "table_scan_sort"};
      plan.plan_confidence = "medium";
    }
  }

  if(stmt.where && !plan.uses_index) {
    auto idx = schema.column_index(stmt.where->column);
    if(idx) {
      const auto& column = schema.columns[*idx];
      if(!column.encrypted && estimated_rows >= 16) {
        plan.index_advice = "consider index on " + schema.name + "." + column.name;
      }
    }
  }
  if(!stmt.where && stmt.order_by && !plan.uses_index) {
    plan.index_advice = "consider ordered index on " + schema.name + "." + stmt.order_by->column;
  }

  plan.parallel_candidate = !plan.uses_index && estimated_rows >= TileRuntime::scan_threshold();
  if (stmt.where) {
    auto idx = schema.column_index(stmt.where->column);
    if (idx) {
      auto type = schema.columns[*idx].type;
      plan.simd_candidate = (type == ValueType::Int || type == ValueType::Decimal);
      plan.histogram_candidate = plan.simd_candidate;
      plan.simd_used = plan.simd_candidate && !plan.uses_index && estimated_rows >= TileRuntime::scan_threshold();
      if(plan.simd_used) { plan.reason = "numeric predicate uses vectorized scan path"; plan.selectivity = 0.33; plan.estimated_output_rows = std::max<uint64_t>(1, static_cast<uint64_t>(std::ceil(static_cast<double>(estimated_rows) * plan.selectivity))); plan.estimated_cost = std::max(1.0, static_cast<double>(estimated_rows) * 0.55); plan.alternatives = {"vectorized_table_scan", "table_scan"}; plan.plan_confidence = "medium"; }
    }
  }
  if (stmt.limit) {
    plan.limit_applied = true;
    plan.limit_rows = *stmt.limit;
    if (plan.estimated_output_rows > *stmt.limit) plan.estimated_output_rows = *stmt.limit;
    if (plan.estimated_cost > static_cast<double>(*stmt.limit) && (plan.uses_index || plan.simd_used)) {
      plan.estimated_cost = std::max(1.0, static_cast<double>(*stmt.limit));
    }
    if (stmt.order_by && !plan.ordered) {
      plan.topn_sort = true;
      const double n = std::max(1.0, static_cast<double>(estimated_rows));
      const double k = std::max(1.0, static_cast<double>(*stmt.limit + 1));
      plan.sort_cost = std::max(1.0, n * std::log2(k));
      plan.reason += "; limit enables bounded top-n sort accounting";
    } else {
      plan.reason += "; limit applied at executor boundary";
    }
  }
  plan.stats_aware = estimated_rows > 0;
  if(plan.uses_index && stmt.limit && *stmt.limit <= 8) plan.execution_hint = "bounded-index-read";
  else if(plan.topn_sort) plan.execution_hint = "bounded-topn-sort";
  else if(plan.simd_used) plan.execution_hint = "vectorized-filter";
  else if(plan.uses_index) plan.execution_hint = "indexed-read";
  else plan.execution_hint = "scan";
  if (plan.uses_index && stmt.where && projection_covered_by_access_column(schema, stmt, stmt.where->column)) {
    plan.covering_index = true;
    plan.covering_reason = "projection only references the indexed predicate column";
    plan.estimated_cost = std::max(1.0, plan.estimated_cost * 0.75);
    plan.alternatives.push_back("covering_index_scan");
  } else if (plan.uses_index && stmt.order_by && projection_covered_by_access_column(schema, stmt, stmt.order_by->column)) {
    plan.covering_index = true;
    plan.covering_reason = "projection only references the ordered indexed column";
    plan.estimated_cost = std::max(1.0, plan.estimated_cost * 0.80);
    plan.alternatives.push_back("covering_ordered_index_scan");
  }
  if(plan.index_advice == "none" && plan.uses_index) plan.index_advice = plan.covering_index ? "covered by " + plan.access_path : "uses " + plan.access_path;
  std::ostringstream key;
  key << "t" << plan.table_id << "v" << plan.schema_version << ":" << plan.kind;
  if(plan.predicate_column_id != InvalidColumnId) key << ":p" << plan.predicate_column_id;
  if(plan.order_column_id != InvalidColumnId) key << ":o" << plan.order_column_id;
  if(plan.limit_applied) key << ":l" << plan.limit_rows;
  plan.stability_key = key.str();
  return plan;
}
}
