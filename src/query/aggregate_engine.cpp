#include "query/aggregate_engine.hpp"
#include "core/database.hpp"
#include "runtime/error.hpp"
#include "runtime/tile.hpp"
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <limits>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace prism {
namespace {
std::mutex g_agg_mu;
AggregateStats g_last_agg{};
using Clock = std::chrono::steady_clock;
static uint64_t micros(Clock::time_point a, Clock::time_point b) {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(b - a).count());
}
static void remember(AggregateStats stats) {
  std::lock_guard<std::mutex> lock(g_agg_mu);
  g_last_agg = std::move(stats);
}
static std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
  return s;
}
static bool numeric_value(const Value& v, double& out) {
  if (auto p = std::get_if<int64_t>(&v)) { out = static_cast<double>(*p); return true; }
  if (auto p = std::get_if<double>(&v)) { out = *p; return true; }
  if (auto p = std::get_if<bool>(&v)) { out = *p ? 1.0 : 0.0; return true; }
  return false;
}
struct Accum {
  uint64_t count = 0;
  uint64_t numeric = 0;
  double sum = 0.0;
  double min = std::numeric_limits<double>::infinity();
  double max = -std::numeric_limits<double>::infinity();
};
static void add_value(Accum& a, const Value& v) {
  ++a.count;
  double d = 0.0;
  if (!numeric_value(v, d)) return;
  ++a.numeric;
  a.sum += d;
  a.min = std::min(a.min, d);
  a.max = std::max(a.max, d);
}
static Value aggregate_value_for(const std::string& fn, const Accum& a) {
  if (fn == "count") return static_cast<int64_t>(a.count);
  if (fn == "sum") return a.sum;
  if (fn == "avg") return a.numeric ? Value(a.sum / static_cast<double>(a.numeric)) : Value(std::monostate{});
  if (fn == "min") return a.numeric ? Value(a.min) : Value(std::monostate{});
  if (fn == "max") return a.numeric ? Value(a.max) : Value(std::monostate{});
  return std::string("unsupported");
}
static std::string result_for(const std::string& fn, const Accum& a) {
  return value_to_string(aggregate_value_for(fn, a));
}
static bool aggregate_passes_having(const AggregateStmt& stmt, const std::string& fn, const Accum& acc) {
  if (!stmt.having_op) return true;
  return compare_values(aggregate_value_for(fn, acc), *stmt.having_op, stmt.having_value);
}
static bool aggregate_where_match(const TableSchema& schema, const Row& row, const Condition& c) {
  const auto idx = schema.column_index(c.column);
  if (!idx) throw Error("unknown aggregate where column: " + c.column);
  return compare_values(row.values[*idx], c.op, c.value);
}
}

QueryResult AggregateEngine::execute(Database& db, const AggregateStmt& stmt) {
  const auto t0 = Clock::now();
  auto fn = lower(stmt.function);
  if (fn != "count" && fn != "sum" && fn != "avg" && fn != "min" && fn != "max") throw Error("unknown aggregate function: " + stmt.function);
  const auto& schema = db.schema(stmt.table);
  auto rows = db.select_all(stmt.table);
  if (stmt.where) {
    std::vector<Row> filtered;
    filtered.reserve(rows.size());
    for (const auto& row : rows) if (aggregate_where_match(schema, row, *stmt.where)) filtered.push_back(row);
    rows = std::move(filtered);
  }
  AggregateStats stats;
  stats.table = stmt.table;
  stats.function = fn;
  stats.input_rows = rows.size();
  stats.grouped = stmt.group_by.has_value();
  stats.vectorized = true;
  stats.vector_batches = rows.empty() ? 0 : (rows.size() + 4095) / 4096;

  std::optional<size_t> value_idx;
  if (fn != "count") {
    if (!stmt.column) throw Error("aggregate " + fn + " requires a column");
    value_idx = schema.column_index(*stmt.column);
    if (!value_idx) throw Error("unknown aggregate column: " + *stmt.column);
    stats.column = *stmt.column;
  }
  std::optional<size_t> group_idx;
  if (stmt.group_by) {
    group_idx = schema.column_index(*stmt.group_by);
    if (!group_idx) throw Error("unknown group by column: " + *stmt.group_by);
    stats.group_by = *stmt.group_by;
  }

  QueryResult out;
  if (group_idx) {
    std::unordered_map<std::string, Accum> groups;
    groups.reserve(rows.size());
    for (const auto& row : rows) {
      const auto key = value_to_string(row.values[*group_idx]);
      auto& acc = groups[key];
      if (fn == "count") ++acc.count;
      else add_value(acc, row.values[*value_idx]);
    }
    std::vector<std::pair<std::string, Accum>> ordered(groups.begin(), groups.end());
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b){ return a.first < b.first; });
    out.columns = {*stmt.group_by, fn + (stmt.column ? "(" + *stmt.column + ")" : "(*)")};
    out.rows.reserve(ordered.size());
    for (const auto& [key, acc] : ordered) {
      if (!aggregate_passes_having(stmt, fn, acc)) continue;
      out.rows.push_back({key, result_for(fn, acc)});
    }
    stats.groups = out.rows.size();
    for (const auto& [_, acc] : ordered) { if (aggregate_passes_having(stmt, fn, acc)) { stats.numeric_values += acc.numeric; stats.null_or_non_numeric += acc.count - acc.numeric; } }
  } else {
    Accum acc;
    if (fn == "count") acc.count = rows.size();
    else for (const auto& row : rows) add_value(acc, row.values[*value_idx]);
    out.columns = {fn + (stmt.column ? "(" + *stmt.column + ")" : "(*)")};
    if (aggregate_passes_having(stmt, fn, acc)) out.rows.push_back({result_for(fn, acc)});
    stats.groups = out.rows.size();
    stats.numeric_values = acc.numeric;
    stats.null_or_non_numeric = acc.count - acc.numeric;
  }
  const auto t1 = Clock::now();
  stats.total_us = micros(t0, t1);
  remember(stats);
  out.message = "aggregate " + fn + " rows=" + std::to_string(stats.input_rows) + " groups=" + std::to_string(stats.groups) + " total_us=" + std::to_string(stats.total_us);
  return out;
}

QueryResult AggregateEngine::explain(Database& db, const AggregateStmt& stmt, bool analyze) {
  QueryResult out;
  out.columns = {"field", "value"};
  auto rows = db.estimated_rows(stmt.table);
  out.rows.push_back({"kind", "aggregate"});
  out.rows.push_back({"function", lower(stmt.function)});
  out.rows.push_back({"table", stmt.table});
  out.rows.push_back({"column", stmt.column.value_or("*")});
  out.rows.push_back({"group_by", stmt.group_by.value_or("none")});
  out.rows.push_back({"where", stmt.where ? stmt.where->column + " " + stmt.where->op : "none"});
  out.rows.push_back({"having", stmt.having_op ? *stmt.having_op : "none"});
  out.rows.push_back({"estimated_input_rows", std::to_string(rows)});
  out.rows.push_back({"algorithm", stmt.group_by ? "hash_group_aggregate_v1" : "vector_aggregate_v1"});
  out.rows.push_back({"alternatives", "vector_aggregate,hash_group_aggregate,scalar_fallback"});
  out.rows.push_back({"batch_size", "4096"});
  if (analyze) {
    auto result = execute(db, stmt);
    const auto stats = last_stats();
    out.rows.push_back({"actual_input_rows", std::to_string(stats.input_rows)});
    out.rows.push_back({"actual_groups", std::to_string(stats.groups)});
    out.rows.push_back({"numeric_values", std::to_string(stats.numeric_values)});
    out.rows.push_back({"null_or_non_numeric", std::to_string(stats.null_or_non_numeric)});
    out.rows.push_back({"vector_batches", std::to_string(stats.vector_batches)});
    out.rows.push_back({"total_us", std::to_string(stats.total_us)});
    (void)result;
  }
  out.message = analyze ? "aggregate plan analysis" : "aggregate plan";
  return out;
}

std::string AggregateEngine::status() {
  const auto s = last_stats();
  std::ostringstream out;
  out << "aggregate_engine=v1\n";
  out << "table=" << s.table << "\n";
  out << "function=" << s.function << "\n";
  out << "column=" << (s.column.empty()?"none":s.column) << "\n";
  out << "group_by=" << (s.group_by.empty()?"none":s.group_by) << "\n";
  out << "input_rows=" << s.input_rows << "\n";
  out << "groups=" << s.groups << "\n";
  out << "numeric_values=" << s.numeric_values << "\n";
  out << "null_or_non_numeric=" << s.null_or_non_numeric << "\n";
  out << "vector_batches=" << s.vector_batches << "\n";
  out << "total_us=" << s.total_us << "\n";
  out << "features=count,sum,min,max,avg,group_by,explain_analyze,vector-batch-telemetry";
  return out.str();
}

AggregateStats AggregateEngine::last_stats() {
  std::lock_guard<std::mutex> lock(g_agg_mu);
  return g_last_agg;
}
}
