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
#include <sstream>
#include <fstream>
#include <filesystem>

namespace prism {

void Database::grant_permission(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column) {
  require_admin("grant permission");
  if(table != "*") {
    const auto& sch = catalog_.table(table);
    if(column && !sch.column_index(*column)) throw Error("unknown permission column: " + table + "." + *column);
  }
  access_.grant(role, action, table, column);
  wal_.append_event("auth_grant", role + ":" + action + ":" + table + ":" + (column ? *column : "*"));
  audit_.append("auth_grant", role, action + " " + table + "." + (column ? *column : "*"));
}

void Database::revoke_permission(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column) {
  require_admin("revoke permission");
  access_.revoke(role, action, table, column);
  wal_.append_event("auth_revoke", role + ":" + action + ":" + table + ":" + (column ? *column : "*"));
  audit_.append("auth_revoke", role, action + " " + table + "." + (column ? *column : "*"));
}

std::string Database::permissions_status() const {
  return access_.status();
}

namespace {
static void bind_prepared_condition(Condition& c, const std::vector<Value>& args, std::size_t& next) {
  if (c.placeholder) {
    if (next >= args.size()) throw Error("not enough execute arguments for prepared statement");
    c.value = args[next++];
    c.placeholder = false;
    c.placeholder_index = next - 1;
  }
  for (auto& v : c.values) {
    if (std::holds_alternative<std::monostate>(v)) {
      if (next >= args.size()) throw Error("not enough execute arguments for prepared statement");
      v = args[next++];
    }
  }
}

static SelectStmt bind_prepared_select_args(SelectStmt stmt, const std::vector<Value>& args) {
  std::size_t next = 0;
  if (stmt.where) bind_prepared_condition(*stmt.where, args, next);
  for (auto& c : stmt.extra_where) bind_prepared_condition(c, args, next);
  for (auto& group : stmt.or_where) for (auto& c : group) bind_prepared_condition(c, args, next);
  if (next != args.size()) throw Error("too many execute arguments for prepared statement");
  return stmt;
}

static Value bind_prepared_value(Value v, const std::vector<Value>& args, std::size_t& next) {
  if (std::holds_alternative<std::monostate>(v)) {
    if (next >= args.size()) throw Error("not enough execute arguments for prepared statement");
    return args[next++];
  }
  return v;
}

static InsertStmt bind_prepared_insert_args(InsertStmt stmt, const std::vector<Value>& args) {
  std::size_t next = 0;
  for (auto& f : stmt.fields) f.second = bind_prepared_value(f.second, args, next);
  if (next != args.size()) throw Error("too many execute arguments for prepared statement");
  return stmt;
}

static UpdateStmt bind_prepared_update_args(UpdateStmt stmt, const std::vector<Value>& args) {
  std::size_t next = 0;
  for (auto& a : stmt.assignments) a.value = bind_prepared_value(a.value, args, next);
  if (stmt.where) bind_prepared_condition(*stmt.where, args, next);
  if (next != args.size()) throw Error("too many execute arguments for prepared statement");
  return stmt;
}

static DeleteStmt bind_prepared_delete_args(DeleteStmt stmt, const std::vector<Value>& args) {
  std::size_t next = 0;
  if (stmt.where) bind_prepared_condition(*stmt.where, args, next);
  if (next != args.size()) throw Error("too many execute arguments for prepared statement");
  return stmt;
}
}

std::vector<Row> Database::execute_prepared_select(const std::string& name) const {
  return execute_prepared_select(name, {});
}

std::vector<Row> Database::execute_prepared_select(const std::string& name, const std::vector<Value>& args) const {
  auto it = prepared_selects_.find(name);
  if(it == prepared_selects_.end()) throw Error("unknown prepared statement: " + name);
  const auto& plan = it->second;
  auto s = bind_prepared_select_args(plan.stmt, args);
  const auto& current_schema = catalog_.table(plan.bound.table_id);
  if(current_schema.version != plan.bound.schema_version) throw Error("prepared statement schema version changed: " + name);
  std::vector<Row> rows;
  if(s.where && has_usable_index(s.table,*s.where)){
    if (s.where->op == "==") rows=select_index_equal(s.table,*s.where);
    else rows=select_index_range(s.table,*s.where);
  } else if (!s.where && s.order_by && has_index(s.table, s.order_by->column)) {
    rows=select_ordered(s.table,*s.order_by);
  } else if (s.where) {
    rows=select_scan_where(s.table,*s.where);
  } else {
    rows=select_all(s.table);
  }
  if(s.order_by) {
    const auto& sch = schema(s.table);
    auto idx = sch.column_index(s.order_by->column);
    if(!idx) throw Error("unknown order column: " + s.order_by->column);
    const auto column = *idx;
    const bool desc = s.order_by->descending;
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
      if (compare_values(a.values[column], "==", b.values[column])) return false;
      const bool less = compare_values(a.values[column], "<", b.values[column]);
      return desc ? !less : less;
    });
  }
  if(s.limit && rows.size() > *s.limit) rows.resize(static_cast<std::size_t>(*s.limit));
  return rows;
}

uint64_t Database::execute_prepared_insert(const std::string& name, const std::vector<Value>& args) {
  auto it = prepared_inserts_.find(name);
  if (it == prepared_inserts_.end()) throw Error("unknown prepared insert: " + name);
  auto stmt = bind_prepared_insert_args(it->second.stmt, args);
  const auto& sch=schema(stmt.table);
  Row r; r.values.resize(sch.columns.size());
  std::vector<unsigned char> seen(sch.columns.size(), 0);
  for (const auto& f : stmt.fields) {
    auto idx = sch.column_index(f.first);
    if (!idx) throw Error("unknown field: " + f.first);
    r.values[*idx] = f.second;
    seen[*idx] = 1;
  }
  for(size_t i=0;i<sch.columns.size();++i) if(!seen[i]) { if(sch.columns[i].default_value) r.values[i]=*sch.columns[i].default_value; else if(!sch.columns[i].nullable) throw Error("not null constraint violation: "+sch.name+"."+sch.columns[i].name); else throw Error("missing field: "+sch.columns[i].name); }
  insert(stmt.table, r);
  return 1;
}

uint64_t Database::execute_prepared_update(const std::string& name, const std::vector<Value>& args) {
  auto it = prepared_updates_.find(name);
  if (it == prepared_updates_.end()) throw Error("unknown prepared update: " + name);
  auto stmt = bind_prepared_update_args(it->second.stmt, args);
  return update(stmt.table, stmt.where, stmt.assignments);
}

uint64_t Database::execute_prepared_delete(const std::string& name, const std::vector<Value>& args) {
  auto it = prepared_deletes_.find(name);
  if (it == prepared_deletes_.end()) throw Error("unknown prepared delete: " + name);
  auto stmt = bind_prepared_delete_args(it->second.stmt, args);
  return erase(stmt.table, stmt.where);
}
}


namespace prism {
void Database::cache_set(const std::string& key, const Value& value, std::optional<uint64_t> ttl_seconds) {
  cache_.set(key, value, ttl_seconds);
  wal_.append_event("cache_set", key + ":ttl=" + (ttl_seconds ? std::to_string(*ttl_seconds) : std::string("0")));
  audit_.append("cache_set", key, ttl_seconds ? "ttl=" + std::to_string(*ttl_seconds) : "ttl=none");
}
std::optional<Value> Database::cache_get(const std::string& key) { return cache_.get(key); }
bool Database::cache_del(const std::string& key) { auto ok=cache_.del(key); if(ok){ wal_.append_event("cache_del", key); audit_.append("cache_del", key, "deleted"); } return ok; }
bool Database::cache_exists(const std::string& key) { return cache_.exists(key); }
int64_t Database::cache_ttl(const std::string& key) { return cache_.ttl(key); }
bool Database::cache_persist(const std::string& key) { auto ok=cache_.persist(key); if(ok){ wal_.append_event("cache_persist", key); audit_.append("cache_persist", key, "ttl cleared"); } return ok; }
int64_t Database::cache_incr(const std::string& key, int64_t delta) {
  auto value = cache_.incr(key, delta);
  wal_.append_event("cache_incr", key + ":" + std::to_string(delta));
  audit_.append("cache_incr", key, "value=" + std::to_string(value));
  return value;
}
void Database::cache_hash_set(const std::string& key, const std::string& field, const Value& value) {
  cache_.hash_set(key, field, value);
  wal_.append_event("cache_hash_set", key + ":" + field);
  audit_.append("cache_hash_set", key, field);
}
std::optional<Value> Database::cache_hash_get(const std::string& key, const std::string& field) { return cache_.hash_get(key, field); }
void Database::cache_list_push(const std::string& key, const Value& value){ cache_.list_push(key,value); wal_.append_event("cache_list_push", key); audit_.append("cache_list_push", key, value_to_string(value)); }
std::optional<Value> Database::cache_list_pop(const std::string& key){ auto v=cache_.list_pop(key); if(v){ wal_.append_event("cache_list_pop", key); audit_.append("cache_list_pop", key, value_to_string(*v)); } return v; }
bool Database::cache_set_add(const std::string& key, const Value& value){ auto ok=cache_.set_add(key,value); wal_.append_event("cache_setadd", key); audit_.append("cache_setadd", key, value_to_string(value)); return ok; }
bool Database::cache_set_has(const std::string& key, const Value& value){ return cache_.set_has(key,value); }
void Database::cache_zadd(const std::string& key, double score, const Value& value){ cache_.zadd(key,score,value); wal_.append_event("cache_zadd", key+":"+std::to_string(score)); audit_.append("cache_zadd", key, value_to_string(value)); }
std::vector<Value> Database::cache_zrange(const std::string& key, int64_t start, int64_t stop){ return cache_.zrange(key,start,stop); }
uint64_t Database::cache_stream_add(const std::string& key, const Value& value){ auto id=cache_.stream_add(key,value); wal_.append_event("cache_stream_add", key+":"+std::to_string(id)); audit_.append("cache_stream_add", key, value_to_string(value)); return id; }
std::vector<std::pair<uint64_t, Value>> Database::cache_stream_read(const std::string& key){ return cache_.stream_read(key); }
void Database::cache_snapshot(){ cache_.snapshot(); wal_.append_event("cache_snapshot", "manual"); audit_.append("cache_snapshot", "cache", "manual"); }
std::string Database::cache_status() {
  return CacheManager::status(root_, cache_.status(), TableFile::cache_status(), indexes_.cache_status(), Keyring::runtime_status(), RuntimeTuner::status(root_));
}
std::string Database::cache_profile(const std::string& profile) {
  auto msg = CacheManager::set_profile(root_, profile);
  wal_.append_event("cache_profile", profile);
  audit_.append("cache_profile", "runtime", profile);
  return msg;
}
std::string Database::cache_clear() {
  auto msg = CacheManager::clear(root_);
  wal_.append_event("cache_clear", "requested");
  audit_.append("cache_clear", "runtime", "requested");
  return msg;
}
std::string Database::worker_status() const { return workers_.status(); }
std::string Database::compact_background(const std::optional<std::string>& table) {
  if (in_transaction_) throw Error("cannot schedule compaction while a transaction is active");
  auto root = root_;
  workers_.schedule("compact", [root, table]() {
    Database db(root);
    db.open();
    db.compact(table);
  });
  audit_.append("compact_background", table ? *table : std::string("database"), "scheduled");
  return std::string("background compaction scheduled") + (table ? ": " + *table : ": database");
}
std::string Database::checkpoint(){
  if(in_transaction_) throw Error("cannot checkpoint while a transaction is active");
  std::filesystem::create_directories(root_/"checkpoints");
  const auto summary=wal_.transaction_summary();
  const auto path=root_/"checkpoints"/"latest.chk";
  const auto tmp=root_/"checkpoints"/"latest.chk.tmp";
  auto wal_records = wal_.records().size();
  uint64_t row_versions=0;
  uint64_t tombstones=0;
  for(const auto& [name, sch] : catalog_.tables()) {
    TableFile tfile(root_, name);
    (void)sch;
    row_versions += tfile.row_version_count();
    tombstones += tfile.tombstone_count();
  }
  std::ofstream out(tmp, std::ios::trunc);
  out << "PRISMDB_CHECKPOINT_V4\n";
  out << "epoch=" << std::chrono::steady_clock::now().time_since_epoch().count() << "\n";
  out << "durability=" << durability_mode_ << "\n";
  out << "wal_records=" << wal_records << "\n";
  out << "wal_replay=" << wal_.replay_status().find("wal_verify=true") << "\n";
  out << "mvcc_committed=" << committed_tx_ids().size() << "\n";
  out << "committed=" << summary.committed_tx_ids.size() << "\n";
  out << "interrupted=" << summary.interrupted_commit_intents.size() << "\n";
  out << "tables=" << catalog_.tables().size() << "\n";
  out << "row_versions=" << row_versions << "\n";
  out << "tombstones=" << tombstones << "\n";
  out << "index_rebuild_policy=committed-live-rows\n";
  out << "replay_visibility=mvcc-committed-tx-set\n";
  out << "wal_segments=enabled\n";
  out.close();
  std::filesystem::rename(tmp, path);
  std::ofstream ptr(root_ / "wal" / "checkpoint.ptr", std::ios::trunc);
  if (ptr) {
    ptr << "checkpoint=" << path.string() << "\n";
    ptr << "version=v4\n";
    ptr << "wal_records=" << wal_records << "\n";
    ptr << "committed_tx_ids=" << committed_tx_ids().size() << "\n";
    ptr << "replay_visibility=mvcc-committed-tx-set\n";
  }
  wal_.append_event("checkpoint_v4", path.string());
  audit_.append("checkpoint_v4", "database", path.string());
  return "checkpoint complete: " + path.string() + " version=v4 wal_records=" + std::to_string(wal_records);
}

std::string Database::compact_status() const {
  std::ostringstream out;
  out << "compaction_engine=v0.97\n";
  out << "tables=" << catalog_.tables().size() << "\n";
  out << "compact_plan=available\n";
  out << "compact_preflight=available\n";
  out << "compact_execute=journaled-staged-rollback\n";
  out << "compact_journal=available\n";
  out << "compact_rollback=available\n";
  out << recovery_status();
  return out.str();
}
std::string Database::security_key_status() const { return "key_id=" + keyring_.key_id() + " material=local-dev-cached tde=enabled envelope=v3 batch_crypto=true"; }
std::string Database::security_key_rotate(){
  auto stamp=std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count());
  std::ofstream out(root_/"security"/"key.rotation", std::ios::app);
  out << "rotate\t" << stamp << "\t" << keyring_.key_id() << "\n";
  wal_.append_event("security_key_rotate", stamp);
  audit_.append("security_key_rotate", "keyring", stamp);
  return "key rotation recorded; re-encryption worker pending";
}
std::string Database::vector_status() const {
  return "vector scan status mode=" + last_scan_stats_.mode +
    " rows_seen=" + std::to_string(last_scan_stats_.rows_seen) +
    " numeric_values=" + std::to_string(last_scan_stats_.numeric_values) +
    " matched_rows=" + std::to_string(last_scan_stats_.matched_rows) +
    " vector_chunks=" + std::to_string(last_scan_stats_.vector_chunks) +
    " scalar_tail=" + std::to_string(last_scan_stats_.scalar_tail) +
    " column_decode_batches=" + std::to_string(last_scan_stats_.column_decode_batches) +
    " predicate_batches=" + std::to_string(last_scan_stats_.predicate_batches) +
    " projection_fetch_rows=" + std::to_string(last_scan_stats_.projection_fetch_rows) +
    " result_chunks=" + std::to_string(last_scan_stats_.result_chunks) +
    " match_mask=" + std::string(last_scan_stats_.match_mask_used ? "true" : "false") +
    " numeric_path=" + std::string(last_scan_stats_.numeric_path ? "true" : "false") +
    " simd_used=" + std::string(last_scan_stats_.simd_used ? "true" : "false") +
    " parallel_foundation=true parallel_units=scan,filter,projection,aggregate" +
    " " + simd_status_string();
}

std::string Database::scan_status() const {
  return ScanEngine::status_text(last_scan_stats_);
}


std::string Database::io_status() const { return IoRuntime::status(); }
std::string Database::io_mode(const std::string& mode) {
  auto msg = IoRuntime::set_mode(mode);
  wal_.append_event("io_mode", mode);
  audit_.append("io_mode", "runtime", mode);
  return msg;
}
std::string Database::io_benchmark() const { return IoRuntime::benchmark(root_ / "reports"); }

std::string Database::asm_status() const {
  const auto start = asmopt::read_cycles();
  alignas(64) unsigned char src[128]{};
  alignas(64) unsigned char dst[128]{};
  for (std::size_t i = 0; i < sizeof(src); ++i) src[i] = static_cast<unsigned char>(i);
  asmopt::copy_bytes(dst, src, sizeof(src));
  asmopt::prefetch_read(dst);
  const auto end = asmopt::read_cycles();
  std::ostringstream out;
  out << "assembly optimization status\n";
  out << asmopt::status() << "\n";
  out << simd_status_string() << "\n";
  out << "copy_probe_bytes=128 copy_probe_cycles=" << ((end >= start && start != 0) ? (end - start) : 0) << "\n";
  out << "hot_paths=vectorized_numeric_filters,prefetch_scan_batches,rep_movsb_copy_probe\n";
  out << "fallback=portable_cpp_enabled";
  return out.str();
}

std::string Database::security_crypto_status() const {
  std::ostringstream out;
  out << "security crypto status\n";
  out << CryptoBox::status();
  out << Keyring::runtime_status();
  out << wal_.status();
  return out.str();
}

std::string Database::security_verify() const { return verify_integrity() ? "security verification passed" : "security verification failed"; }
}
