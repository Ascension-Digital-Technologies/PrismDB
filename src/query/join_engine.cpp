#include "query/join_engine.hpp"
#include "core/database.hpp"
#include "runtime/error.hpp"
#include "runtime/tile.hpp"
#include "runtime/error.hpp"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <cmath>
#include <sstream>
#include <unordered_map>

namespace prism {
namespace {
std::mutex g_join_mu;
JoinStats g_last_join{};

using Clock = std::chrono::steady_clock;
static uint64_t micros(Clock::time_point a, Clock::time_point b) {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(b - a).count());
}

static std::string key_of(const Value& value) { return value_to_string(value); }

static void remember(JoinStats stats) {
  std::lock_guard<std::mutex> lock(g_join_mu);
  g_last_join = std::move(stats);
}

static JoinStats base_stats(Database& db, const JoinStmt& stmt) {
  JoinStats stats;
  stats.left_table = stmt.left_table;
  stats.right_table = stmt.right_table;
  stats.left_column = stmt.left_column;
  stats.right_column = stmt.right_column;
  stats.left_rows = db.estimated_rows(stmt.left_table);
  stats.right_rows = db.estimated_rows(stmt.right_table);
  const bool right_index = db.has_index(stmt.right_table, stmt.right_column);
  const bool left_index = db.has_index(stmt.left_table, stmt.left_column);
  stats.indexed_candidate = right_index || left_index;
  const double left = std::max<double>(1.0, static_cast<double>(stats.left_rows));
  const double right = std::max<double>(1.0, static_cast<double>(stats.right_rows));
  const double hash_cost = left + right;
  const double right_probe_cost = left * std::log2(right + 1.0);
  const double left_probe_cost = right * std::log2(left + 1.0);
  if (right_index && (!left_index || right_probe_cost <= left_probe_cost)) {
    stats.algorithm = "indexed-nested-loop-candidate";
    stats.probe_side = stmt.left_table;
    stats.build_side = stmt.right_table + "." + stmt.right_column + " index";
    stats.estimated_cost = right_probe_cost;
    stats.chosen_reason = "probe left rows against right table index";
  } else if (left_index) {
    stats.algorithm = "reordered-indexed-nested-loop-candidate";
    stats.probe_side = stmt.right_table;
    stats.build_side = stmt.left_table + "." + stmt.left_column + " index";
    stats.reordered = true;
    stats.estimated_cost = left_probe_cost;
    stats.chosen_reason = "reorder inner join to probe right rows against left table index";
  } else {
    stats.algorithm = "hash-join";
    stats.build_side = stats.left_rows <= stats.right_rows ? stmt.left_table : stmt.right_table;
    stats.probe_side = stats.left_rows <= stats.right_rows ? stmt.right_table : stmt.left_table;
    stats.estimated_cost = hash_cost;
    stats.chosen_reason = "build hash table from smaller side";
  }
  return stats;
}
}

QueryResult JoinEngine::execute(Database& db, const JoinStmt& stmt) {
  const auto t0 = Clock::now();
  const auto& left_schema = db.schema(stmt.left_table);
  const auto& right_schema = db.schema(stmt.right_table);
  const auto left_idx = left_schema.column_index(stmt.left_column);
  const auto right_idx = right_schema.column_index(stmt.right_column);
  if (!left_idx) throw Error("unknown join left column: " + stmt.left_column);
  if (!right_idx) throw Error("unknown join right column: " + stmt.right_column);

  auto left_rows = db.select_all(stmt.left_table);
  QueryResult out;
  out.columns.reserve(left_schema.columns.size() + right_schema.columns.size());
  for (const auto& c : left_schema.columns) out.columns.push_back(stmt.left_table + "." + c.name);
  for (const auto& c : right_schema.columns) out.columns.push_back(stmt.right_table + "." + c.name);

  JoinStats stats = base_stats(db, stmt);
  stats.left_rows = left_rows.size();

  const auto t1 = Clock::now();
  if (db.has_index(stmt.right_table, stmt.right_column)) {
    stats.algorithm = "indexed_nested_loop_join_v1";
    stats.indexed_candidate = true;
    stats.build_rows = 0;
    stats.probe_rows = left_rows.size();
    stats.build_side = stmt.right_table + "." + stmt.right_column + " index";
    stats.probe_side = stmt.left_table;
    stats.chosen_reason = "right-side index supports direct lookup for each left row";
    for (const auto& left : left_rows) {
      Condition lookup; lookup.column=stmt.right_column; lookup.op="=="; lookup.value=left.values[*left_idx];
      auto matches = db.select_index_equal(stmt.right_table, lookup);
      ++stats.comparisons;
      if (matches.empty() && stmt.join_type == "left") {
        std::vector<std::string> row;
        row.reserve(left.values.size() + right_schema.columns.size());
        for (const auto& v : left.values) row.push_back(value_to_string(v));
        for (size_t i = 0; i < right_schema.columns.size(); ++i) row.push_back("null");
        out.rows.push_back(std::move(row));
      }
      for (const auto& right : matches) {
        std::vector<std::string> row;
        row.reserve(left.values.size() + right.values.size());
        for (const auto& v : left.values) row.push_back(value_to_string(v));
        for (const auto& v : right.values) row.push_back(value_to_string(v));
        out.rows.push_back(std::move(row));
      }
    }
    const auto t2 = Clock::now();
    stats.output_rows = out.rows.size();
    stats.planning_us = micros(t0, t1);
    stats.build_us = 0;
    stats.probe_us = micros(t1, t2);
    stats.total_us = micros(t0, t2);
    remember(stats);
    out.message = std::to_string(out.rows.size()) + " joined row(s) joined_rows=" + std::to_string(out.rows.size()) + " algorithm=" + stats.algorithm;
    return out;
  }

  if (stmt.join_type == "inner" && db.has_index(stmt.left_table, stmt.left_column)) {
    auto right_rows_for_probe = db.select_all(stmt.right_table);
    stats.algorithm = "reordered_indexed_nested_loop_join_v1";
    stats.indexed_candidate = true;
    stats.reordered = true;
    stats.build_rows = 0;
    stats.probe_rows = right_rows_for_probe.size();
    stats.right_rows = right_rows_for_probe.size();
    stats.build_side = stmt.left_table + "." + stmt.left_column + " index";
    stats.probe_side = stmt.right_table;
    stats.chosen_reason = "inner join reordered to use available left-side index";
    for (const auto& right : right_rows_for_probe) {
      Condition lookup; lookup.column=stmt.left_column; lookup.op="=="; lookup.value=right.values[*right_idx];
      auto matches = db.select_index_equal(stmt.left_table, lookup);
      ++stats.comparisons;
      for (const auto& left : matches) {
        std::vector<std::string> row;
        row.reserve(left.values.size() + right.values.size());
        for (const auto& v : left.values) row.push_back(value_to_string(v));
        for (const auto& v : right.values) row.push_back(value_to_string(v));
        out.rows.push_back(std::move(row));
      }
    }
    const auto t2 = Clock::now();
    stats.output_rows = out.rows.size();
    stats.planning_us = micros(t0, t1);
    stats.build_us = 0;
    stats.probe_us = micros(t1, t2);
    stats.total_us = micros(t0, t2);
    remember(stats);
    out.message = std::to_string(out.rows.size()) + " joined row(s) joined_rows=" + std::to_string(out.rows.size()) + " algorithm=" + stats.algorithm + " reordered=true";
    return out;
  }

  auto right_rows = db.select_all(stmt.right_table);
  stats.right_rows = right_rows.size();
  if (stmt.join_type == "left") {
    stats.algorithm = "left_hash_join_v1";
    std::unordered_map<std::string, std::vector<size_t>> hash;
    hash.reserve(right_rows.size() * 2 + 1);
    for (size_t i = 0; i < right_rows.size(); ++i) hash[key_of(right_rows[i].values[*right_idx])].push_back(i);
    const auto t2 = Clock::now();
    for (const auto& left : left_rows) {
      const auto key = key_of(left.values[*left_idx]);
      auto it = hash.find(key);
      ++stats.comparisons;
      if (it == hash.end()) {
        std::vector<std::string> row;
        row.reserve(left.values.size() + right_schema.columns.size());
        for (const auto& v : left.values) row.push_back(value_to_string(v));
        for (size_t i = 0; i < right_schema.columns.size(); ++i) row.push_back("null");
        out.rows.push_back(std::move(row));
        continue;
      }
      for (size_t right_pos : it->second) {
        const Row& right = right_rows[right_pos];
        std::vector<std::string> row;
        row.reserve(left.values.size() + right.values.size());
        for (const auto& v : left.values) row.push_back(value_to_string(v));
        for (const auto& v : right.values) row.push_back(value_to_string(v));
        out.rows.push_back(std::move(row));
      }
    }
    const auto t3 = Clock::now();
    stats.hash_join = true;
    stats.build_side = stmt.right_table;
    stats.probe_side = stmt.left_table;
    stats.chosen_reason = "left outer join preserves left rows and builds right hash table";
    stats.build_rows = right_rows.size();
    stats.probe_rows = left_rows.size();
    stats.output_rows = out.rows.size();
    stats.hash_buckets = hash.bucket_count();
    stats.planning_us = micros(t0, t1);
    stats.build_us = micros(t1, t2);
    stats.probe_us = micros(t2, t3);
    stats.total_us = micros(t0, t3);
    remember(stats);
    out.message = std::to_string(out.rows.size()) + " joined row(s) joined_rows=" + std::to_string(out.rows.size()) + " algorithm=" + stats.algorithm;
    return out;
  }
  const bool build_right = right_rows.size() <= left_rows.size();
  const auto& build_rows_ref = build_right ? right_rows : left_rows;
  const auto& probe_rows_ref = build_right ? left_rows : right_rows;
  const size_t build_col = build_right ? *right_idx : *left_idx;
  const size_t probe_col = build_right ? *left_idx : *right_idx;

  std::unordered_map<std::string, std::vector<size_t>> hash;
  hash.reserve(build_rows_ref.size() * 2 + 1);
  for (size_t i = 0; i < build_rows_ref.size(); ++i) {
    hash[key_of(build_rows_ref[i].values[build_col])].push_back(i);
  }
  const auto t2 = Clock::now();

  for (const auto& probe : probe_rows_ref) {
    const auto key = key_of(probe.values[probe_col]);
    auto it = hash.find(key);
    ++stats.comparisons;
    if (it == hash.end()) continue;
    for (size_t build_pos : it->second) {
      const Row& build = build_rows_ref[build_pos];
      const Row& left = build_right ? probe : build;
      const Row& right = build_right ? build : probe;
      std::vector<std::string> row;
      row.reserve(left.values.size() + right.values.size());
      for (const auto& v : left.values) row.push_back(value_to_string(v));
      for (const auto& v : right.values) row.push_back(value_to_string(v));
      out.rows.push_back(std::move(row));
    }
  }
  const auto t3 = Clock::now();

  stats.algorithm = "hash_join_v1";
  stats.hash_join = true;
  stats.build_side = build_right ? stmt.right_table : stmt.left_table;
  stats.probe_side = build_right ? stmt.left_table : stmt.right_table;
  stats.reordered = !build_right;
  stats.chosen_reason = build_right ? "right side is smaller/equal hash build" : "inner join reordered to build smaller left side";
  stats.build_rows = build_rows_ref.size();
  stats.probe_rows = probe_rows_ref.size();
  stats.output_rows = out.rows.size();
  stats.hash_buckets = hash.bucket_count();
  stats.planning_us = micros(t0, t1);
  stats.build_us = micros(t1, t2);
  stats.probe_us = micros(t2, t3);
  stats.total_us = micros(t0, t3);
  remember(stats);

  out.message = std::to_string(out.rows.size()) + " joined row(s) joined_rows=" + std::to_string(out.rows.size()) + " algorithm=" + stats.algorithm;
  return out;
}

QueryResult JoinEngine::explain(Database& db, const JoinStmt& stmt, bool analyze) {
  const auto t0 = Clock::now();
  auto stats = base_stats(db, stmt);
  stats.planning_us = micros(t0, Clock::now());
  QueryResult out;
  out.columns = {"field", "value"};
  out.rows.push_back({"kind", "join"});
  out.rows.push_back({"algorithm", stats.algorithm});
  out.rows.push_back({"left_table", stmt.left_table});
  out.rows.push_back({"right_table", stmt.right_table});
  out.rows.push_back({"join_type", stmt.join_type});
  out.rows.push_back({"left_column", stmt.left_column});
  out.rows.push_back({"right_column", stmt.right_column});
  out.rows.push_back({"estimated_left_rows", std::to_string(stats.left_rows)});
  out.rows.push_back({"estimated_right_rows", std::to_string(stats.right_rows)});
  out.rows.push_back({"indexed_candidate", stats.indexed_candidate ? "true" : "false"});
  out.rows.push_back({"reordered", stats.reordered ? "true" : "false"});
  out.rows.push_back({"build_side", stats.build_side});
  out.rows.push_back({"probe_side", stats.probe_side});
  out.rows.push_back({"estimated_cost", std::to_string(stats.estimated_cost)});
  out.rows.push_back({"chosen_reason", stats.chosen_reason});
  out.rows.push_back({"alternatives", "hash_join,indexed_nested_loop,reordered_indexed_nested_loop"});
  out.rows.push_back({"planner_phase", "join-reorder-v32"});
  out.rows.push_back({"planning_us", std::to_string(stats.planning_us)});
  if (analyze) {
    auto executed = execute(db, stmt);
    auto actual = last_stats();
    out.rows.push_back({"actual_rows", std::to_string(actual.output_rows)});
    out.rows.push_back({"build_rows", std::to_string(actual.build_rows)});
    out.rows.push_back({"probe_rows", std::to_string(actual.probe_rows)});
    out.rows.push_back({"hash_buckets", std::to_string(actual.hash_buckets)});
    out.rows.push_back({"comparisons", std::to_string(actual.comparisons)});
    out.rows.push_back({"actual_reordered", actual.reordered ? "true" : "false"});
    out.rows.push_back({"actual_build_side", actual.build_side});
    out.rows.push_back({"actual_probe_side", actual.probe_side});
    out.rows.push_back({"build_us", std::to_string(actual.build_us)});
    out.rows.push_back({"probe_us", std::to_string(actual.probe_us)});
    out.rows.push_back({"total_us", std::to_string(actual.total_us)});
    (void)executed;
  } else {
    remember(stats);
  }
  out.message = analyze ? "join plan analysis" : "join plan";
  return out;
}

std::string JoinEngine::status() {
  const auto s = last_stats();
  std::ostringstream out;
  out << "join_engine=v1\n";
  out << "algorithm=" << s.algorithm << "\n";
  out << "left_table=" << s.left_table << "\n";
  out << "right_table=" << s.right_table << "\n";
  out << "left_column=" << s.left_column << "\n";
  out << "right_column=" << s.right_column << "\n";
  out << "left_rows=" << s.left_rows << "\n";
  out << "right_rows=" << s.right_rows << "\n";
  out << "build_rows=" << s.build_rows << "\n";
  out << "probe_rows=" << s.probe_rows << "\n";
  out << "output_rows=" << s.output_rows << "\n";
  out << "joined_rows=" << s.output_rows << "\n";
  out << "hash_buckets=" << s.hash_buckets << "\n";
  out << "comparisons=" << s.comparisons << "\n";
  out << "reordered=" << (s.reordered ? "true" : "false") << "\n";
  out << "build_side=" << s.build_side << "\n";
  out << "probe_side=" << s.probe_side << "\n";
  out << "estimated_cost=" << s.estimated_cost << "\n";
  out << "chosen_reason=" << s.chosen_reason << "\n";
  out << "planning_us=" << s.planning_us << "\n";
  out << "build_us=" << s.build_us << "\n";
  out << "probe_us=" << s.probe_us << "\n";
  out << "total_us=" << s.total_us << "\n";
  out << "features=hash_join_v1,indexed_nested_loop_candidate,reordered_indexed_nested_loop_v1,join_explain_analyze";
  return out.str();
}

JoinStats JoinEngine::last_stats() {
  std::lock_guard<std::mutex> lock(g_join_mu);
  return g_last_join;
}
}
