#include "core/database.hpp"
#include "runtime/performance.hpp"
#include "runtime/wal_group_commit.hpp"
#include "storage/table.hpp"
#include "storage/wal.hpp"
#include "runtime/plan_cache.hpp"
#include "mysql/protocol.hpp"
#include "query/ast.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::vector<prism::Row> make_rows(uint64_t first, uint64_t count) {
  std::vector<prism::Row> rows;
  rows.reserve(count);
  for (uint64_t i = 0; i < count; ++i) {
    const uint64_t id = first + i;
    prism::Row row;
    row.values = {
      static_cast<int64_t>(id),
      std::string("user") + std::to_string(id),
      std::string("user") + std::to_string(id) + "@example.com",
      static_cast<double>(id % 10000) / 10.0
    };
    rows.push_back(std::move(row));
  }
  return rows;
}

uint64_t arg_u64(int argc, char** argv, const std::string& key, uint64_t fallback) {
  for (int i = 1; i + 1 < argc; ++i) {
    if (argv[i] == key) return std::stoull(argv[i + 1]);
  }
  return fallback;
}

std::string arg_string(int argc, char** argv, const std::string& key, std::string fallback = {}) {
  for (int i = 1; i + 1 < argc; ++i) {
    if (argv[i] == key) return argv[i + 1];
  }
  return fallback;
}

} // namespace

int main(int argc, char** argv) {
  const uint64_t rows = arg_u64(argc, argv, "--rows", 1000);
  const uint64_t batch = arg_u64(argc, argv, "--batch", 1000);
  const uint64_t point_iterations = arg_u64(argc, argv, "--point-iterations", 250);
  const uint64_t update_iterations = arg_u64(argc, argv, "--update-iterations", 25);
  const std::string json_out = arg_string(argc, argv, "--json-out");

  auto root = std::filesystem::temp_directory_path() / "prismdb_perf_foundation_v71";
  std::filesystem::remove_all(root);

  prism::PerfReport report;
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

  {
    prism::PerfTimer timer;
    uint64_t inserted = 0;
    while (inserted < rows) {
      const auto n = std::min<uint64_t>(batch, rows - inserted);
      db.insert_many("users", make_rows(inserted, n));
      inserted += n;
    }
    report.add(prism::make_perf_result("insert_many_batch", rows, rows, timer.seconds(), "batched writer baseline"));
  }

  {
    prism::PerfTimer timer;
    uint64_t found_total = 0;
    for (uint64_t i = 0; i < point_iterations; ++i) {
      prism::Condition lookup{"id", "==", static_cast<int64_t>(i % rows)};
      found_total += static_cast<uint64_t>(db.select_index_equal("users", lookup).size());
    }
    report.add(prism::make_perf_result("primary_key_point_lookup_generic", point_iterations, found_total, timer.seconds(), "generic indexed lookup baseline"));
  }

  {
    prism::PerfTimer timer;
    uint64_t found_total = 0;
    for (uint64_t i = 0; i < point_iterations; ++i) {
      prism::Condition lookup{"id", "==", static_cast<int64_t>(i % rows)};
      found_total += static_cast<uint64_t>(db.select_primary_key_equal_fast("users", lookup).size());
    }
    report.add(prism::make_perf_result("primary_key_point_lookup_fast", point_iterations, found_total, timer.seconds(), "direct primary-key index-to-row fast path"));
  }

  std::cout << db.primary_key_fast_path_status() << "\n";
  std::cout << prism::TableFile::cache_status() << "\n";

  {
    prism::PlanCache cache;
    cache.remember("SELECT * FROM users WHERE id = ?", "primary-key-fast-path", 1);
    prism::PerfTimer timer;
    uint64_t hits = 0;
    for (uint64_t i = 0; i < point_iterations * 8; ++i) {
      auto hit = cache.lookup(" select  *  from USERS where ID = ? ", 1);
      if (hit) ++hits;
    }
    report.add(prism::make_perf_result("plan_cache_repeated_lookup", point_iterations * 8, hits, timer.seconds(), "normalized fingerprint lookup cache"));
    std::cout << cache.status() << "\n";
  }

  {
    prism::PreparedStatementCache cache;
    cache.prepare("stmt_pk_user", "SELECT * FROM users WHERE id = ?", "primary-key-fast-path", 1);
    prism::PerfTimer timer;
    uint64_t hits = 0;
    for (uint64_t i = 0; i < point_iterations * 8; ++i) {
      auto hit = cache.lookup("stmt_pk_user", 1);
      if (hit) {
        ++hits;
        cache.record_execute("stmt_pk_user");
      }
    }
    report.add(prism::make_perf_result("prepared_statement_cache_lookup", point_iterations * 8, hits, timer.seconds(), "prepared statement plan cache hot path"));
    std::cout << cache.status() << "\n";
  }

  {
    prismdb::mysql::QueryResult mysql_result;
    mysql_result.columns = {"id", "name", "email", "balance"};
    for (uint64_t i = 0; i < rows; ++i) {
      mysql_result.rows.push_back({std::to_string(i), "user" + std::to_string(i), "user" + std::to_string(i) + "@example.com", std::to_string(i % 1000)});
    }
    prism::PerfTimer timer;
    std::size_t encoded_bytes = 0;
    for (uint64_t i = 0; i < 16; ++i) {
      auto encoded = prismdb::mysql::make_text_resultset_fast(1, mysql_result, "prismdb", "users");
      encoded_bytes += encoded.size();
    }
    report.add(prism::make_perf_result("mysql_fast_resultset_encode", 16, static_cast<uint64_t>(encoded_bytes), timer.seconds(), "direct row batch to MySQL text packets"));
    std::cout << prismdb::mysql::resultset_encoder_status() << "\n";
  }

  {
    prism::PerfTimer timer;
    prism::Condition range{"id", ">=", static_cast<int64_t>(rows > 1000 ? rows - 1000 : 0)};
    const auto found = db.select_index_range("users", range);
    report.add(prism::make_perf_result("indexed_range_lookup", 1, static_cast<uint64_t>(found.size()), timer.seconds(), "range index baseline"));
  }

  {
    prism::PerfTimer timer;
    uint64_t changed = 0;
    for (uint64_t i = 0; i < update_iterations; ++i) {
      prism::Condition where{"id", "==", static_cast<int64_t>(i % rows)};
      std::vector<prism::Assignment> assignments = {{"balance", static_cast<double>(i)}};
      changed += db.update("users", where, assignments);
    }
    report.add(prism::make_perf_result("update_by_primary_key", update_iterations, changed, timer.seconds(), "update() now dispatches equality-on-primary-key into dedicated fast path"));
  }


  {
    prism::PerfTimer timer;
    uint64_t changed = 0;
    for (uint64_t i = update_iterations; i < update_iterations * 2; ++i) {
      prism::Condition where{"id", "==", static_cast<int64_t>(i % rows)};
      std::vector<prism::Assignment> assignments = {{"balance", static_cast<double>(i + 1000)}};
      changed += db.update_primary_key_equal_fast("users", where, assignments);
    }
    report.add(prism::make_perf_result("update_by_primary_key_direct_fast", update_iterations, changed, timer.seconds(), "explicit dedicated primary-key update fast path"));
  }

  {
    const auto first_delete_id = rows > (update_iterations * 3) ? rows - (update_iterations * 3) : 0;
    prism::PerfTimer timer;
    uint64_t erased = 0;
    for (uint64_t i = 0; i < update_iterations; ++i) {
      prism::Condition where{"id", "==", static_cast<int64_t>((first_delete_id + i) % rows)};
      erased += db.erase_primary_key_equal_fast("users", where);
    }
    report.add(prism::make_perf_result("delete_by_primary_key_direct_fast", update_iterations, erased, timer.seconds(), "explicit dedicated primary-key delete fast path"));
  }

  {
    prism::PerfTimer timer;
    prism::Condition where{"id", ">=", static_cast<int64_t>(rows > update_iterations ? rows - update_iterations : 0)};
    std::vector<prism::Assignment> assignments = {{"balance", 999.0}};
    const auto changed = db.update("users", where, assignments);
    report.add(prism::make_perf_result("update_range_batch", 1, changed, timer.seconds(), "single statement batch update path"));
  }

  {
    prism::PerfTimer timer;
    prism::Condition where{"id", ">=", static_cast<int64_t>(rows > update_iterations ? rows - update_iterations : 0)};
    const auto erased = db.erase("users", where);
    report.add(prism::make_perf_result("delete_range_batch", 1, erased, timer.seconds(), "single statement batch delete/tombstone path"));
  }

  std::cout << db.hotpath_status() << "\n";

  {
    auto wal_root = std::filesystem::temp_directory_path() / "prismdb_perf_wal_v71";
    std::filesystem::remove_all(wal_root);
    prism::WriteAheadLog wal(wal_root);
    wal.set_durability_mode("throughput");
    std::vector<std::vector<uint8_t>> payloads;
    payloads.reserve(static_cast<size_t>(batch));
    const std::string base = "wal-payload-v67";
    for (uint64_t i = 0; i < batch; ++i) payloads.emplace_back(base.begin(), base.end());
    prism::PerfTimer timer;
    uint64_t appended = 0;
    while (appended < rows) {
      const auto n = std::min<uint64_t>(batch, rows - appended);
      if (n == payloads.size()) wal.append_many("users", payloads);
      else wal.append_many("users", std::vector<std::vector<uint8_t>>(payloads.begin(), payloads.begin() + static_cast<std::ptrdiff_t>(n)));
      appended += n;
    }
    report.add(prism::make_perf_result("wal_persistent_stream_throughput", rows, rows, timer.seconds(), "real WAL append_many using persistent stream in throughput mode"));
    std::cout << wal.commit_status() << "\n";
    std::filesystem::remove_all(wal_root);
  }

  {
    prism::PerfTimer timer;
    prism::WalGroupCommitHook hook(prism::group_commit_policy_for("balanced"));
    for (uint64_t i = 0; i < rows; ++i) hook.queue_record();
    hook.flush_now();
    const auto seconds = timer.seconds();
    report.add(prism::make_perf_result("wal_group_commit_model", rows, rows, seconds, "balanced policy model"));
    std::cout << hook.status() << "\n";
  }

  const auto text = report.to_text();
  std::cout << text;
  if (!json_out.empty()) {
    std::ofstream out(json_out);
    out << report.to_json();
  }
  std::filesystem::remove_all(root);
  return 0;
}
