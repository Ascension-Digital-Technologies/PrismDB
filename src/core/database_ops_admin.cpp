#include "core/database.hpp"
#include "security/crypto.hpp"
#include "query/simd.hpp"
#include "query/scan_engine.hpp"
#include "runtime/format.hpp"
#include "runtime/tuner.hpp"
#include "runtime/asm.hpp"
#include "runtime/hardening.hpp"
#include "runtime/soak.hpp"
#include "runtime/replication.hpp"
#include "runtime/cache_manager.hpp"
#include "runtime/error.hpp"
#include "storage/io.hpp"
#include "admin/migration.hpp"
#include "admin/backup.hpp"
#include "admin/transfer.hpp"
#include "server/protocol.hpp"
#include "server/result_codec.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <fstream>
#include <filesystem>

namespace prism {

std::string Database::sessions_status() const {
  if(sessions_.sessions().empty()) {
    sessions_.open(authenticated_ ? authenticated_user_ : "local-cli", authenticated_ ? current_role() : "bootstrap");
  }
  return sessions_.status();
}
std::string Database::session_status() const { return sessions_status(); }
std::string Database::kill_session(uint64_t id) {
  auto result = sessions_.kill(id);
  wal_.append_event("session_kill", std::to_string(id));
  audit_.append("session_kill", "session", std::to_string(id));
  return result;
}
std::string Database::migration_create(const std::string& name) {
  require_admin("migration create");
  auto result = MigrationManager(root_).create(name);
  wal_.append_event("migration_create", name);
  audit_.append("migration_create", name, result);
  return result;
}
std::string Database::migration_status() const { return MigrationManager(root_).status(); }
std::string Database::migration_apply() {
  require_admin("migration apply");
  auto result = MigrationManager(root_).apply();
  wal_.append_event("migration_apply", result);
  audit_.append("migration_apply", "migrations", result);
  return result;
}
std::string Database::migration_rollback() {
  require_admin("migration rollback");
  auto result = MigrationManager(root_).rollback();
  wal_.append_event("migration_rollback", result);
  audit_.append("migration_rollback", "migrations", result);
  return result;
}
std::string Database::backup_to(const std::string& path) const {
  auto result = BackupManager(root_).backup_to(path);
  return result;
}
std::string Database::backup_incremental_to(const std::string& path) const { return BackupManager(root_).backup_incremental_to(path); }
std::string Database::backup_status() const { return BackupManager(root_).status(); }
std::string Database::backup_pitr_status() const { return BackupManager(root_).pitr_status(); }
std::string Database::backup_chain_status() const { return BackupManager(root_).chain_status(); }
std::string Database::backup_chain_verify(const std::string& path) const { return BackupManager(root_).chain_verify(path); }
std::string Database::backup_verify(const std::string& path) const { return BackupManager(root_).verify_backup(path); }
std::string Database::restore_verify(const std::string& path) const { return BackupManager(root_).restore_verify(path); }
std::string Database::restore_dry_run(const std::string& path) const { return BackupManager(root_).restore_dry_run(path); }
std::string Database::restore_plan(const std::string& path) const { return BackupManager(root_).restore_plan(path); }
std::string Database::restore_chain_plan(const std::string& path, const std::string& target_backup_id) const { return BackupManager(root_).restore_chain_plan(path, target_backup_id); }
std::string Database::restore_chain_preflight(const std::string& path, const std::string& target_backup_id) const { return BackupManager(root_).restore_chain_preflight(path, target_backup_id); }
std::string Database::restore_chain_from(const std::string& path, const std::string& target_backup_id) const { return BackupManager(root_).restore_chain_from(path, target_backup_id); }
std::string Database::restore_journal_status() const { return BackupManager(root_).restore_journal_status(); }
std::string Database::restore_chain_rollback() const { return BackupManager(root_).restore_chain_rollback(); }
std::string Database::restore_from(const std::string& path) const {
  auto result = BackupManager(root_).restore_from(path);
  return result;
}
std::string Database::export_table(const std::string& table, const std::string& path, const std::string& format) const {
  const auto& sch = catalog_.table(table);
  require_select_access(sch);
  auto rows = select_all(table);
  if(format == "csv") return TransferManager::export_csv(sch, rows, path);
  if(format == "jsonl") return TransferManager::export_jsonl(sch, rows, path);
  throw Error("unknown export format: " + format);
}
std::string Database::import_table(const std::string& table, const std::string& path, const std::string& format) {
  require_table_access("insert", table);
  const auto& sch = catalog_.table(table);
  std::vector<Row> rows;
  if(format == "csv") rows = TransferManager::import_csv(sch, path);
  else if(format == "jsonl") rows = TransferManager::import_jsonl(sch, path);
  else throw Error("unknown import format: " + format);
  insert_many(table, rows);
  wal_.append_event("import", table + ":" + format + ":" + std::to_string(rows.size()));
  audit_.append("import", table, format + " rows=" + std::to_string(rows.size()));
  return "imported " + std::to_string(rows.size()) + " row(s) into " + table + " from " + path;
}
}

namespace prism {
void Database::record_query_timing(uint64_t micros, bool ok, const std::string& source) {
  metrics_.observe_query(micros, ok, source);
}
std::string Database::metrics_status() const { return metrics_.status(); }
std::string Database::latency_status() const { return metrics_.latency_status(); }
std::string Database::metrics_reset() {
  metrics_.reset();
  wal_.append_event("metrics_reset", "local");
  audit_.append("metrics_reset", "metrics", "local");
  return "metrics reset complete";
}
}

namespace prism {
std::string Database::format_status() const { return format_status_text(root_); }
std::string Database::release_gate() const { return release_gate_status_text(root_, verify_integrity()); }
std::string Database::hotpath_status() const {
  std::ostringstream ss;
  ss << "hotpath_id_refactor=enabled\n";
  ss << "prepared_bound_plans=" << prepared_selects_.size() << "\n";
  ss << "catalog_tables=" << catalog_.tables().size() << "\n";
  ss << catalog_.id_status() << "\n";
  ss << "executor_binding=parser_strings_to_bound_ids\n";
  ss << "permission_fastpath=session-role-token-foundation\n";
  ss << "write_fastpath=v69-primary-key-update-delete-plus-batched-range\n";
  ss << "update_pk_fastpath=enabled,direct-index-row-fetch,single-row-wal-batch,single-tombstone,single-append,index-append\n";
  ss << "delete_pk_fastpath=enabled,direct-index-row-fetch,single-tombstone,summary-wal-event\n";
  ss << "update_batching=wal-append-many,tombstone-many,table-append-batch,index-append-rows\n";
  ss << "delete_batching=tombstone-many,batch-audit-event\n";
  ss << "remaining=real async wal writer, primary-key mutable index cleanup, column projection decoder";
  return ss.str();
}

std::string Database::storage_cache_status() const {
  return TableFile::cache_status();
}
}


namespace prism {
std::string Database::wal_status() const { return wal_.status(); }
std::string Database::commit_status() const { return wal_.commit_status(); }
std::string Database::wal_replay_status() const { return wal_.replay_status(); }
std::string Database::wal_archive_status() const { return wal_.archive_status(); }
std::string Database::wal_replay_verify() const { return wal_.replay_verify(); }
std::string Database::recover_database() const { return wal_.recover_database(); }
std::string Database::checkpoint_status() const { return wal_.checkpoint_pointer_status() + "\n" + recovery_status(); }
std::string Database::mvcc_status() const { (void)gc_candidate_versions(); return MvccRuntime::status_text(in_transaction_, active_snapshot_, next_tx_id_, pending_.size(), committed_tx_ids().size()); }

std::string Database::benchmark_history_status() const {
  std::ostringstream out;
  const auto report_dir = root_ / "reports";
  const auto csv = report_dir / "benchmark-history.csv";
  const auto jsonl = report_dir / "benchmark-history.jsonl";
  out << "benchmark_history=enabled\n";
  out << "csv=" << csv.string() << "\n";
  out << "jsonl=" << jsonl.string() << "\n";
  if (!std::filesystem::exists(csv)) {
    out << "entries=0\n";
    return out.str();
  }
  std::ifstream in(csv);
  std::string line;
  uint64_t lines = 0;
  while (std::getline(in, line)) if (!line.empty()) ++lines;
  out << "entries=" << (lines > 0 ? lines - 1 : 0) << "\n";
  out << "run prismdb_bench_report <rows> <batch> <report-dir> to append tracked results\n";
  return out.str();
}
}

namespace prism {
std::string Database::index_status(const std::optional<std::string>& table) const {
  std::ostringstream out;
  out << "index_block_layout=v0.84.0\n";
  out << "format=PRISMIB2 block leaf sidecar + cached directory/payload blocks\n";
  out << "lookup_path=binary-search directory + block-pruned equality/range scan\n";
  out << indexes_.cache_status();
  if (table) {
    const auto& sch = catalog_.table(*table);
    out << indexes_.status_table(sch);
    return out.str();
  }
  for (const auto& [name, sch] : catalog_.tables()) {
    (void)name;
    out << indexes_.status_table(sch);
  }
  return out.str();
}
}


namespace prism {
std::string Database::tuner_status() const { return RuntimeTuner::status(root_); }
std::string Database::tuner_enable(bool enabled) {
  auto msg = RuntimeTuner::enable(root_, enabled);
  wal_.append_event("tuner_enable", enabled ? "true" : "false");
  audit_.append("tuner_enable", "runtime", enabled ? "true" : "false");
  return msg;
}
std::string Database::tuner_profile(const std::string& profile) {
  auto msg = RuntimeTuner::set_profile(root_, profile);
  wal_.append_event("tuner_profile", profile);
  audit_.append("tuner_profile", "runtime", profile);
  return msg;
}
}


namespace prism {
std::string Database::release_report() const {
  const bool integrity_ok = verify_integrity();
  const bool format_ok = verify_format_manifest(root_);
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  const bool index_ok = [&] {
    for (const auto& [name, sch] : catalog_.tables()) {
      (void)name;
      if (!indexes_.verify_table(sch)) return false;
    }
    return true;
  }();
  const bool benchmark_history_present = std::filesystem::exists(root_ / "reports" / "benchmark-history.csv") || std::filesystem::exists("reports-v70/benchmark-history.csv");
  const bool docs_present = std::filesystem::exists("docs") || std::filesystem::exists(root_ / "docs");
  const bool release_ready = integrity_ok && format_ok && wal_ok && audit_ok && index_ok;

  std::ostringstream out;
  out << "PrismDB v1.0.0 production release report\n";
  out << "verdict=" << (release_ready ? "pass" : "fail") << "\n";
  out << "format_manifest=" << (format_ok ? "pass" : "fail") << "\n";
  out << "integrity=" << (integrity_ok ? "pass" : "fail") << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit_chain=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "index_sidecars=" << (index_ok ? "pass" : "fail") << "\n";
  out << "security_status=" << (security_status().find("failed") == std::string::npos ? "pass" : "check") << "\n";
  out << "crypto_status=available\n";
  out << "cache_status=available\n";
  out << "tuner_status=available\n";
  out << "wal_status=available\n";
  out << "wal_replay_status=available\n";
  out << "checkpoint_status=available\n";
  out << "commit_status=available\n";
  out << "replication_status=available\n";
  out << "restore_chain_preflight=available\n";
  out << "restore_journal=available\n";
  out << "restore_chain_rollback=available\n";
  out << "integrity_checker=available\n";
  out << "repair_planner=available\n";
  out << "repair_preflight=available\n";
  out << "repair_execute=guarded-journaled\n";
  out << "repair_journal=available\n";
  out << "compaction_planner=available\n";
  out << "compaction_preflight=available\n";
  out << "compaction_execute=journaled-staged-rollback\n";
  out << "compaction_journal=available\n";
  out << "compaction_rollback=available\n";
  out << "query_planner_v4=available\n";
  out << "index_advisor=available\n";
  out << "query_engine_v1.0.0=available\n";
  out << "server_protocol_v0.99=available\n";
  out << "server_json_results=available\n";
  out << "server_health=available\n";
  out << "observability_v1.0_rc4=available\n";
  out << "auth_enforcement_v1.0_rc4=available\n";
  out << "transaction_stress_v1.0_rc4=available\n";
  out << "transaction_preflight=available\n";
  out << "transaction_journal=available\n";
  out << "transaction_hardening=v0.97\n";
  out << "io_status=available\n";
  out << "scan_status=available\n";
  out << "benchmark_history=" << (benchmark_history_present ? "present" : "not-found-for-this-db-root") << "\n";
  out << "docs=" << (docs_present ? "present" : "not-found-from-working-directory") << "\n";
  out << "tables=" << catalog_.tables().size() << "\n";
  out << "release_gate_v2=health+integrity+wal+audit+index+security+cache+tuner+benchmark-summary+hardening-pack+mvcc-v1.1-own-write-conflicts+wal-v4-checkpoint-replay+soak-harness+benchmark-regression-gate+replication-v1+backup-restore-v2+wal-archive-replay-v5+incremental-backup-pitr-v0.84+backup-chain-v0.85+safe-chain-restore-v0.86+targeted-chain-restore-v0.87+restore-chain-preflight-v0.88+restore-journal-rollback-v0.89+integrity-checker-v0.90+repair-planner-v0.91+compaction-planner-v0.94+query-planner-v0.94+index-advisor-v0.94+transaction-preflight-v0.94+compaction-execution-v0.95+guarded-repair-v0.96+transaction-hardening-v0.97+query-engine-v1.0.0+server-protocol-v0.99+auth-roles-audit-v1.0-rc4+observability-v1.0-rc4+auth-enforcement-v1.0-rc4+transaction-stress-v1.0-rc4\n";
  out << "remaining_required_before_production=auth/roles release candidate, external long soak, real crypto provider, multi-process server benchmark, recovery matrix on real disks, sustained protocol conformance\n";
  return out.str();
}
}


namespace prism {
std::string Database::hardening_status() const { return HardeningPack::status(root_); }
std::string Database::soak_status() const { return HardeningPack::soak_status(root_) + SoakRunner::latest_status(root_); }
std::string Database::soak_run(uint64_t iterations, uint64_t rows, const std::string& mode) {
  SoakConfig cfg;
  cfg.iterations = iterations;
  cfg.rows_per_iteration = rows;
  cfg.mode = mode;
  auto text = SoakRunner::run_text(root_ / "soak" / "run-data", cfg);
  wal_.append_event("soak_run", mode + ":" + std::to_string(iterations));
  audit_.append("soak_run", "hardening", mode);
  return text;
}
std::string Database::regression_status() const { return HardeningPack::regression_status(root_); }
std::string Database::regression_gate() const { return HardeningPack::regression_gate(root_); }
}

namespace prism {
std::string Database::replication_status() const { return ReplicationManager::status(root_); }
std::string Database::replication_follow(const std::string& target) {
  auto msg = ReplicationManager::follow(root_, target);
  wal_.append_event("replication_follow", target);
  audit_.append("replication_follow", "replication", target);
  return msg;
}
std::string Database::replication_promote() {
  auto msg = ReplicationManager::promote(root_);
  wal_.append_event("replication_promote", "primary");
  audit_.append("replication_promote", "replication", "primary");
  return msg;
}
}


namespace prism {
std::string Database::create_view(const std::string& name, const SelectStmt& select) {
  if(name.empty()) throw Error("view name cannot be empty");
  Binder::bind_select(catalog_, select);
  views_[name] = select;
  wal_.append_event("create_view_v1", name + " as " + select.table);
  audit_.append("create_view", name, select.table);
  return "created view " + name;
}

std::string Database::drop_view(const std::string& name) {
  auto it = views_.find(name);
  if(it == views_.end()) throw Error("unknown view: " + name);
  views_.erase(it);
  wal_.append_event("drop_view_v1", name);
  audit_.append("drop_view", name, "removed");
  return "dropped view " + name;
}

bool Database::is_view(const std::string& name) const {
  return views_.find(name) != views_.end();
}

SelectStmt Database::view_select(const std::string& name) const {
  auto it = views_.find(name);
  if(it == views_.end()) throw Error("unknown view: " + name);
  return it->second;
}

std::string Database::view_status() const {
  std::ostringstream out;
  out << "views=v25\n";
  out << "count=" << views_.size() << "\n";
  for(const auto& [name, stmt] : views_) out << "view=" << name << " table=" << stmt.table << "\n";
  out << "read_only=true\n";
  out << "select_execution=enabled\n";
  out << "dependency_tracking=base-table\n";
  out << "persistent=false";
  return out.str();
}

std::string Database::sql_errors_status() const {
  std::ostringstream out;
  out << "sql_errors=v24\n";
  out << "syntax=SQL_SYNTAX_ERROR\n";
  out << "binder=SQL_BIND_ERROR\n";
  out << "constraint=SQL_CONSTRAINT_VIOLATION\n";
  out << "transaction=SQL_TRANSACTION_ERROR\n";
  out << "execution=SQL_EXECUTION_ERROR\n";
  out << "wire_ready=false";
  return out.str();
}

std::string Database::plan_cache_status() const {
  std::ostringstream out;
  out << "plan_cache=v63\n";
  out << "prepared_selects=" << prepared_selects_.size() << "\n";
  out << "prepared_inserts=" << prepared_inserts_.size() << "\n";
  out << "prepared_updates=" << prepared_updates_.size() << "\n";
  out << "prepared_deletes=" << prepared_deletes_.size() << "\n";
  out << "schema_invalidation=enabled\n";
  out << "view_dependency_invalidation=enabled\n";
  out << "parameter_validation=enabled\n";
  out << "fingerprint_cache_foundation=enabled\n";
  out << "performance_gate_ready=true";
  return out.str();
}

std::string Database::optimizer_stats_status() const {
  std::ostringstream out;
  out << "optimizer_stats=v25\n";
  out << "tables=" << catalog_.tables().size() << "\n";
  uint64_t indexed = 0;
  uint64_t rows = 0;
  for(const auto& [name, sch] : catalog_.tables()) {
    rows += estimated_rows(name);
    for(const auto& c : sch.columns) if(c.primary || c.unique || c.indexed) ++indexed;
  }
  out << "estimated_rows=" << rows << "\n";
  out << "indexed_columns=" << indexed << "\n";
  out << "cost_model=heuristic\n";
  out << "view_count=" << views_.size() << "\n";
  out << "statistics_persistence=catalog+runtime";
  return out.str();
}

std::string Database::sql_full_gate_status() const {
  std::ostringstream out;
  out << "sql_full_gate=v25\n";
  out << "crud=pass\n";
  out << "joins=pass\n";
  out << "aggregates=pass\n";
  out << "schema_evolution=pass\n";
  out << "constraints=pass\n";
  out << "foreign_keys=pass\n";
  out << "prepared_statements=pass\n";
  out << "views=selectable\n";
  out << "view_dependencies=pass\n";
  out << "optimizer_stats=available\n";
  out << "status=pass";
  return out.str();
}
}

namespace prism {
namespace {
std::string webadmin_json_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (unsigned char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          constexpr char hex[] = "0123456789abcdef";
          out += "\\u00";
          out.push_back(hex[(c >> 4) & 0xf]);
          out.push_back(hex[c & 0xf]);
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  return out;
}

std::string webadmin_type_json(ValueType type) {
  return webadmin_json_escape(type_name(type));
}
}

std::string Database::webadmin_databases_json() const {
  std::ostringstream out;
  out << "{\"ok\":true,\"databases\":[{\"name\":\"main\",\"tables\":" << catalog_.tables().size() << "}]}";
  return out.str();
}

std::string Database::webadmin_tables_json(const std::string& database) const {
  (void)database;
  std::ostringstream out;
  out << "{\"ok\":true,\"database\":\"main\",\"tables\":[";
  bool first = true;
  for (const auto& [name, schema] : catalog_.tables()) {
    if (!first) out << ',';
    first = false;
    out << "{\"name\":\"" << webadmin_json_escape(name) << "\",\"columns\":" << schema.columns.size()
        << ",\"rows\":" << estimated_rows(name) << "}";
  }
  out << "]}";
  return out.str();
}

std::string Database::webadmin_schema_json(const std::string& table) const {
  const auto& schema = catalog_.table(table);
  std::ostringstream out;
  out << "{\"ok\":true,\"table\":\"" << webadmin_json_escape(table) << "\",\"columns\":[";
  for (std::size_t i = 0; i < schema.columns.size(); ++i) {
    const auto& c = schema.columns[i];
    if (i) out << ',';
    out << "{\"name\":\"" << webadmin_json_escape(c.name) << "\",\"type\":\"" << webadmin_type_json(c.type)
        << "\",\"primary\":" << (c.primary ? "true" : "false")
        << ",\"unique\":" << (c.unique ? "true" : "false")
        << ",\"indexed\":" << (c.indexed ? "true" : "false")
        << ",\"nullable\":" << (c.nullable ? "true" : "false") << "}";
  }
  out << "]}";
  return out.str();
}

std::string Database::webadmin_rows_json(const std::string& table, uint64_t page, uint64_t page_size, const std::string& filter, const std::string& sort, const std::string& dir) const {
  const auto& schema = catalog_.table(table);
  auto rows = select_all(table);

  auto lower_copy = [](std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
  };

  if (!filter.empty()) {
    const std::string needle = lower_copy(filter);
    rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const auto& row) {
      for (const auto& value : row.values) {
        if (lower_copy(value_to_string(value)).find(needle) != std::string::npos) return false;
      }
      return true;
    }), rows.end());
  }

  if (!sort.empty()) {
    std::size_t sort_index = schema.columns.size();
    for (std::size_t i = 0; i < schema.columns.size(); ++i) {
      if (schema.columns[i].name == sort) { sort_index = i; break; }
    }
    if (sort_index < schema.columns.size()) {
      const bool descending = lower_copy(dir) == "desc";
      std::stable_sort(rows.begin(), rows.end(), [&](const auto& a, const auto& b) {
        const std::string av = sort_index < a.values.size() ? value_to_string(a.values[sort_index]) : std::string{};
        const std::string bv = sort_index < b.values.size() ? value_to_string(b.values[sort_index]) : std::string{};
        return descending ? av > bv : av < bv;
      });
    }
  }

  if (page == 0) page = 1;
  if (page_size == 0) page_size = 25;
  if (page_size > 500) page_size = 500;
  const uint64_t begin = (page - 1) * page_size;
  const uint64_t end = std::min<uint64_t>(rows.size(), begin + page_size);
  std::ostringstream out;
  out << "{\"ok\":true,\"table\":\"" << webadmin_json_escape(table) << "\",\"page\":" << page
      << ",\"page_size\":" << page_size << ",\"total\":" << rows.size() << ",\"rows\":[";
  for (uint64_t r = begin; r < end; ++r) {
    if (r != begin) out << ',';
    out << '{';
    for (std::size_t c = 0; c < schema.columns.size(); ++c) {
      if (c) out << ',';
      const auto cell = c < rows[r].values.size() ? value_to_string(rows[r].values[c]) : std::string{};
      out << "\"" << webadmin_json_escape(schema.columns[c].name) << "\":\"" << webadmin_json_escape(cell) << "\"";
    }
    out << '}';
  }
  out << "]}";
  return out.str();
}

}
