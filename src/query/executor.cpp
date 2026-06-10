#include "query/executor.hpp"
#include "query/executor_helpers.hpp"
#include "core/database.hpp"
#include "query/planner.hpp"
#include "query/join_engine.hpp"
#include "query/aggregate_engine.hpp"
#include "runtime/error.hpp"
#include "runtime/tile.hpp"
#include <algorithm>
#include <vector>
#include <chrono>
#include <sstream>
#include <set>
#include <cctype>
#include <cstdlib>

namespace prism {
using namespace query_exec_internal;
QueryResult Executor::execute(const Statement& st){
  if(auto s=dynamic_cast<const BeginStmt*>(&st)){ db_.begin_transaction(s->isolation); return {{}, {}, "transaction started isolation=" + s->isolation}; }
  if(auto s=dynamic_cast<const SavepointStmt*>(&st)){ return {{}, {}, db_.savepoint(s->name)}; }
  if(auto s=dynamic_cast<const RollbackToSavepointStmt*>(&st)){ return {{}, {}, db_.rollback_to_savepoint(s->name)}; }
  if(dynamic_cast<const CommitStmt*>(&st)){ db_.commit_transaction(); return {{}, {}, "transaction committed"}; }
  if(dynamic_cast<const RollbackStmt*>(&st)){ db_.rollback_transaction(); return {{}, {}, "transaction rolled back"}; }
  if(dynamic_cast<const RecoverStmt*>(&st)){ return {{}, {}, db_.recover()}; }
  if(dynamic_cast<const CheckDatabaseStmt*>(&st)){ return {{}, {}, db_.check_database()}; }
  if(auto s=dynamic_cast<const CheckTableStmt*>(&st)){ return {{}, {}, db_.check_table(s->table)}; }
  if(dynamic_cast<const CheckIndexesStmt*>(&st)){ return {{}, {}, db_.check_indexes()}; }
  if(dynamic_cast<const RepairPlanStmt*>(&st)){ return {{}, {}, db_.repair_plan()}; }
  if(auto s=dynamic_cast<const RepairPreflightStmt*>(&st)){ return {{}, {}, db_.repair_preflight(s->table)}; }
  if(auto s=dynamic_cast<const RepairExecuteStmt*>(&st)){ return {{}, {}, db_.repair_execute(s->table)}; }
  if(dynamic_cast<const RepairRollbackStmt*>(&st)){ return {{}, {}, db_.repair_rollback()}; }
  if(dynamic_cast<const RepairJournalStatusStmt*>(&st)){ return {{}, {}, db_.repair_journal_status()}; }
  if(dynamic_cast<const PlannerStatusStmt*>(&st)){ return {{}, {}, db_.planner_status()}; }
  if(auto s=dynamic_cast<const IndexAdvisorStmt*>(&st)){ return {{}, {}, db_.index_advisor(s->table)}; }
  if(dynamic_cast<const QueryStatusStmt*>(&st)){ return {{}, {}, db_.query_status()}; }
  if(auto s=dynamic_cast<const QueryProfileStmt*>(&st)){ return {{}, {}, db_.query_profile(s->table)}; }
  if(dynamic_cast<const QuerySlowStatusStmt*>(&st)){ return {{}, {}, db_.slow_query_status()}; }
  if(dynamic_cast<const TransactionStatusStmt*>(&st)){ return {{}, {}, db_.transaction_status()}; }
  if(dynamic_cast<const TransactionPreflightStmt*>(&st)){ return {{}, {}, db_.transaction_preflight()}; }
  if(dynamic_cast<const TransactionJournalStatusStmt*>(&st)){ return {{}, {}, db_.transaction_journal_status()}; }
  if(dynamic_cast<const TransactionStressStatusStmt*>(&st)){ return {{}, {}, db_.transaction_stress_status()}; }
  if(auto s=dynamic_cast<const TransactionStressRunStmt*>(&st)){ return {{}, {}, db_.transaction_stress_run(s->iterations)}; }
  if(dynamic_cast<const RecoverDatabaseStmt*>(&st)){ return {{}, {}, db_.recover_database()}; }
  if(dynamic_cast<const RecoveryStatusStmt*>(&st)){ return {{}, {}, db_.recovery_status()}; }
  if(dynamic_cast<const MetricsStmt*>(&st)){ return {{}, {}, db_.metrics_status()}; }
  if(dynamic_cast<const MetricsResetStmt*>(&st)){ return {{}, {}, db_.metrics_reset()}; }
  if(dynamic_cast<const DatabaseStatusStmt*>(&st)){ return {{}, {}, db_.database_status()}; }
  if(dynamic_cast<const StorageStatsStmt*>(&st)){ return {{}, {}, db_.storage_stats()}; }
  if(dynamic_cast<const WalStatsStmt*>(&st)){ return {{}, {}, db_.wal_stats()}; }
  if(dynamic_cast<const QueryStatsStmt*>(&st)){ return {{}, {}, db_.query_stats()}; }
  if(dynamic_cast<const BackupStatsStmt*>(&st)){ return {{}, {}, db_.backup_stats()}; }
  if(dynamic_cast<const HealthCheckStmt*>(&st)){ return {{}, {}, db_.health_check()}; }
  if(dynamic_cast<const LatencyStmt*>(&st)){ return {{}, {}, db_.latency_status()}; }
  if(dynamic_cast<const FormatStatusStmt*>(&st)){ return {{}, {}, db_.format_status()}; }
  if(dynamic_cast<const ReleaseGateStmt*>(&st)){ return {{}, {}, db_.release_gate()}; }
  if(dynamic_cast<const ReleaseReportStmt*>(&st)){ return {{}, {}, db_.release_report()}; }
  if(dynamic_cast<const HardeningStatusStmt*>(&st)){ return {{}, {}, db_.hardening_status()}; }
  if(dynamic_cast<const SoakStatusStmt*>(&st)){ return {{}, {}, db_.soak_status()}; }
  if(auto s=dynamic_cast<const SoakRunStmt*>(&st)){ return {{}, {}, db_.soak_run(s->iterations, s->rows, s->mode)}; }
  if(dynamic_cast<const RegressionStatusStmt*>(&st)){ return {{}, {}, db_.regression_status()}; }
  if(dynamic_cast<const RegressionGateStmt*>(&st)){ return {{}, {}, db_.regression_gate()}; }
  if(dynamic_cast<const HotPathStatusStmt*>(&st)){ return {{}, {}, db_.hotpath_status()}; }
  if(dynamic_cast<const StorageCacheStatusStmt*>(&st)){ return {{}, {}, db_.storage_cache_status()}; }
  if(dynamic_cast<const WalStatusStmt*>(&st)){ return {{}, {}, db_.wal_status()}; }
  if(dynamic_cast<const CommitStatusStmt*>(&st)){ return {{}, {}, db_.commit_status()}; }
  if(dynamic_cast<const MvccStatusStmt*>(&st)){ return {{}, {}, db_.mvcc_status()}; }
  if(dynamic_cast<const ReplicationStatusStmt*>(&st)){ return {{}, {}, db_.replication_status()}; }
  if(auto s=dynamic_cast<const ReplicationFollowStmt*>(&st)){ return {{}, {}, db_.replication_follow(s->target)}; }
  if(dynamic_cast<const ReplicationPromoteStmt*>(&st)){ return {{}, {}, db_.replication_promote()}; }
  if(dynamic_cast<const BenchmarkHistoryStmt*>(&st)){ return {{}, {}, db_.benchmark_history_status()}; }
  if(dynamic_cast<const JoinStatusStmt*>(&st)){ return {{}, {}, JoinEngine::status()}; }
  if(auto s=dynamic_cast<const JoinStmt*>(&st)){ return JoinEngine::execute(db_, *s); }
  if(auto s=dynamic_cast<const ExplainJoinStmt*>(&st)){ return JoinEngine::explain(db_, *s->join, s->analyze); }
  if(dynamic_cast<const AggregateStatusStmt*>(&st)){ return {{}, {}, AggregateEngine::status()}; }
  if(auto s=dynamic_cast<const AggregateStmt*>(&st)){ return AggregateEngine::execute(db_, *s); }
  if(auto s=dynamic_cast<const ExplainAggregateStmt*>(&st)){ return AggregateEngine::explain(db_, *s->aggregate, s->analyze); }

  if(dynamic_cast<const SessionsStmt*>(&st)){ return {{}, {}, db_.sessions_status()}; }
  if(dynamic_cast<const SessionStatusStmt*>(&st)){ return {{}, {}, db_.session_status()}; }
  if(auto s=dynamic_cast<const KillSessionStmt*>(&st)){ return {{}, {}, db_.kill_session(s->id)}; }
  if(auto s=dynamic_cast<const MigrationCreateStmt*>(&st)){ return {{}, {}, db_.migration_create(s->name)}; }
  if(dynamic_cast<const MigrationStatusStmt*>(&st)){ return {{}, {}, db_.migration_status()}; }
  if(dynamic_cast<const MigrationApplyStmt*>(&st)){ return {{}, {}, db_.migration_apply()}; }
  if(dynamic_cast<const MigrationRollbackStmt*>(&st)){ return {{}, {}, db_.migration_rollback()}; }
  if(auto s=dynamic_cast<const BackupToStmt*>(&st)){ return {{}, {}, db_.backup_to(s->path)}; }
  if(auto s=dynamic_cast<const BackupIncrementalToStmt*>(&st)){ return {{}, {}, db_.backup_incremental_to(s->path)}; }
  if(dynamic_cast<const BackupStatusStmt*>(&st)){ return {{}, {}, db_.backup_status()}; }
  if(dynamic_cast<const BackupPitrStatusStmt*>(&st)){ return {{}, {}, db_.backup_pitr_status()}; }
  if(dynamic_cast<const BackupChainStatusStmt*>(&st)){ return {{}, {}, db_.backup_chain_status()}; }
  if(auto s=dynamic_cast<const BackupChainVerifyStmt*>(&st)){ return {{}, {}, db_.backup_chain_verify(s->path)}; }
  if(auto s=dynamic_cast<const BackupVerifyStmt*>(&st)){ return {{}, {}, db_.backup_verify(s->path)}; }
  if(auto s=dynamic_cast<const RestoreVerifyStmt*>(&st)){ return {{}, {}, db_.restore_verify(s->path)}; }
  if(auto s=dynamic_cast<const RestoreDryRunStmt*>(&st)){ return {{}, {}, db_.restore_dry_run(s->path)}; }
  if(auto s=dynamic_cast<const RestorePlanStmt*>(&st)){ return {{}, {}, db_.restore_plan(s->path)}; }
  if(auto s=dynamic_cast<const RestoreChainPlanStmt*>(&st)){ return {{}, {}, db_.restore_chain_plan(s->path, s->backup_id.value_or(""))}; }
  if(auto s=dynamic_cast<const RestoreChainPreflightStmt*>(&st)){ return {{}, {}, db_.restore_chain_preflight(s->path, s->backup_id.value_or(""))}; }
  if(auto s=dynamic_cast<const RestoreChainFromStmt*>(&st)){ return {{}, {}, db_.restore_chain_from(s->path, s->backup_id.value_or(""))}; }
  if(dynamic_cast<const RestoreJournalStatusStmt*>(&st)){ return {{}, {}, db_.restore_journal_status()}; }
  if(dynamic_cast<const RestoreChainRollbackStmt*>(&st)){ return {{}, {}, db_.restore_chain_rollback()}; }
  if(auto s=dynamic_cast<const RestoreFromStmt*>(&st)){ return {{}, {}, db_.restore_from(s->path)}; }
  if(auto s=dynamic_cast<const ExportStmt*>(&st)){ return {{}, {}, db_.export_table(s->table, s->path, s->format)}; }
  if(auto s=dynamic_cast<const ImportStmt*>(&st)){ return {{}, {}, db_.import_table(s->table, s->path, s->format)}; }

  if(dynamic_cast<const TileStatusStmt*>(&st)){
    auto stats = TileRuntime::stats();
    QueryResult out;
    out.columns={"field","value"};
    out.rows.push_back({"workers",std::to_string(stats.workers)});
    out.rows.push_back({"scan_threshold",std::to_string(stats.scan_threshold)});
    out.rows.push_back({"emit_threshold",std::to_string(stats.emit_threshold)});
    out.message="tile runtime status";
    return out;
  }
  if(dynamic_cast<const WriteStatusStmt*>(&st)){
    const auto& stats = db_.last_write_stats();
    QueryResult out;
    out.columns={"field","value"};
    out.rows.push_back({"rows",std::to_string(stats.rows)});
    out.rows.push_back({"encoded_bytes",std::to_string(stats.encoded_bytes)});
    out.rows.push_back({"encode_tiles",std::to_string(stats.encode_tiles)});
    out.rows.push_back({"wal_records",std::to_string(stats.wal_records)});
    out.rows.push_back({"table_rows",std::to_string(stats.table_rows)});
    out.rows.push_back({"index_entries",std::to_string(stats.index_entries)});
    out.message="write pipeline status";
    return out;
  }

  if(auto s=dynamic_cast<const CacheSetStmt*>(&st)){ db_.cache_set(s->key, s->value, s->ttl_seconds); return {{}, {}, "cache set " + s->key}; }
  if(auto s=dynamic_cast<const CacheGetStmt*>(&st)){ QueryResult out; out.columns={"key","value"}; if(auto v=db_.cache_get(s->key)) out.rows.push_back({s->key,value_to_string(*v)}); out.message=out.rows.empty()?"cache miss":"cache hit"; return out; }
  if(auto s=dynamic_cast<const CacheDelStmt*>(&st)){ return {{}, {}, db_.cache_del(s->key)?"cache deleted":"cache missing"}; }
  if(auto s=dynamic_cast<const CacheExistsStmt*>(&st)){ QueryResult out; out.columns={"key","exists"}; out.rows.push_back({s->key, db_.cache_exists(s->key)?"true":"false"}); out.message="cache exists"; return out; }
  if(auto s=dynamic_cast<const CacheTtlStmt*>(&st)){ QueryResult out; out.columns={"key","ttl"}; out.rows.push_back({s->key, std::to_string(db_.cache_ttl(s->key))}); out.message="cache ttl"; return out; }
  if(auto s=dynamic_cast<const CachePersistStmt*>(&st)){ return {{}, {}, db_.cache_persist(s->key)?"cache ttl cleared":"cache key missing"}; }
  if(auto s=dynamic_cast<const CacheIncrStmt*>(&st)){ auto value=db_.cache_incr(s->key, s->delta); QueryResult out; out.columns={"key","value"}; out.rows.push_back({s->key,std::to_string(value)}); out.message="cache incremented"; return out; }
  if(auto s=dynamic_cast<const CacheHashSetStmt*>(&st)){ db_.cache_hash_set(s->key, s->field, s->value); return {{}, {}, "cache hash set " + s->key + "." + s->field}; }
  if(auto s=dynamic_cast<const CacheHashGetStmt*>(&st)){ QueryResult out; out.columns={"key","field","value"}; if(auto v=db_.cache_hash_get(s->key, s->field)) out.rows.push_back({s->key,s->field,value_to_string(*v)}); out.message=out.rows.empty()?"cache hash miss":"cache hash hit"; return out; }
  if(auto s=dynamic_cast<const CacheListPushStmt*>(&st)){ db_.cache_list_push(s->key, s->value); return {{}, {}, "cache list pushed"}; }
  if(auto s=dynamic_cast<const CacheListPopStmt*>(&st)){ QueryResult out; out.columns={"key","value"}; if(auto v=db_.cache_list_pop(s->key)) out.rows.push_back({s->key,value_to_string(*v)}); out.message=out.rows.empty()?"cache list empty":"cache list popped"; return out; }
  if(auto s=dynamic_cast<const CacheSetAddStmt*>(&st)){ QueryResult out; out.columns={"key","added"}; out.rows.push_back({s->key, db_.cache_set_add(s->key,s->value)?"true":"false"}); out.message="cache setadd"; return out; }
  if(auto s=dynamic_cast<const CacheSetHasStmt*>(&st)){ QueryResult out; out.columns={"key","has"}; out.rows.push_back({s->key, db_.cache_set_has(s->key,s->value)?"true":"false"}); out.message="cache sethas"; return out; }
  if(auto s=dynamic_cast<const CacheZAddStmt*>(&st)){ db_.cache_zadd(s->key,s->score,s->value); return {{}, {}, "cache zadd"}; }
  if(auto s=dynamic_cast<const CacheZRangeStmt*>(&st)){ QueryResult out; out.columns={"key","value"}; for(auto& v:db_.cache_zrange(s->key,s->start,s->stop)) out.rows.push_back({s->key,value_to_string(v)}); out.message=std::to_string(out.rows.size())+" zset row(s)"; return out; }
  if(auto s=dynamic_cast<const CacheStreamAddStmt*>(&st)){ auto id=db_.cache_stream_add(s->key,s->value); QueryResult out; out.columns={"key","id"}; out.rows.push_back({s->key,std::to_string(id)}); out.message="cache stream add"; return out; }
  if(auto s=dynamic_cast<const CacheStreamReadStmt*>(&st)){ QueryResult out; out.columns={"key","id","value"}; for(auto& e:db_.cache_stream_read(s->key)) out.rows.push_back({s->key,std::to_string(e.first),value_to_string(e.second)}); out.message=std::to_string(out.rows.size())+" stream row(s)"; return out; }
  if(dynamic_cast<const CacheSnapshotStmt*>(&st)){ db_.cache_snapshot(); return {{}, {}, "cache snapshot complete"}; }
  if(dynamic_cast<const CacheStatusStmt*>(&st)){ return {{}, {}, db_.cache_status()}; }
  if(auto s=dynamic_cast<const CacheProfileStmt*>(&st)){ return {{}, {}, db_.cache_profile(s->profile)}; }
  if(dynamic_cast<const CacheClearStmt*>(&st)){ return {{}, {}, db_.cache_clear()}; }
  if(dynamic_cast<const WorkerStatusStmt*>(&st)){ return {{}, {}, db_.worker_status()}; }
  if(dynamic_cast<const VectorStatusStmt*>(&st)){ return {{}, {}, db_.vector_status()}; }
  if(dynamic_cast<const ScanStatusStmt*>(&st)){ return {{}, {}, db_.scan_status()}; }
  if(dynamic_cast<const AsmStatusStmt*>(&st)){ return {{}, {}, db_.asm_status()}; }
  if(dynamic_cast<const IoStatusStmt*>(&st)){ return {{}, {}, db_.io_status()}; }
  if(auto s=dynamic_cast<const IoModeStmt*>(&st)){ return {{}, {}, db_.io_mode(s->mode)}; }
  if(dynamic_cast<const IoBenchmarkStmt*>(&st)){ return {{}, {}, db_.io_benchmark()}; }
  if(auto s=dynamic_cast<const SetDurabilityStmt*>(&st)){ db_.set_durability_mode(s->mode); return {{}, {}, "durability set to "+s->mode}; }
  if(auto s=dynamic_cast<const PrepareStmt*>(&st)){
    if(auto q=dynamic_cast<const SelectStmt*>(s->stmt.get())) { db_.prepare_select(s->name, *q); return {{}, {}, "prepared "+s->name}; }
    if(auto q=dynamic_cast<const InsertStmt*>(s->stmt.get())) { db_.prepare_insert(s->name, *q); return {{}, {}, "prepared insert "+s->name}; }
    if(auto q=dynamic_cast<const UpdateStmt*>(s->stmt.get())) { db_.prepare_update(s->name, *q); return {{}, {}, "prepared update "+s->name}; }
    if(auto q=dynamic_cast<const DeleteStmt*>(s->stmt.get())) { db_.prepare_delete(s->name, *q); return {{}, {}, "prepared delete "+s->name}; }
    throw Error("unsupported prepared statement kind");
  }
  if(auto s=dynamic_cast<const IndexStatusStmt*>(&st)){ return {{}, {}, db_.index_status(s->table)}; }
  if(dynamic_cast<const TunerStatusStmt*>(&st)){ return {{}, {}, db_.tuner_status()}; }
  if(auto s=dynamic_cast<const TunerEnableStmt*>(&st)){ return {{}, {}, db_.tuner_enable(s->enabled)}; }
  if(auto s=dynamic_cast<const TunerProfileStmt*>(&st)){ return {{}, {}, db_.tuner_profile(s->profile)}; }

  if(auto s=dynamic_cast<const ExecuteStmt*>(&st)){
    try {
      auto rows=db_.execute_prepared_select(s->name, s->args);
      QueryResult out;
      out.message=std::to_string(rows.size())+" row(s) from prepared "+s->name;
      if(!rows.empty()) {
        out.columns.reserve(rows[0].values.size());
        for(size_t i=0;i<rows[0].values.size();++i) out.columns.push_back("c"+std::to_string(i));
        out.rows = TileRuntime::map(rows, [](const Row& r){ std::vector<std::string> line; line.reserve(r.values.size()); for(const auto& v:r.values) line.push_back(value_to_string(v)); return line; });
      }
      return out;
    } catch(const Error& e) {
      const std::string msg=e.what();
      if(msg.find("unknown prepared statement:") == std::string::npos) throw;
    }
    try { auto n=db_.execute_prepared_insert(s->name, s->args); return {{}, {}, "prepared insert affected "+std::to_string(n)+" row(s)"}; } catch(const Error& e) { if(std::string(e.what()).find("unknown prepared insert:")==std::string::npos) throw; }
    try { auto n=db_.execute_prepared_update(s->name, s->args); return {{}, {}, "prepared update affected "+std::to_string(n)+" row(s)"}; } catch(const Error& e) { if(std::string(e.what()).find("unknown prepared update:")==std::string::npos) throw; }
    auto n=db_.execute_prepared_delete(s->name, s->args); return {{}, {}, "prepared delete affected "+std::to_string(n)+" row(s)"};
  }
  if(dynamic_cast<const ServerModeStmt*>(&st)){ return {{}, {}, "server mode available: run PRISMDB_ALLOW_PLAINTEXT=1 prismdb-server <data-path> <port> [--serve] for dev plaintext; production policy requires TLS"}; }
  if(dynamic_cast<const ServerStatusStmt*>(&st)){ return {{}, {}, db_.server_status()}; }
  if(dynamic_cast<const ServerProtocolStmt*>(&st)){ return {{}, {}, db_.server_protocol_status()}; }
  if(dynamic_cast<const ServerHealthStmt*>(&st)){ return {{}, {}, db_.server_health()}; }
  if(dynamic_cast<const SecurityStatusStmt*>(&st)){ return {{}, {}, db_.security_status()}; }
  if(dynamic_cast<const SecurityVerifyStmt*>(&st)){ return {{}, {}, db_.security_verify()}; }
  if(dynamic_cast<const SecurityKeyStatusStmt*>(&st)){ return {{}, {}, db_.security_key_status()}; }
  if(dynamic_cast<const SecurityKeyRotateStmt*>(&st)){ return {{}, {}, db_.security_key_rotate()}; }
  if(dynamic_cast<const SecurityCryptoStatusStmt*>(&st)){ return {{}, {}, db_.security_crypto_status()}; }
  if(dynamic_cast<const AuthStatusStmt*>(&st)){ return {{}, {}, db_.auth_status()}; }
  if(dynamic_cast<const AuthUsersStatusStmt*>(&st)){ return {{}, {}, db_.auth_users_status()}; }
  if(dynamic_cast<const AuthRolesStatusStmt*>(&st)){ return {{}, {}, db_.auth_roles_status()}; }
  if(dynamic_cast<const AuthPolicyStatusStmt*>(&st)){ return {{}, {}, db_.auth_policy_status()}; }
  if(dynamic_cast<const AuthEnforcementStatusStmt*>(&st)){ return {{}, {}, db_.auth_enforcement_status()}; }
  if(dynamic_cast<const AuditStatusStmt*>(&st)){ return {{}, {}, db_.audit_status()}; }
  if(auto s=dynamic_cast<const AuthCreateUserStmt*>(&st)){ db_.create_user(s->name, s->password, s->role); return {{}, {}, "created user "+s->name+" role="+s->role}; }
  if(auto s=dynamic_cast<const AuthCreateRoleStmt*>(&st)){ db_.create_role(s->role, s->description); return {{}, {}, "created role "+s->role}; }
  if(auto s=dynamic_cast<const AuthGrantRoleStmt*>(&st)){ db_.grant_role_to_user(s->user, s->role); return {{}, {}, "granted role "+s->role+" to user "+s->user}; }
  if(auto s=dynamic_cast<const AuthLoginStmt*>(&st)){ return {{}, {}, db_.login(s->name, s->password) ? "auth login accepted" : "auth login rejected"}; }
  if(dynamic_cast<const AuthLogoutStmt*>(&st)){ db_.logout(); return {{}, {}, "auth logged out"}; }
  if(auto s=dynamic_cast<const AuthGrantStmt*>(&st)){ db_.grant_permission(s->role, s->action, s->table, s->column); return {{}, {}, "granted "+s->action+" on "+s->table+(s->column?" column "+*s->column:std::string(""))+" to role "+s->role}; }
  if(auto s=dynamic_cast<const AuthRevokeStmt*>(&st)){ db_.revoke_permission(s->role, s->action, s->table, s->column); return {{}, {}, "revoked "+s->action+" on "+s->table+(s->column?" column "+*s->column:std::string(""))+" from role "+s->role}; }
  if(dynamic_cast<const AuthPermissionsStmt*>(&st)){ return {{}, {}, db_.permissions_status()}; }
  if(auto s=dynamic_cast<const AnalyzeStmt*>(&st)){ return {{}, {}, db_.analyze(s->table)}; }
  if(dynamic_cast<const CheckpointStmt*>(&st)){ return {{}, {}, db_.checkpoint()}; }
  if(dynamic_cast<const CheckpointStatusStmt*>(&st)){ return {{}, {}, db_.checkpoint_status()}; }
  if(dynamic_cast<const WalArchiveStatusStmt*>(&st)){ return {{}, {}, db_.wal_archive_status()}; }
  if(dynamic_cast<const WalReplayStatusStmt*>(&st)){ return {{}, {}, db_.wal_replay_status()}; }
  if(dynamic_cast<const WalReplayVerifyStmt*>(&st)){ return {{}, {}, db_.wal_replay_verify()}; }
  if(dynamic_cast<const CompactStatusStmt*>(&st)){ return {{}, {}, db_.compact_status()}; }
  if(dynamic_cast<const CompactJournalStatusStmt*>(&st)){ return {{}, {}, db_.compact_journal_status()}; }
  if(dynamic_cast<const CompactRollbackStmt*>(&st)){ return {{}, {}, db_.compact_rollback()}; }
  if(auto s=dynamic_cast<const CompactPlanStmt*>(&st)){ return {{}, {}, db_.compact_plan(s->table)}; }
  if(auto s=dynamic_cast<const CompactPreflightStmt*>(&st)){ return {{}, {}, db_.compact_preflight(s->table)}; }
  if(auto s=dynamic_cast<const CompactStmt*>(&st)){ return {{}, {}, s->background ? db_.compact_background(s->table) : db_.compact(s->table)}; }
  if(auto s=dynamic_cast<const CreateTableStmt*>(&st)){
    db_.create_table(s->schema); return {{}, {}, "created table "+s->schema.name};
  }
  if(auto s=dynamic_cast<const CreateViewStmt*>(&st)){ return {{}, {}, db_.create_view(s->name, *s->select)}; }
  if(auto s=dynamic_cast<const DropViewStmt*>(&st)){ return {{}, {}, db_.drop_view(s->name)}; }
  if(dynamic_cast<const ViewStatusStmt*>(&st)){ return {{}, {}, db_.view_status()}; }
  if(dynamic_cast<const SqlErrorsStatusStmt*>(&st)){ return {{}, {}, db_.sql_errors_status()}; }
  if(dynamic_cast<const PlanCacheStatusStmt*>(&st)){ return {{}, {}, db_.plan_cache_status()}; }
  if(dynamic_cast<const OptimizerStatsStatusStmt*>(&st)){ return {{}, {}, db_.optimizer_stats_status()}; }
  if(dynamic_cast<const SqlFullGateStmt*>(&st)){ return {{}, {}, db_.sql_full_gate_status()}; }
  if(auto s=dynamic_cast<const CreateIndexStmt*>(&st)){ return {{}, {}, db_.create_index(s->name, s->table, s->column, s->unique)}; }
  if(auto s=dynamic_cast<const DropIndexStmt*>(&st)){ return {{}, {}, db_.drop_index(s->name, s->table, s->column)}; }
  if(auto s=dynamic_cast<const AlterTableAddColumnStmt*>(&st)){ return {{}, {}, db_.alter_table_add_column(s->table, s->column)}; }
  if(auto s=dynamic_cast<const AlterTableRenameColumnStmt*>(&st)){ return {{}, {}, db_.alter_table_rename_column(s->table, s->old_name, s->new_name)}; }
  if(auto s=dynamic_cast<const AlterTableDropColumnStmt*>(&st)){ return {{}, {}, db_.alter_table_drop_column(s->table, s->column)}; }
  if(auto s=dynamic_cast<const AlterTableModifyColumnStmt*>(&st)){ return {{}, {}, db_.alter_table_modify_column(s->table, s->column)}; }
  if(auto s=dynamic_cast<const AlterTableChangeColumnStmt*>(&st)){ return {{}, {}, db_.alter_table_change_column(s->table, s->old_name, s->column)}; }
  if(auto s=dynamic_cast<const AlterTableAddForeignKeyStmt*>(&st)){ return {{}, {}, db_.alter_table_add_foreign_key(s->table, s->column, s->ref_table, s->ref_column, s->on_delete)}; }
  if(auto s=dynamic_cast<const AlterTableDropForeignKeyStmt*>(&st)){ return {{}, {}, db_.alter_table_drop_foreign_key(s->table, s->column, s->ref_table, s->ref_column)}; }
  if(auto s=dynamic_cast<const InsertStmt*>(&st)){
    auto& sch=db_.schema(s->table);
    Row r;
    r.values.resize(sch.columns.size());
    std::vector<unsigned char> seen(sch.columns.size(), 0);
    for (const auto& f : s->fields) {
      auto idx = sch.column_index(f.first);
      if (!idx) throw Error("unknown field: " + f.first);
      r.values[*idx] = f.second;
      seen[*idx] = 1;
    }
    for(size_t i=0;i<sch.columns.size();++i) if(!seen[i]) { if(sch.columns[i].default_value) r.values[i]=*sch.columns[i].default_value; else if(!sch.columns[i].nullable) throw Error("not null constraint violation: "+sch.name+"."+sch.columns[i].name); else throw Error("missing field: "+sch.columns[i].name); }
    db_.insert(s->table,r); return {{}, {}, db_.in_transaction()?"staged insert into "+s->table:"inserted 1 row into "+s->table};
  }

  if(auto s=dynamic_cast<const UpdateStmt*>(&st)){
    auto changed=db_.update(s->table, s->where, s->assignments);
    return {{}, {}, db_.in_transaction()?"staged update in "+s->table:"updated "+std::to_string(changed)+" row(s) in "+s->table};
  }
  if(auto s=dynamic_cast<const DeleteStmt*>(&st)){
    auto changed=db_.erase(s->table, s->where);
    return {{}, {}, db_.in_transaction()?"staged delete from "+s->table:"deleted "+std::to_string(changed)+" row(s) from "+s->table};
  }
  if(auto s=dynamic_cast<const ExplainStmt*>(&st)){
    auto& sch=db_.schema(s->select->table); auto p=Planner::plan_select(sch,*s->select,static_cast<size_t>(db_.estimated_rows(s->select->table)));
    QueryResult out; out.columns={"field","value"};
    out.rows.push_back({"kind",p.kind}); out.rows.push_back({"detail",p.detail}); out.rows.push_back({"access_path",p.access_path});
    out.rows.push_back({"uses_index",p.uses_index?"true":"false"}); out.rows.push_back({"range_scan",p.range_scan?"true":"false"});
    out.rows.push_back({"ordered",p.ordered?"true":"false"}); out.rows.push_back({"parallel_candidate",p.parallel_candidate?"true":"false"});
    out.rows.push_back({"simd_candidate",p.simd_candidate?"true":"false"}); out.rows.push_back({"simd_used",p.simd_used?"true":"false"});
    out.rows.push_back({"estimated_rows",std::to_string(p.estimated_rows)});
    out.rows.push_back({"estimated_cost",std::to_string(p.estimated_cost)});
    out.rows.push_back({"reason",p.reason});
    out.rows.push_back({"selectivity",std::to_string(p.selectivity)});
    out.rows.push_back({"estimated_output_rows",std::to_string(p.estimated_output_rows)});
    out.rows.push_back({"histogram_candidate",p.histogram_candidate?"true":"false"});
    out.rows.push_back({"stats_available",db_.optimizer_stats_available(s->select->table)?"true":"false"});
    out.rows.push_back({"stats_summary",db_.optimizer_stats_summary(s->select->table)});
    std::string alternatives; for(size_t i=0;i<p.alternatives.size();++i){ if(i) alternatives += ","; alternatives += p.alternatives[i]; }
    out.rows.push_back({"alternatives",alternatives.empty()?std::string("none"):alternatives});
    out.rows.push_back({"planner_version","v1.0.0"});
    out.rows.push_back({"planner_phase","join-covering-pushdown-v32"});
    out.rows.push_back({"maintenance_aware","true"});
    out.rows.push_back({"full_scan_cost",std::to_string(p.full_scan_cost)});
    out.rows.push_back({"index_cost",std::to_string(p.index_cost)});
    out.rows.push_back({"sort_cost",std::to_string(p.sort_cost)});
    out.rows.push_back({"plan_confidence",p.plan_confidence});
    out.rows.push_back({"index_advice",p.index_advice});
    out.rows.push_back({"stability_key",p.stability_key});
    append_v098_plan_fields(out, p);
    out.message="query plan"; return out;
  }
  if(auto s=dynamic_cast<const ExplainAnalyzeStmt*>(&st)){
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    auto& sch=db_.schema(s->select->table);
    auto p=Planner::plan_select(sch,*s->select,static_cast<size_t>(db_.estimated_rows(s->select->table)));
    const auto t1 = clock::now();
    std::vector<Row> rows;
    if(!s->select->or_where.empty()) {
      rows=db_.select_all(s->select->table);
    } else if(s->select->where && indexable_condition(*s->select->where) && db_.has_usable_index(s->select->table,*s->select->where)){
      if (s->select->where->op == "==") rows=db_.select_index_equal(s->select->table,*s->select->where);
      else rows=db_.select_index_range(s->select->table,*s->select->where);
    } else if (!s->select->where && s->select->order_by && db_.has_index(s->select->table, s->select->order_by->column)) {
      rows=db_.select_ordered(s->select->table,*s->select->order_by);
    } else if (s->select->where && !indexable_condition(*s->select->where)) {
      rows=db_.select_all(s->select->table);
    } else if (s->select->where) {
      rows=db_.select_scan_where(s->select->table,*s->select->where);
    } else {
      rows=db_.select_all(s->select->table);
    }
    if (!s->select->or_where.empty() || !s->select->extra_where.empty() || (s->select->where && !indexable_condition(*s->select->where)) || (s->select->where && indexable_condition(*s->select->where) && db_.has_usable_index(s->select->table,*s->select->where) && s->select->where->op != "==")) {
      rows = TileRuntime::filter(rows, [&](const Row& r){ return row_matches(sch, r, *s->select); });
    }
    if (s->select->order_by) apply_order(sch, rows, *s->select);
    apply_window(rows, *s->select);
    const auto t2 = clock::now();
    uint64_t emitted_values = 0;
    for(const auto& r : rows) emitted_values += static_cast<uint64_t>(r.values.size());
    const auto t3 = clock::now();
    auto micros=[](auto a, auto b){ return std::chrono::duration_cast<std::chrono::microseconds>(b-a).count(); };
    QueryResult out; out.columns={"field","value"};
    out.rows.push_back({"kind",p.kind});
    out.rows.push_back({"access_path",p.access_path});
    out.rows.push_back({"estimated_rows",std::to_string(p.estimated_rows)});
    out.rows.push_back({"actual_rows",std::to_string(rows.size())});
    out.rows.push_back({"estimated_cost",std::to_string(p.estimated_cost)});
    out.rows.push_back({"uses_index",p.uses_index?"true":"false"});
    out.rows.push_back({"simd_used",db_.last_scan_stats().simd_used?"true":(p.simd_used?"true":"false")});
    out.rows.push_back({"vector_mode",db_.last_scan_stats().mode});
    out.rows.push_back({"planning_us",std::to_string(micros(t0,t1))});
    out.rows.push_back({"execution_us",std::to_string(micros(t1,t2))});
    out.rows.push_back({"emit_accounting_us",std::to_string(micros(t2,t3))});
    out.rows.push_back({"total_us",std::to_string(micros(t0,t3))});
    out.rows.push_back({"emitted_values",std::to_string(emitted_values)});
    out.rows.push_back({"reason",p.reason});
    out.rows.push_back({"selectivity",std::to_string(p.selectivity)});
    out.rows.push_back({"estimated_output_rows",std::to_string(p.estimated_output_rows)});
    out.rows.push_back({"estimated_vs_actual_delta",std::to_string(static_cast<long long>(p.estimated_output_rows) - static_cast<long long>(rows.size()))});
    out.rows.push_back({"histogram_candidate",p.histogram_candidate?"true":"false"});
    out.rows.push_back({"stats_available",db_.optimizer_stats_available(s->select->table)?"true":"false"});
    out.rows.push_back({"stats_summary",db_.optimizer_stats_summary(s->select->table)});
    out.rows.push_back({"planner_version","v1.0.0"});
    out.rows.push_back({"planner_phase","join-covering-pushdown-v32"});
    out.rows.push_back({"maintenance_aware","true"});
    out.rows.push_back({"full_scan_cost",std::to_string(p.full_scan_cost)});
    out.rows.push_back({"index_cost",std::to_string(p.index_cost)});
    out.rows.push_back({"sort_cost",std::to_string(p.sort_cost)});
    out.rows.push_back({"plan_confidence",p.plan_confidence});
    out.rows.push_back({"index_advice",p.index_advice});
    out.rows.push_back({"stability_key",p.stability_key});
    append_v098_plan_fields(out, p);
    out.message="query plan analysis"; return out;
  }
  if(auto set=dynamic_cast<const SetOperationStmt*>(&st)){
    QueryResult left = execute(*set->left);
    QueryResult right = execute(*set->right);
    if(left.columns.size()!=right.columns.size()) throw Error("set operation column count mismatch");
    QueryResult out; out.columns=left.columns;
    std::set<std::vector<std::string>> left_seen;
    for(const auto& row:left.rows){ out.rows.push_back(row); left_seen.insert(row); }
    if(set->op=="union"){
      if(set->all){ out.rows.insert(out.rows.end(), right.rows.begin(), right.rows.end()); }
      else { std::set<std::vector<std::string>> seen(out.rows.begin(), out.rows.end()); for(const auto& row:right.rows) if(seen.insert(row).second) out.rows.push_back(row); }
    } else if(set->op=="intersect"){
      std::set<std::vector<std::string>> right_seen(right.rows.begin(), right.rows.end());
      std::vector<std::vector<std::string>> rows;
      std::set<std::vector<std::string>> emitted;
      for(const auto& row:left.rows) if(right_seen.count(row) && emitted.insert(row).second) rows.push_back(row);
      out.rows=std::move(rows);
    } else if(set->op=="except"){
      std::set<std::vector<std::string>> right_seen(right.rows.begin(), right.rows.end());
      std::vector<std::vector<std::string>> rows;
      std::set<std::vector<std::string>> emitted;
      for(const auto& row:left.rows) if(!right_seen.count(row) && emitted.insert(row).second) rows.push_back(row);
      out.rows=std::move(rows);
    } else throw Error("unknown set operation: "+set->op);
    out.message=std::to_string(out.rows.size())+" row(s) set "+set->op+(set->all?" all":"");
    return out;
  }

  if(auto s=dynamic_cast<const SelectStmt*>(&st)){
    SelectStmt effective = *s;
    if(db_.is_view(s->table)) {
      SelectStmt base = db_.view_select(s->table);
      if(!s->projection.empty()) base.projection = s->projection;
      if(s->where) {
        if(base.where) base.extra_where.push_back(*s->where);
        else base.where = s->where;
      }
      base.extra_where.insert(base.extra_where.end(), s->extra_where.begin(), s->extra_where.end());
      if(!s->or_where.empty()) base.or_where = s->or_where;
      if(s->order_by) base.order_by = s->order_by;
      base.extra_order_by.insert(base.extra_order_by.end(), s->extra_order_by.begin(), s->extra_order_by.end());
      if(s->limit) base.limit = s->limit;
      if(s->offset) base.offset = s->offset;
      if(s->distinct) base.distinct = true;
      effective = std::move(base);
    }
    auto& sch=db_.schema(effective.table);
    std::vector<Row> rows;
    if(!effective.or_where.empty()) {
      rows=db_.select_all(effective.table);
    } else if(effective.where && indexable_condition(*effective.where) && db_.has_usable_index(effective.table,*effective.where)){
      if (effective.where->op == "==") rows=db_.select_index_equal(effective.table,*effective.where);
      else rows=db_.select_index_range(effective.table,*effective.where);
    } else if (!effective.where && effective.order_by && db_.has_index(effective.table, effective.order_by->column)) {
      rows=db_.select_ordered(effective.table,*effective.order_by);
    } else if (effective.where && !indexable_condition(*effective.where)) {
      rows=db_.select_all(effective.table);
    } else if (effective.where) {
      rows=db_.select_scan_where(effective.table,*effective.where);
    } else {
      rows=db_.select_all(effective.table);
    }
    if (!effective.or_where.empty() || !effective.extra_where.empty() || (effective.where && !indexable_condition(*effective.where)) || (effective.where && indexable_condition(*effective.where) && db_.has_usable_index(effective.table,*effective.where) && effective.where->op != "==")) {
      rows = TileRuntime::filter(rows, [&](const Row& r){ return row_matches(sch, r, effective); });
    }
    if (effective.order_by) apply_order(sch, rows, effective);
    apply_window(rows, effective);

    std::vector<size_t> projection_indexes;
    QueryResult out;
    const bool expression_projection = !effective.projection.empty();
    if(effective.projection.empty()) {
      out.columns.reserve(sch.columns.size());
      for(size_t i=0;i<sch.columns.size();++i){ out.columns.push_back(sch.columns[i].name); projection_indexes.push_back(i); }
    } else {
      out.columns = effective.projection_aliases.size()==effective.projection.size() ? effective.projection_aliases : effective.projection;
      projection_indexes.reserve(effective.projection.size());
      for(const auto& col : effective.projection) { auto idx=sch.column_index(col); projection_indexes.push_back(idx ? *idx : static_cast<size_t>(-1)); }
    }
    const bool has_window_projection = expression_projection && std::any_of(effective.projection.begin(), effective.projection.end(), is_window_projection);
    std::vector<std::vector<std::string>> window_columns;
    if(has_window_projection){
      window_columns.reserve(effective.projection.size());
      for(const auto& expr: effective.projection) {
        if(is_window_projection(expr)) window_columns.push_back(compute_window_values(sch, rows, effective, expr));
        else window_columns.push_back({});
      }
    }
    auto emit=[&](const Row& r, std::size_t ordinal){
      std::vector<std::string> line; line.reserve(expression_projection?effective.projection.size():projection_indexes.size());
      if(expression_projection){
        for(std::size_t pi=0; pi<effective.projection.size(); ++pi) {
          const auto& expr = effective.projection[pi];
          if(is_window_projection(expr)) line.push_back(window_columns[pi][ordinal]);
          else line.push_back(value_to_string(eval_projection_value(sch,r,expr)));
        }
      } else { for(auto idx:projection_indexes) line.push_back(value_to_string(r.values[idx])); }
      return line;
    };
    if(has_window_projection){
      out.rows.reserve(rows.size());
      for(std::size_t i=0;i<rows.size();++i) out.rows.push_back(emit(rows[i], i));
    } else {
      auto emit_plain=[&](const Row& r){ return emit(r, 0); };
      out.rows = TileRuntime::map(rows, emit_plain);
    }
    if(effective.distinct){
      std::set<std::vector<std::string>> seen;
      std::vector<std::vector<std::string>> unique_rows;
      unique_rows.reserve(out.rows.size());
      for(auto& row : out.rows) if(seen.insert(row).second) unique_rows.push_back(std::move(row));
      out.rows = std::move(unique_rows);
    }
    out.message=std::to_string(out.rows.size())+" row(s)"; return out;
  }
  throw Error("unknown statement");
}
}
