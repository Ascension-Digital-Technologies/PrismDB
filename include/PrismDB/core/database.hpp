#pragma once
#include "query/ast.hpp"
#include "record/value.hpp"
#include "schema/catalog.hpp"
#include "security/audit.hpp"
#include "security/keyring.hpp"
#include "security/auth.hpp"
#include "security/access.hpp"
#include "storage/wal.hpp"
#include "index/store.hpp"
#include "runtime/write_pipeline.hpp"
#include "runtime/workers.hpp"
#include "runtime/session.hpp"
#include "runtime/metrics.hpp"
#include "runtime/mvcc.hpp"
#include "runtime/tuner.hpp"
#include "query/vectorized.hpp"
#include "query/scan_engine.hpp"
#include "query/binder.hpp"
#include "cache/store.hpp"
#include <filesystem>
#include <set>
#include <unordered_map>
#include <mutex>
namespace prism {
class Database{
public:
  explicit Database(std::filesystem::path root);
  void open();
  void create_table(const TableSchema& s);
  std::string create_index(const std::string& name, const std::string& table, const std::string& column, bool unique=false);
  std::string drop_index(const std::string& name, const std::string& table, const std::optional<std::string>& column = std::nullopt);
  std::string create_view(const std::string& name, const SelectStmt& select);
  std::string drop_view(const std::string& name);
  std::string view_status() const;
  bool is_view(const std::string& name) const;
  SelectStmt view_select(const std::string& name) const;
  std::string sql_errors_status() const;
  std::string plan_cache_status() const;
  std::string optimizer_stats_status() const;
  std::string sql_full_gate_status() const;
  std::string alter_table_add_column(const std::string& table, const Column& column);
  std::string alter_table_rename_column(const std::string& table, const std::string& old_name, const std::string& new_name);
  std::string alter_table_drop_column(const std::string& table, const std::string& column);
  std::string alter_table_modify_column(const std::string& table, const Column& column);
  std::string alter_table_change_column(const std::string& table, const std::string& old_name, const Column& column);
  std::string alter_table_add_foreign_key(const std::string& table, const std::string& column, const std::string& ref_table, const std::string& ref_column, const std::string& on_delete = "restrict");
  std::string alter_table_drop_foreign_key(const std::string& table, const std::string& column, const std::optional<std::string>& ref_table = std::nullopt, const std::optional<std::string>& ref_column = std::nullopt);
  void insert(const std::string& t,const Row& r);
  void insert_many(const std::string& t,const std::vector<Row>& rows);
  void begin_transaction(const std::string& isolation = "snapshot");
  void commit_transaction();
  void rollback_transaction();
  std::string savepoint(const std::string& name);
  std::string rollback_to_savepoint(const std::string& name);
  bool in_transaction() const { return in_transaction_; }
  size_t pending_mutations() const { return pending_.size(); }
  uint64_t update(const std::string& t, const std::optional<Condition>& where, const std::vector<Assignment>& assignments);
  uint64_t erase(const std::string& t, const std::optional<Condition>& where);
  std::vector<Row> select_all(const std::string& t) const;
  std::vector<Row> select_scan_where(const std::string& t, const Condition& c) const;
  std::vector<Row> select_index_equal(const std::string& t, const Condition& c) const;
  std::vector<Row> select_primary_key_equal_fast(const std::string& t, const Condition& c) const;
  std::string primary_key_fast_path_status() const;
  uint64_t update_primary_key_equal_fast(const std::string& t, const Condition& where, const std::vector<Assignment>& assignments);
  uint64_t erase_primary_key_equal_fast(const std::string& t, const Condition& where);
  std::vector<Row> select_index_range(const std::string& t, const Condition& c) const;
  std::vector<Row> select_ordered(const std::string& t, const OrderBy& order) const;
  uint64_t estimated_rows(const std::string& t) const;
  bool optimizer_stats_available(const std::string& t) const;
  std::string optimizer_stats_summary(const std::string& t) const;
  std::string analyze(const std::optional<std::string>& table = std::nullopt);
  bool has_usable_index(const std::string& t, const Condition& c) const;
  bool has_index(const std::string& t, const std::string& column) const;
  const TableSchema& schema(const std::string& t) const;
  bool verify_integrity() const;
  std::string check_database() const;
  std::string check_table(const std::string& table) const;
  std::string check_indexes() const;
  std::string repair_plan() const;
  std::string repair_preflight(const std::optional<std::string>& table = std::nullopt) const;
  std::string repair_execute(const std::optional<std::string>& table = std::nullopt);
  std::string repair_rollback();
  std::string repair_journal_status() const;
  std::string planner_status() const;
  std::string index_advisor(const std::optional<std::string>& table = std::nullopt) const;
  std::string query_status() const;
  std::string query_profile(const std::optional<std::string>& table = std::nullopt) const;
  std::string slow_query_status() const;
  std::string transaction_status() const;
  std::string transaction_preflight() const;
  std::string transaction_journal_status() const;
  std::string transaction_stress_status() const;
  std::string transaction_stress_run(uint64_t iterations);
  std::string recover();
  std::string compact(const std::optional<std::string>& table = std::nullopt);
  std::string compact_plan(const std::optional<std::string>& table = std::nullopt) const;
  std::string compact_preflight(const std::optional<std::string>& table = std::nullopt) const;
  std::string recovery_status() const;
  const WritePipelineStats& last_write_stats() const { return last_write_stats_; }
  const VectorizedScanStats& last_scan_stats() const { return last_scan_stats_; }
  std::string vector_status() const;
  std::string scan_status() const;
  std::string asm_status() const;
  void set_durability_mode(const std::string& mode);
  std::string durability_mode() const { return durability_mode_; }
  void prepare_select(const std::string& name, const SelectStmt& stmt);
  void prepare_insert(const std::string& name, const InsertStmt& stmt);
  void prepare_update(const std::string& name, const UpdateStmt& stmt);
  void prepare_delete(const std::string& name, const DeleteStmt& stmt);
  std::vector<Row> execute_prepared_select(const std::string& name) const;
  std::vector<Row> execute_prepared_select(const std::string& name, const std::vector<Value>& args) const;
  uint64_t execute_prepared_insert(const std::string& name, const std::vector<Value>& args);
  uint64_t execute_prepared_update(const std::string& name, const std::vector<Value>& args);
  uint64_t execute_prepared_delete(const std::string& name, const std::vector<Value>& args);
  bool has_prepared(const std::string& name) const;
  void create_user(const std::string& name, const std::string& password, const std::string& role = "user");
  void create_role(const std::string& role, const std::string& description = "custom");
  void grant_role_to_user(const std::string& user, const std::string& role);
  bool login(const std::string& name, const std::string& password);
  void logout();
  bool authenticated() const { return authenticated_; }
  std::string auth_user() const { return authenticated_user_; }
  std::string auth_status() const;
  std::string auth_users_status() const;
  std::string auth_roles_status() const;
  std::string auth_policy_status() const;
  std::string audit_status() const;
  std::string auth_enforcement_status() const;
  std::string security_status() const;
  std::string server_status() const;
  std::string server_protocol_status() const;
  std::string server_health() const;
  std::string webadmin_databases_json() const;
  std::string webadmin_tables_json(const std::string& database = "main") const;
  std::string webadmin_schema_json(const std::string& table) const;
  std::string webadmin_rows_json(const std::string& table,
                                 uint64_t page = 1,
                                 uint64_t page_size = 25,
                                 const std::string& filter = {},
                                 const std::string& sort = {},
                                 const std::string& dir = "asc") const;
  std::string database_status() const;
  std::string storage_stats() const;
  std::string wal_stats() const;
  std::string query_stats() const;
  std::string backup_stats() const;
  std::string health_check() const;
  void grant_permission(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column = std::nullopt);
  void revoke_permission(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column = std::nullopt);
  std::string permissions_status() const;
  void cache_set(const std::string& key, const Value& value, std::optional<uint64_t> ttl_seconds = std::nullopt);
  std::optional<Value> cache_get(const std::string& key);
  bool cache_del(const std::string& key);
  bool cache_exists(const std::string& key);
  int64_t cache_ttl(const std::string& key);
  bool cache_persist(const std::string& key);
  int64_t cache_incr(const std::string& key, int64_t delta = 1);
  void cache_hash_set(const std::string& key, const std::string& field, const Value& value);
  std::optional<Value> cache_hash_get(const std::string& key, const std::string& field);
  void cache_list_push(const std::string& key, const Value& value);
  std::optional<Value> cache_list_pop(const std::string& key);
  bool cache_set_add(const std::string& key, const Value& value);
  bool cache_set_has(const std::string& key, const Value& value);
  void cache_zadd(const std::string& key, double score, const Value& value);
  std::vector<Value> cache_zrange(const std::string& key, int64_t start, int64_t stop);
  uint64_t cache_stream_add(const std::string& key, const Value& value);
  std::vector<std::pair<uint64_t, Value>> cache_stream_read(const std::string& key);
  void cache_snapshot();
  std::string cache_status();
  std::string cache_profile(const std::string& profile);
  std::string cache_clear();
  std::string worker_status() const;
  std::string compact_background(const std::optional<std::string>& table = std::nullopt);
  std::string checkpoint();
  std::string compact_status() const;
  std::string compact_journal_status() const;
  std::string compact_rollback();
  std::string security_key_status() const;
  std::string security_key_rotate();
  std::string security_crypto_status() const;
  std::string security_verify() const;
  std::string sessions_status() const;
  std::string session_status() const;
  std::string kill_session(uint64_t id);
  std::string migration_create(const std::string& name);
  std::string migration_status() const;
  std::string migration_apply();
  std::string migration_rollback();
  std::string backup_to(const std::string& path) const;
  std::string backup_incremental_to(const std::string& path) const;
  std::string backup_status() const;
  std::string backup_pitr_status() const;
  std::string backup_chain_status() const;
  std::string backup_chain_verify(const std::string& path) const;
  std::string backup_verify(const std::string& path) const;
  std::string restore_verify(const std::string& path) const;
  std::string restore_dry_run(const std::string& path) const;
  std::string restore_plan(const std::string& path) const;
  std::string restore_chain_plan(const std::string& path, const std::string& target_backup_id = {}) const;
  std::string restore_chain_preflight(const std::string& path, const std::string& target_backup_id = {}) const;
  std::string restore_chain_from(const std::string& path, const std::string& target_backup_id = {}) const;
  std::string restore_journal_status() const;
  std::string restore_chain_rollback() const;
  std::string restore_from(const std::string& path) const;
  std::string export_table(const std::string& table, const std::string& path, const std::string& format) const;
  std::string import_table(const std::string& table, const std::string& path, const std::string& format);
  void record_query_timing(uint64_t micros, bool ok, const std::string& source);
  std::string metrics_status() const;
  std::string latency_status() const;
  std::string metrics_reset();
  std::string format_status() const;
  std::string release_gate() const;
  std::string release_report() const;
  std::string hardening_status() const;
  std::string soak_status() const;
  std::string soak_run(uint64_t iterations, uint64_t rows, const std::string& mode);
  std::string regression_status() const;
  std::string regression_gate() const;
  std::string hotpath_status() const;
  std::string storage_cache_status() const;
  std::string wal_status() const;
  std::string commit_status() const;
  std::string wal_replay_status() const;
  std::string wal_archive_status() const;
  std::string wal_replay_verify() const;
  std::string recover_database() const;
  std::string checkpoint_status() const;
  std::string mvcc_status() const;
  std::string benchmark_history_status() const;
  std::string index_status(const std::optional<std::string>& table = std::nullopt) const;
  std::string io_status() const;
  std::string io_mode(const std::string& mode);
  std::string io_benchmark() const;
  std::string tuner_status() const;
  std::string tuner_enable(bool enabled);
  std::string tuner_profile(const std::string& profile);
  std::string replication_status() const;
  std::string replication_follow(const std::string& target);
  std::string replication_promote();
  const std::filesystem::path& root() const { return root_; }
private:
  struct PendingMutation {
    enum class Kind { Insert, Update, Delete };
    Kind kind = Kind::Insert;
    std::string table;
    Row row;
    std::optional<Condition> where;
    std::vector<Assignment> assignments;
  };
  void insert_now(const std::string& t,const Row& r);
  void insert_now_tx(const std::string& t,const Row& r,uint64_t tx_id);
  uint64_t update_now(const std::string& t, const std::optional<Condition>& where, const std::vector<Assignment>& assignments);
  uint64_t update_now_tx(const std::string& t, const std::optional<Condition>& where, const std::vector<Assignment>& assignments,uint64_t tx_id);
  uint64_t update_primary_key_equal_fast_tx(const std::string& t, const Condition& where, const std::vector<Assignment>& assignments, uint64_t tx_id);
  uint64_t erase_now(const std::string& t, const std::optional<Condition>& where);
  uint64_t erase_now_tx(const std::string& t, const std::optional<Condition>& where,uint64_t tx_id);
  uint64_t erase_primary_key_equal_fast_tx(const std::string& t, const Condition& where, uint64_t tx_id);
  std::set<uint64_t> committed_tx_ids() const;
  std::set<uint64_t> visible_tx_ids() const;
  bool has_pending_for_table(const std::string& table) const;
  std::vector<Row> apply_own_write_overlay(const std::string& table, std::vector<Row> rows) const;
  std::set<uint64_t> collect_matching_row_ids(const std::string& table, const std::optional<Condition>& where, const std::set<uint64_t>& visible_tx_ids) const;
  bool staged_write_conflicts(const std::vector<PendingMutation>& staged) const;
  uint64_t gc_candidate_versions() const;
  void invalidate_tx_cache() const;
  void append_tx_journal(const std::string& phase, const std::string& detail) const;
  void require_admin(const std::string& action) const;
  void require_table_access(const std::string& action, const std::string& table) const;
  void require_select_access(const TableSchema& sch) const;
  std::string current_role() const;
  void enforce_unique_live(const TableSchema& sch, const Row& row, const std::vector<uint64_t>& ignore_ids = {}) const;
  void enforce_not_null(const TableSchema& sch, const Row& row) const;
  void enforce_check_constraints(const TableSchema& sch, const Row& row) const;
  void enforce_foreign_keys(const TableSchema& sch, const Row& row) const;
  void enforce_no_foreign_key_dependents(const TableSchema& parent, const Row& row) const;
  void apply_foreign_key_delete_actions(const TableSchema& parent, const Row& row, uint64_t tx_id);
  std::string primary_key_live_map_key(const TableSchema& sch, const Value& value) const;
  void rebuild_primary_key_live_map(const std::string& table) const;
  std::optional<uint64_t> primary_key_live_lookup(const TableSchema& sch, const Value& value) const;
  void primary_key_live_upsert(const TableSchema& sch, const Value& value, uint64_t row_id) const;
  void primary_key_live_erase(const TableSchema& sch, const Value& value) const;
  void primary_key_live_invalidate(const std::string& table = {}) const;
  std::filesystem::path root_;
  Catalog catalog_;
  WriteAheadLog wal_;
  AuditLog audit_;
  Keyring keyring_;
  AuthManager auth_;
  AccessManager access_;
  IndexCatalog indexes_;
  CacheStore cache_;
  BackgroundWorkers workers_;
  mutable SessionRuntime sessions_;
  MetricsRegistry metrics_;
  bool in_transaction_ = false;
  uint64_t next_tx_id_ = 1;
  uint64_t active_tx_id_ = 0;
  MvccSnapshot active_snapshot_{};
  std::vector<PendingMutation> pending_;
  std::unordered_map<std::string, std::vector<PendingMutation>> savepoints_;
  mutable bool committed_cache_valid_ = false;
  mutable std::set<uint64_t> committed_cache_;
  std::set<uint64_t> committed_tx_runtime_;
  WritePipelineStats last_write_stats_{};
  mutable VectorizedScanStats last_scan_stats_{};
  std::string durability_mode_ = "strict";
  bool authenticated_ = false;
  std::string authenticated_user_;
  struct PreparedSelectPlan { SelectStmt stmt; BoundSelect bound; };
  struct PreparedInsertPlan { InsertStmt stmt; };
  struct PreparedUpdatePlan { UpdateStmt stmt; };
  struct PreparedDeletePlan { DeleteStmt stmt; };
  std::unordered_map<std::string, PreparedSelectPlan> prepared_selects_;
  std::unordered_map<std::string, PreparedInsertPlan> prepared_inserts_;
  std::unordered_map<std::string, PreparedUpdatePlan> prepared_updates_;
  std::unordered_map<std::string, PreparedDeletePlan> prepared_deletes_;
  std::unordered_map<std::string, SelectStmt> views_;
  mutable std::mutex primary_key_live_mu_;
  mutable std::unordered_map<std::string, uint64_t> primary_key_live_heads_;
  mutable std::unordered_map<std::string, bool> primary_key_live_built_;
  mutable uint64_t primary_key_live_hits_ = 0;
  mutable uint64_t primary_key_live_misses_ = 0;
  mutable uint64_t primary_key_live_rebuilds_ = 0;
  mutable uint64_t primary_key_live_invalidations_ = 0;
};
}
