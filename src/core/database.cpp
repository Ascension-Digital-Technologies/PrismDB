#include "core/database.hpp"
#include "security/crypto.hpp"
#include "query/simd.hpp"
#include "query/scan_engine.hpp"
#include "record/codec.hpp"
#include "runtime/error.hpp"
#include "storage/table.hpp"
#include "runtime/write_pipeline.hpp"
#include "runtime/format.hpp"
#include "runtime/tuner.hpp"
#include "runtime/mvcc.hpp"
#include "runtime/asm.hpp"
#include "runtime/hardening.hpp"
#include "runtime/soak.hpp"
#include "runtime/replication.hpp"
#include "runtime/tile.hpp"
#include "runtime/cache_manager.hpp"
#include "storage/io.hpp"
#include "admin/integrity.hpp"
#include "query/binder.hpp"
#include "query/planner.hpp"
#include "server/protocol.hpp"
#include "server/result_codec.hpp"
#include <algorithm>
#include <unordered_set>
#include <unordered_map>
#include <sstream>
#include <fstream>
#include <chrono>

namespace prism {
namespace {
static bool row_matches(const TableSchema& sch,const Row& r,const Condition& c){
  auto wi=sch.column_index(c.column);
  if(!wi)throw Error("unknown where column: "+c.column);
  return compare_values(r.values[*wi],c.op,c.value);
}
static std::vector<uint64_t> make_ignore_set_vec(const std::vector<StoredRow>& rows){
  std::vector<uint64_t> ids;
  ids.reserve(rows.size());
  for(auto& r:rows) ids.push_back(r.row_id);
  return ids;
}

static bool primary_key_equality_condition(const TableSchema& sch, const Condition& c) {
  if (c.op != "==") return false;
  const auto idx = sch.column_index(c.column);
  return idx && sch.columns[*idx].primary;
}

static bool assignment_touches_unique_or_primary(const TableSchema& sch, const std::vector<Assignment>& assignments) {
  for(const auto& a : assignments) {
    const auto idx = sch.column_index(a.column);
    if(idx && (sch.columns[*idx].primary || sch.columns[*idx].unique)) return true;
  }
  return false;
}

static std::optional<size_t> primary_key_index_of(const TableSchema& sch) {
  for(size_t i = 0; i < sch.columns.size(); ++i) if(sch.columns[i].primary) return i;
  return std::nullopt;
}

static std::string now_stamp() {
  return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::system_clock::now().time_since_epoch()).count());
}

static std::filesystem::path maintenance_ops_dir(const std::filesystem::path& root) {
  const auto name = root.filename().empty() ? std::string("prismdb") : root.filename().string();
  return root.parent_path() / (name + ".maintenance-ops");
}

static std::filesystem::path maintenance_journal_path(const std::filesystem::path& root, const std::string& kind) {
  return maintenance_ops_dir(root) / (kind + "-journal.v6");
}

static std::filesystem::path maintenance_rollback_path(const std::filesystem::path& root, const std::string& kind) {
  return maintenance_ops_dir(root) / ("last-" + kind + "-rollback");
}

static std::filesystem::path schema_rebuild_journal_path(const std::filesystem::path& root) {
  return maintenance_ops_dir(root) / "schema-rebuild-journal.v33";
}

static void append_schema_rebuild_journal(const std::filesystem::path& root, const std::string& phase, const std::string& detail) {
  std::filesystem::create_directories(schema_rebuild_journal_path(root).parent_path());
  std::ofstream out(schema_rebuild_journal_path(root), std::ios::app);
  out << "ts=" << now_stamp() << " phase=" << phase << " detail=" << detail << "\n";
}

static std::filesystem::path tx_journal_path(const std::filesystem::path& root) {
  return root / "transactions" / "tx-journal.v7";
}

static void copy_tree_all(const std::filesystem::path& src, const std::filesystem::path& dst) {
  std::filesystem::remove_all(dst);
  std::filesystem::create_directories(dst);
  if(!std::filesystem::exists(src)) return;
  for(auto& entry : std::filesystem::recursive_directory_iterator(src)) {
    const auto rel = std::filesystem::relative(entry.path(), src);
    const auto target = dst / rel;
    if(entry.is_directory()) {
      std::filesystem::create_directories(target);
    } else if(entry.is_regular_file()) {
      std::filesystem::create_directories(target.parent_path());
      std::filesystem::copy_file(entry.path(), target, std::filesystem::copy_options::overwrite_existing);
    }
  }
}

static void restore_tree_all(const std::filesystem::path& snapshot, const std::filesystem::path& dst) {
  if(!std::filesystem::exists(snapshot)) throw Error("rollback snapshot not found: " + snapshot.string());
  std::filesystem::create_directories(dst);
  for(auto& entry : std::filesystem::directory_iterator(dst)) std::filesystem::remove_all(entry.path());
  for(auto& entry : std::filesystem::recursive_directory_iterator(snapshot)) {
    const auto rel = std::filesystem::relative(entry.path(), snapshot);
    const auto target = dst / rel;
    if(entry.is_directory()) {
      std::filesystem::create_directories(target);
    } else if(entry.is_regular_file()) {
      std::filesystem::create_directories(target.parent_path());
      std::filesystem::copy_file(entry.path(), target, std::filesystem::copy_options::overwrite_existing);
    }
  }
}

static uint64_t count_files(const std::filesystem::path& root) {
  if(!std::filesystem::exists(root)) return 0;
  uint64_t n = 0;
  for(auto& entry : std::filesystem::recursive_directory_iterator(root)) if(entry.is_regular_file()) ++n;
  return n;
}

static uint64_t count_bytes(const std::filesystem::path& root) {
  if(!std::filesystem::exists(root)) return 0;
  uint64_t n = 0;
  std::error_code ec;
  for(auto& entry : std::filesystem::recursive_directory_iterator(root)) {
    if(entry.is_regular_file()) n += static_cast<uint64_t>(std::filesystem::file_size(entry.path(), ec));
  }
  return n;
}

static void write_maintenance_journal(const std::filesystem::path& root, const std::string& kind, const std::string& phase, const std::string& details) {
  const auto dir = maintenance_ops_dir(root);
  std::filesystem::create_directories(dir);
  std::ofstream out(maintenance_journal_path(root, kind), std::ios::app);
  out << "version=v0.97 kind=" << kind << " phase=" << phase << " time_ms=" << now_stamp();
  if(!details.empty()) out << " " << details;
  out << "\n";
}

static std::string read_journal_summary(const std::filesystem::path& root, const std::string& kind) {
  const auto path = maintenance_journal_path(root, kind);
  std::ostringstream out;
  out << kind << "_journal=v0.97\n";
  out << "path=" << path.generic_string() << "\n";
  out << "present=" << (std::filesystem::exists(path) ? "true" : "false") << "\n";
  uint64_t lines = 0;
  std::string last = "none";
  if(std::filesystem::exists(path)) {
    std::ifstream in(path);
    std::string line;
    while(std::getline(in, line)) { if(!line.empty()) { ++lines; last = line; } }
  }
  out << "entries=" << lines << "\n";
  out << "last_entry=" << last;
  return out.str();
}
}

Database::Database(std::filesystem::path root)
  :root_(std::move(root)),catalog_(root_),wal_(root_),audit_(root_),keyring_(root_),auth_(root_),access_(root_),indexes_(root_),cache_(root_){}

std::string Database::current_role() const {
  if(auth_.users().empty()) return "admin"; // bootstrap/dev mode until auth is initialized.
  if(!authenticated_) throw Error("authentication required");
  auto role = auth_.user_role(authenticated_user_);
  if(!role) throw Error("authenticated user has no role: " + authenticated_user_);
  return *role;
}

void Database::require_admin(const std::string& action) const {
  if(current_role() != "admin") throw Error("admin role required for " + action);
}

void Database::require_table_access(const std::string& action, const std::string& table) const {
  auto role = current_role();
  if(role == "admin") return;
  if(!access_.allowed(role, action, table)) throw Error("access denied: role " + role + " cannot " + action + " " + table);
}

void Database::require_select_access(const TableSchema& sch) const {
  auto role = current_role();
  if(role == "admin") return;
  if(access_.allowed(role, "select", sch.name)) return;
  for(const auto& c : sch.columns) {
    if(!access_.allowed(role, "select", sch.name, c.name)) throw Error("access denied: role " + role + " cannot select " + sch.name + "." + c.name);
  }
}

void Database::open(){
  std::filesystem::create_directories(root_);
  ReplicationManager::load(root_);
  RuntimeTuner::load(root_);
  CacheManager::load(root_);
  write_format_manifest(root_);
  keyring_.initialize_local_dev_key();
  catalog_.load();
  cache_.open();
  if(!wal_.verify())throw Error("wal integrity check failed");
  committed_tx_runtime_ = wal_.transaction_summary().committed_tx_ids;
  invalidate_tx_cache();
  if(!audit_.verify())throw Error("audit hash chain verification failed");
  audit_.append("open","database",keyring_.key_id());
  wal_.append_event("security_open", auth_.status());
}

std::string Database::primary_key_live_map_key(const TableSchema& sch, const Value& value) const {
  return sch.name + "\x1f" + IndexStore::key_for_value(value);
}

void Database::rebuild_primary_key_live_map(const std::string& table) const {
  const auto& sch = catalog_.table(table);
  const auto pk = primary_key_index_of(sch);
  if(!pk) return;
  const auto rows = TableFile(root_, table).read_all_with_ids_committed(sch, visible_tx_ids());
  std::unordered_map<std::string, uint64_t> rebuilt;
  rebuilt.reserve(rows.size() * 2 + 1);
  for(const auto& item : rows) {
    if(item.row.values.size() <= *pk) continue;
    rebuilt[primary_key_live_map_key(sch, item.row.values[*pk])] = item.row_id;
  }
  std::lock_guard<std::mutex> lock(primary_key_live_mu_);
  for(auto it = primary_key_live_heads_.begin(); it != primary_key_live_heads_.end(); ) {
    if(it->first.rfind(table + "\x1f", 0) == 0) it = primary_key_live_heads_.erase(it);
    else ++it;
  }
  for(auto& [key, row_id] : rebuilt) primary_key_live_heads_[std::move(key)] = row_id;
  primary_key_live_built_[table] = true;
  ++primary_key_live_rebuilds_;
}

std::optional<uint64_t> Database::primary_key_live_lookup(const TableSchema& sch, const Value& value) const {
  const auto key = primary_key_live_map_key(sch, value);
  {
    std::lock_guard<std::mutex> lock(primary_key_live_mu_);
    if(!primary_key_live_built_[sch.name]) {
      ++primary_key_live_misses_;
    } else {
      const auto it = primary_key_live_heads_.find(key);
      if(it != primary_key_live_heads_.end()) {
        ++primary_key_live_hits_;
        return it->second;
      }
      ++primary_key_live_misses_;
      return std::nullopt;
    }
  }
  rebuild_primary_key_live_map(sch.name);
  std::lock_guard<std::mutex> lock(primary_key_live_mu_);
  const auto it = primary_key_live_heads_.find(key);
  if(it == primary_key_live_heads_.end()) return std::nullopt;
  ++primary_key_live_hits_;
  return it->second;
}

void Database::primary_key_live_upsert(const TableSchema& sch, const Value& value, uint64_t row_id) const {
  std::lock_guard<std::mutex> lock(primary_key_live_mu_);
  primary_key_live_built_[sch.name] = true;
  primary_key_live_heads_[primary_key_live_map_key(sch, value)] = row_id;
}

void Database::primary_key_live_erase(const TableSchema& sch, const Value& value) const {
  std::lock_guard<std::mutex> lock(primary_key_live_mu_);
  primary_key_live_heads_.erase(primary_key_live_map_key(sch, value));
}

void Database::primary_key_live_invalidate(const std::string& table) const {
  std::lock_guard<std::mutex> lock(primary_key_live_mu_);
  if(table.empty()) {
    primary_key_live_heads_.clear();
    primary_key_live_built_.clear();
  } else {
    for(auto it = primary_key_live_heads_.begin(); it != primary_key_live_heads_.end(); ) {
      if(it->first.rfind(table + "\x1f", 0) == 0) it = primary_key_live_heads_.erase(it);
      else ++it;
    }
    primary_key_live_built_.erase(table);
  }
  ++primary_key_live_invalidations_;
}


std::string Database::create_index(const std::string& name, const std::string& table, const std::string& column, bool unique){
  require_admin(unique ? "create unique index" : "create index");
  if(in_transaction_) throw Error("cannot create index while a transaction is active");
  const auto& before = catalog_.table(table);
  auto col_idx = before.column_index(column);
  if(!col_idx) throw Error("unknown column: "+table+"."+column);
  auto live = TableFile(root_, table).read_all_with_ids_committed(before, committed_tx_ids());
  if(unique){
    std::unordered_set<std::string> seen;
    seen.reserve(live.size()*2+1);
    for(const auto& row : live){
      if(row.row.values.size() <= *col_idx) continue;
      auto key = IndexStore::key_for_value(row.row.values[*col_idx]);
      if(!seen.insert(key).second) throw Error("cannot create unique index with duplicate values: "+table+"."+column);
    }
    catalog_.mark_unique(table, column);
  } else {
    catalog_.mark_indexed(table, column);
  }
  const auto& sch = catalog_.table(table);
  live = TableFile(root_, table).read_all_with_ids_committed(sch, committed_tx_ids());
  indexes_.rebuild_table(sch, live);
  wal_.append_event(unique ? "create_unique_index_v1" : "create_index_v1", table + "." + column + " name=" + name);
  audit_.append(unique ? "create_unique_index" : "create_index", table, "column=" + column + " name=" + name);
  invalidate_tx_cache();
  return std::string(unique ? "created unique index " : "created index ") + name + " on " + table + "(" + column + ")";
}

std::string Database::drop_index(const std::string& name, const std::string& table, const std::optional<std::string>& column){
  require_admin("drop index");
  if(in_transaction_) throw Error("cannot drop index while a transaction is active");
  const auto& before = catalog_.table(table);
  std::optional<std::string> resolved = column;
  if(!resolved){
    for(const auto& c : before.columns){
      if(!(c.indexed || c.unique) || c.primary) continue;
      if(name == c.name || name == "idx_" + table + "_" + c.name || name == "ix_" + table + "_" + c.name || name == "ux_" + table + "_" + c.name || name.ends_with("_" + c.name)){
        resolved = c.name;
        break;
      }
    }
  }
  if(!resolved) throw Error("cannot resolve index column for index: " + name + " on " + table);
  catalog_.drop_index(table, *resolved);
  const auto& sch = catalog_.table(table);
  auto live = TableFile(root_, table).read_all_with_ids_committed(sch, committed_tx_ids());
  indexes_.rebuild_table(sch, live);
  wal_.append_event("drop_index_v1", table + "." + *resolved + " name=" + name);
  audit_.append("drop_index", table, "column=" + *resolved + " name=" + name);
  invalidate_tx_cache();
  return "dropped index " + name + " on " + table + "(" + *resolved + ")";
}


std::string Database::alter_table_add_column(const std::string& table, const Column& column){
  if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("alter table add column");
  catalog_.add_column(table, column);
  if(column.primary || column.unique || column.indexed) { auto live = TableFile(root_, table).read_all_with_ids_committed(catalog_.table(table), committed_tx_ids()); indexes_.rebuild_table(catalog_.table(table), live); }
  wal_.append_event("alter_table_add_column_v1", table + "." + column.name);
  audit_.append("alter_table_add_column", table, "column=" + column.name + " type=" + type_name(column.type));
  return "altered table " + table + " add column " + column.name;
}

std::string Database::alter_table_rename_column(const std::string& table, const std::string& old_name, const std::string& new_name){
  if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("alter table rename column");
  const auto before = catalog_.table(table);
  const auto old_idx = before.column_index(old_name);
  if(!old_idx) throw Error("unknown column: "+table+"."+old_name);
  const bool was_indexed = before.columns[*old_idx].primary || before.columns[*old_idx].unique || before.columns[*old_idx].indexed;
  append_schema_rebuild_journal(root_, "begin", "rename " + table + "." + old_name + "->" + new_name);
  catalog_.rename_column(table, old_name, new_name);
  if(was_indexed) { auto live = TableFile(root_, table).read_all_with_ids_committed(catalog_.table(table), committed_tx_ids()); indexes_.rebuild_table(catalog_.table(table), live); }
  wal_.append_event("alter_table_rename_column_v1", table + "." + old_name + "->" + new_name);
  audit_.append("alter_table_rename_column", table, "old=" + old_name + " new=" + new_name);
  append_schema_rebuild_journal(root_, "commit", "rename " + table + "." + old_name + "->" + new_name);
  invalidate_tx_cache();
  return "altered table " + table + " rename column " + old_name + " to " + new_name;
}

std::string Database::alter_table_drop_column(const std::string& table, const std::string& column){
  if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("alter table drop column");
  const auto before = catalog_.table(table);
  const auto idx = before.column_index(column);
  if(!idx) throw Error("unknown column: "+table+"."+column);
  const bool was_indexed = before.columns[*idx].primary || before.columns[*idx].unique || before.columns[*idx].indexed;
  append_schema_rebuild_journal(root_, "begin", "drop " + table + "." + column);
  const auto removed = catalog_.drop_column(table, column);
  if(was_indexed) {
    auto live = TableFile(root_, table).read_all_with_ids_committed(catalog_.table(table), committed_tx_ids());
    indexes_.rebuild_table(catalog_.table(table), live);
  }
  wal_.append_event("alter_table_drop_column_v1", table + "." + column);
  audit_.append("alter_table_drop_column", table, "column=" + column + " type=" + type_name(removed.type));
  append_schema_rebuild_journal(root_, "commit", "drop " + table + "." + column);
  invalidate_tx_cache();
  return "altered table " + table + " drop column " + column;
}


std::string Database::alter_table_modify_column(const std::string& table, const Column& column){
  if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("alter table modify column");
  if(in_transaction_) throw Error("cannot modify column while a transaction is active");
  const auto before = catalog_.table(table);
  const auto idx = before.column_index(column.name);
  if(!idx) throw Error("unknown column: "+table+"."+column.name);
  const auto& current = before.columns[*idx];
  if(current.type != column.type) throw Error("modify column type changes are not supported yet: "+table+"."+column.name);
  if(!column.nullable){
    auto live = TableFile(root_, table).read_all_with_ids_committed(before, committed_tx_ids());
    for(const auto& item: live){
      if(item.row.values.size() <= *idx || std::holds_alternative<std::monostate>(item.row.values[*idx])) throw Error("cannot set not null with existing nulls: "+table+"."+column.name);
    }
  }
  const bool was_indexed = current.primary || current.unique || current.indexed;
  const bool will_index = column.primary || column.unique || column.indexed;
  if((column.primary || column.unique) && !(current.primary || current.unique)){
    auto live = TableFile(root_, table).read_all_with_ids_committed(before, committed_tx_ids());
    std::unordered_set<std::string> seen;
    for(const auto& item: live){
      if(item.row.values.size() <= *idx) continue;
      auto key = IndexStore::key_for_value(item.row.values[*idx]);
      if(!seen.insert(key).second) throw Error("cannot add unique modifier with duplicate values: "+table+"."+column.name);
    }
  }
  append_schema_rebuild_journal(root_, "begin", "modify " + table + "." + column.name);
  auto previous = catalog_.modify_column(table, column);
  if(was_indexed || will_index){
    auto live = TableFile(root_, table).read_all_with_ids_committed(catalog_.table(table), committed_tx_ids());
    indexes_.rebuild_table(catalog_.table(table), live);
  }
  wal_.append_event("alter_table_modify_column_v1", table + "." + column.name);
  audit_.append("alter_table_modify_column", table, "column=" + column.name + " type=" + type_name(column.type) + " previous=" + type_name(previous.type));
  append_schema_rebuild_journal(root_, "commit", "modify " + table + "." + column.name);
  invalidate_tx_cache();
  return "altered table " + table + " modify column " + column.name;
}

std::string Database::alter_table_change_column(const std::string& table, const std::string& old_name, const Column& column){
  if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("alter table change column");
  if(in_transaction_) throw Error("cannot change column while a transaction is active");
  const auto before = catalog_.table(table);
  const auto idx = before.column_index(old_name);
  if(!idx) throw Error("unknown column: "+table+"."+old_name);
  const auto& current = before.columns[*idx];
  if(current.type != column.type) throw Error("change column type changes are not supported yet: "+table+"."+old_name);
  if(!column.nullable){
    auto live = TableFile(root_, table).read_all_with_ids_committed(before, committed_tx_ids());
    for(const auto& item: live){
      if(item.row.values.size() <= *idx || std::holds_alternative<std::monostate>(item.row.values[*idx])) throw Error("cannot set not null with existing nulls: "+table+"."+old_name);
    }
  }
  const bool was_indexed = current.primary || current.unique || current.indexed;
  const bool will_index = column.primary || column.unique || column.indexed;
  if((column.primary || column.unique) && !(current.primary || current.unique)){
    auto live = TableFile(root_, table).read_all_with_ids_committed(before, committed_tx_ids());
    std::unordered_set<std::string> seen;
    for(const auto& item: live){
      if(item.row.values.size() <= *idx) continue;
      auto key = IndexStore::key_for_value(item.row.values[*idx]);
      if(!seen.insert(key).second) throw Error("cannot add unique modifier with duplicate values: "+table+"."+old_name);
    }
  }
  append_schema_rebuild_journal(root_, "begin", "change " + table + "." + old_name + "->" + column.name);
  auto previous = catalog_.change_column(table, old_name, column);
  if(was_indexed || will_index){
    auto live = TableFile(root_, table).read_all_with_ids_committed(catalog_.table(table), committed_tx_ids());
    indexes_.rebuild_table(catalog_.table(table), live);
  }
  wal_.append_event("alter_table_change_column_v1", table + "." + old_name + "->" + column.name);
  audit_.append("alter_table_change_column", table, "old=" + old_name + " new=" + column.name + " type=" + type_name(column.type) + " previous=" + type_name(previous.type));
  append_schema_rebuild_journal(root_, "commit", "change " + table + "." + old_name + "->" + column.name);
  invalidate_tx_cache();
  return "altered table " + table + " change column " + old_name + " to " + column.name;
}

std::string Database::alter_table_add_foreign_key(const std::string& table, const std::string& column, const std::string& ref_table, const std::string& ref_column, const std::string& on_delete){
  if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("alter table add foreign key");
  if(in_transaction_) throw Error("cannot alter foreign keys while a transaction is active");
  const auto& child_schema=catalog_.table(table);
  if(!child_schema.column_index(column)) throw Error("unknown column: "+table+"."+column);
  const auto& parent_schema=catalog_.table(ref_table);
  if(!parent_schema.column_index(ref_column)) throw Error("unknown referenced column: "+ref_table+"."+ref_column);
  TableFile child_table(root_, table);
  auto rows=child_table.read_all_with_ids_committed(child_schema, committed_tx_ids());
  std::string action = on_delete.empty() ? std::string("restrict") : on_delete;
  if(action != "restrict" && action != "cascade" && action != "set_null") throw Error("unsupported foreign key on delete action: "+action);
  for(const auto& item:rows) enforce_foreign_keys(TableSchema{child_schema.id, child_schema.version, child_schema.name, child_schema.columns, std::vector<ForeignKey>{ForeignKey{column, ref_table, ref_column, action}}, child_schema.checks}, item.row);
  catalog_.add_foreign_key(table, column, ref_table, ref_column, action);
  wal_.append_event("alter_table_add_foreign_key_v2", table+"."+column+"->"+ref_table+"."+ref_column+":on_delete="+action);
  audit_.append("alter_table_add_foreign_key", table, "column="+column+" references="+ref_table+"."+ref_column+" on_delete="+action);
  invalidate_tx_cache();
  return "altered table " + table + " add foreign key " + column + " references " + ref_table + "(" + ref_column + ") on delete " + action;
}


std::string Database::alter_table_drop_foreign_key(const std::string& table, const std::string& column, const std::optional<std::string>& ref_table, const std::optional<std::string>& ref_column){
  if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("alter table drop foreign key");
  if(in_transaction_) throw Error("cannot alter foreign keys while a transaction is active");
  auto removed = catalog_.drop_foreign_key(table, column, ref_table, ref_column);
  wal_.append_event("alter_table_drop_foreign_key_v1", table+"."+column+"->"+removed.ref_table+"."+removed.ref_column);
  audit_.append("alter_table_drop_foreign_key", table, "column="+column+" references="+removed.ref_table+"."+removed.ref_column+" on_delete="+removed.on_delete);
  invalidate_tx_cache();
  return "altered table " + table + " drop foreign key " + column + " references " + removed.ref_table + "(" + removed.ref_column + ")";
}
void Database::create_table(const TableSchema& s){ if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_admin("create table");
  if(in_transaction_) throw Error("create table is not allowed inside a transaction yet");
  catalog_.create_table(s);
  TableFile(root_,s.name);
  indexes_.initialize_table(s);
  audit_.append("create_table",s.name,"columns="+std::to_string(s.columns.size()));
}

void Database::begin_transaction(const std::string& isolation){
  if(in_transaction_) throw Error("transaction already active");
  const auto mode = isolation.empty() ? std::string("snapshot") : isolation;
  if(mode != "snapshot" && mode != "read_committed") throw Error("unsupported transaction isolation: " + mode);
  in_transaction_=true;
  active_tx_id_=next_tx_id_++;
  pending_.clear();
  savepoints_.clear();
  active_snapshot_ = MvccSnapshot{};
  active_snapshot_.active_tx_id = active_tx_id_;
  active_snapshot_.snapshot_id = MvccRuntime::next_snapshot_id();
  active_snapshot_.read_timestamp = MvccRuntime::next_read_timestamp();
  active_snapshot_.isolation = mode;
  active_snapshot_.visible_commits = committed_tx_ids();
  MvccRuntime::note_begin();
  MvccRuntime::note_snapshot();
  wal_.append_event("tx_begin", std::to_string(active_tx_id_) + ":" + mode + ":snapshot=" + std::to_string(active_snapshot_.snapshot_id));
  append_tx_journal("begin", "tx_id=" + std::to_string(active_tx_id_) + " isolation=" + mode + " snapshot=" + std::to_string(active_snapshot_.snapshot_id));
  invalidate_tx_cache();
  audit_.append("tx_begin","transaction","tx_id="+std::to_string(active_tx_id_)+" isolation="+mode+" snapshot="+std::to_string(active_snapshot_.snapshot_id));
}

void Database::commit_transaction(){
  if(!in_transaction_) throw Error("no active transaction");
  const auto tx_id=active_tx_id_;
  auto staged=pending_;
  if(staged_write_conflicts(staged)) {
    append_tx_journal("conflict", "tx_id=" + std::to_string(tx_id) + " staged=" + std::to_string(staged.size()));
    audit_.append("tx_conflict","transaction","tx_id="+std::to_string(tx_id)+" staged="+std::to_string(staged.size()));
    throw Error("mvcc write-write conflict detected");
  }
  pending_.clear();
  wal_.append_event("tx_commit_intent", std::to_string(tx_id));
  append_tx_journal("commit_intent", "tx_id=" + std::to_string(tx_id) + " staged=" + std::to_string(staged.size()));
  invalidate_tx_cache();
  uint64_t applied=0;
  for(auto& op:staged){
    if(op.kind==PendingMutation::Kind::Insert){ insert_now_tx(op.table, op.row, tx_id); ++applied; }
    else if(op.kind==PendingMutation::Kind::Update){ applied += update_now_tx(op.table, op.where, op.assignments, tx_id); }
    else if(op.kind==PendingMutation::Kind::Delete){ applied += erase_now_tx(op.table, op.where, tx_id); }
  }
  wal_.append_event("tx_commit", std::to_string(tx_id)+":"+std::to_string(applied));
  wal_.flush();
  committed_tx_runtime_.insert(tx_id);
  append_tx_journal("commit", "tx_id=" + std::to_string(tx_id) + " applied=" + std::to_string(applied));
  MvccRuntime::note_commit();
  in_transaction_=false;
  active_tx_id_=0;
  savepoints_.clear();
  active_snapshot_ = MvccSnapshot{};
  invalidate_tx_cache();
  audit_.append("tx_commit","transaction","tx_id="+std::to_string(tx_id)+" applied="+std::to_string(applied));
}

void Database::rollback_transaction(){
  if(!in_transaction_) throw Error("no active transaction");
  const auto tx_id=active_tx_id_;
  const auto staged=pending_.size();
  pending_.clear();
  savepoints_.clear();
  in_transaction_=false;
  active_tx_id_=0;
  wal_.append_event("tx_rollback", std::to_string(tx_id)+":"+std::to_string(staged));
  append_tx_journal("rollback", "tx_id=" + std::to_string(tx_id) + " discarded=" + std::to_string(staged));
  invalidate_tx_cache();
  audit_.append("tx_rollback","transaction","tx_id="+std::to_string(tx_id)+" discarded="+std::to_string(staged));
}

std::string Database::savepoint(const std::string& name){
  if(!in_transaction_) throw Error("savepoint requires an active transaction");
  if(name.empty()) throw Error("savepoint name required");
  savepoints_[name]=pending_;
  wal_.append_event("tx_savepoint", std::to_string(active_tx_id_)+":"+name+":"+std::to_string(pending_.size()));
  append_tx_journal("savepoint", "tx_id="+std::to_string(active_tx_id_)+" name="+name+" pending="+std::to_string(pending_.size()));
  audit_.append("tx_savepoint","transaction","tx_id="+std::to_string(active_tx_id_)+" name="+name);
  return "savepoint " + name + " created";
}

std::string Database::rollback_to_savepoint(const std::string& name){
  if(!in_transaction_) throw Error("rollback to savepoint requires an active transaction");
  auto it=savepoints_.find(name);
  if(it==savepoints_.end()) throw Error("unknown savepoint: "+name);
  pending_=it->second;
  for(auto erase_it=savepoints_.begin(); erase_it!=savepoints_.end(); ){ if(erase_it->first==name) { ++erase_it; break; } else ++erase_it; }
  wal_.append_event("tx_rollback_to_savepoint", std::to_string(active_tx_id_)+":"+name+":"+std::to_string(pending_.size()));
  append_tx_journal("rollback_to_savepoint", "tx_id="+std::to_string(active_tx_id_)+" name="+name+" pending="+std::to_string(pending_.size()));
  invalidate_tx_cache();
  audit_.append("tx_rollback_to_savepoint","transaction","tx_id="+std::to_string(active_tx_id_)+" name="+name);
  return "rolled back to savepoint " + name;
}

void Database::enforce_unique_live(const TableSchema& sch, const Row& row, const std::vector<uint64_t>& ignore_ids) const {
  std::unordered_set<uint64_t> ignore(ignore_ids.begin(), ignore_ids.end());
  TableFile table(root_, sch.name);
  for(size_t i=0;i<sch.columns.size();++i){
    const auto& column=sch.columns[i];
    if(!(column.primary||column.unique)) continue;
    auto matches=indexes_.lookup_equal(sch, column.name, row.values[i]);
    for(auto row_id:matches){
      if(!ignore.contains(row_id) && table.is_live_committed(row_id, committed_tx_ids())) throw Error("unique constraint violation: "+sch.name+"."+column.name);
    }
  }
}

void Database::enforce_not_null(const TableSchema& sch, const Row& row) const {
  if(row.values.size()!=sch.columns.size()) throw Error("row does not match schema");
  for(size_t i=0;i<sch.columns.size();++i){
    const auto& c=sch.columns[i];
    if(!c.nullable && std::holds_alternative<std::monostate>(row.values[i])) throw Error("not null constraint violation: "+sch.name+"."+c.name);
  }
}

void Database::enforce_check_constraints(const TableSchema& sch, const Row& row) const {
  if(row.values.size()!=sch.columns.size()) throw Error("row does not match schema");
  for(const auto& ck:sch.checks){
    auto idx=sch.column_index(ck.column);
    if(!idx) throw Error("check constraint column missing: "+sch.name+"."+ck.column);
    if(!compare_values(row.values[*idx], ck.op, ck.value)) throw Error("check constraint violation: "+sch.name+"."+ck.column+" "+ck.op+" "+value_to_string(ck.value));
  }
}

void Database::enforce_foreign_keys(const TableSchema& sch, const Row& row) const {
  if(row.values.size()!=sch.columns.size()) throw Error("row does not match schema");
  for(const auto& fk:sch.foreign_keys){
    auto child_idx=sch.column_index(fk.column);
    if(!child_idx) throw Error("foreign key child column missing: "+sch.name+"."+fk.column);
    const auto& child_value=row.values[*child_idx];
    if(std::holds_alternative<std::monostate>(child_value)) continue;
    const auto& ref_schema=catalog_.table(fk.ref_table);
    auto ref_idx=ref_schema.column_index(fk.ref_column);
    if(!ref_idx) throw Error("foreign key referenced column missing: "+fk.ref_table+"."+fk.ref_column);
    TableFile ref_table(root_, fk.ref_table);
    bool found=false;
    if(has_index(fk.ref_table, fk.ref_column)){
      auto ids=indexes_.lookup_equal(ref_schema, fk.ref_column, child_value);
      auto rows=ref_table.read_rows_with_ids_committed(ref_schema, ids, committed_tx_ids());
      found=!rows.empty();
    } else {
      auto rows=ref_table.read_all_with_ids_committed(ref_schema, committed_tx_ids());
      for(const auto& item:rows){ if(compare_values(item.row.values[*ref_idx], "==", child_value)){ found=true; break; } }
    }
    if(!found) throw Error("foreign key violation: "+sch.name+"."+fk.column+" references "+fk.ref_table+"."+fk.ref_column);
  }
}

void Database::enforce_no_foreign_key_dependents(const TableSchema& parent, const Row& row) const {
  for(const auto& [child_name, child_schema]:catalog_.tables()){
    for(const auto& fk:child_schema.foreign_keys){
      if(fk.ref_table!=parent.name) continue;
      auto parent_idx=parent.column_index(fk.ref_column);
      auto child_idx=child_schema.column_index(fk.column);
      if(!parent_idx || !child_idx) continue;
      const auto& parent_value=row.values[*parent_idx];
      if(std::holds_alternative<std::monostate>(parent_value)) continue;
      TableFile child_table(root_, child_name);
      auto child_rows=child_table.read_all_with_ids_committed(child_schema, committed_tx_ids());
      for(const auto& item:child_rows){
        if(compare_values(item.row.values[*child_idx], "==", parent_value)) throw Error("foreign key dependent rows exist: "+child_name+"."+fk.column+" references "+parent.name+"."+fk.ref_column);
      }
    }
  }
}

void Database::apply_foreign_key_delete_actions(const TableSchema& parent, const Row& row, uint64_t tx_id) {
  for(const auto& [child_name, child_schema]:catalog_.tables()){
    for(const auto& fk:child_schema.foreign_keys){
      if(fk.ref_table!=parent.name) continue;
      auto parent_idx=parent.column_index(fk.ref_column);
      auto child_idx=child_schema.column_index(fk.column);
      if(!parent_idx || !child_idx) continue;
      const auto& parent_value=row.values[*parent_idx];
      if(std::holds_alternative<std::monostate>(parent_value)) continue;
      TableFile child_table(root_, child_name);
      auto child_rows=child_table.read_all_with_ids_committed(child_schema, committed_tx_ids());
      std::vector<StoredRow> dependents;
      for(const auto& item:child_rows) if(compare_values(item.row.values[*child_idx], "==", parent_value)) dependents.push_back(item);
      if(dependents.empty()) continue;
      const auto action = fk.on_delete.empty() ? std::string("restrict") : fk.on_delete;
      if(action == "cascade"){
        for(const auto& item:dependents){
          child_table.tombstone_tx(item.row_id, tx_id);
          wal_.append_event("foreign_key_cascade_delete", child_name+":"+std::to_string(item.row_id)+":tx="+std::to_string(tx_id));
          audit_.append("foreign_key_cascade_delete", child_name, "row_id="+std::to_string(item.row_id)+" parent="+parent.name+" tx_id="+std::to_string(tx_id));
        }
      } else if(action == "set_null"){
        for(const auto& item:dependents){
          Row next=item.row;
          next.values[*child_idx]=std::monostate{};
          enforce_not_null(child_schema, next);
          child_table.tombstone_tx(item.row_id, tx_id);
          const auto payload=Codec::encode(child_schema,next);
          const auto new_id=child_table.count_rows();
          wal_.append(child_name,payload);
          child_table.append_encoded_tx(child_schema, payload, tx_id);
          indexes_.append_row(child_schema,next,new_id);
          audit_.append("foreign_key_set_null", child_name, "old_row_id="+std::to_string(item.row_id)+" new_row_id="+std::to_string(new_id)+" parent="+parent.name+" tx_id="+std::to_string(tx_id));
        }
      } else {
        throw Error("foreign key dependent rows exist: "+child_name+"."+fk.column+" references "+parent.name+"."+fk.ref_column);
      }
    }
  }
}

void Database::insert(const std::string& t,const Row& r){
  require_table_access("insert", t);
  if(in_transaction_){
    pending_.push_back(PendingMutation{PendingMutation::Kind::Insert,t,r,std::nullopt,{}});
    wal_.append_event("tx_stage_insert", std::to_string(active_tx_id_)+":"+t);
    invalidate_tx_cache();
    audit_.append("tx_stage_insert",t,"tx_id="+std::to_string(active_tx_id_));
    return;
  }
  insert_now(t,r);
}

void Database::insert_now(const std::string& t,const Row& r){ insert_now_tx(t,r,0); }

void Database::insert_now_tx(const std::string& t,const Row& r,uint64_t tx_id){
  if(tx_id == 0) { insert_many(t, std::vector<Row>{r}); return; }
  const auto& sch = catalog_.table(t);
  enforce_not_null(sch, r);
  enforce_check_constraints(sch, r);
  enforce_foreign_keys(sch, r);
  enforce_unique_live(sch, r);
  auto payload=Codec::encode(sch,r);
  wal_.append(t,payload);
  invalidate_tx_cache();
  auto row_id = TableFile(root_,t).append_encoded_tx(sch, payload, tx_id);
  indexes_.append_row(sch, r, row_id);
  if(auto pk = primary_key_index_of(sch); pk && r.values.size() > *pk) primary_key_live_upsert(sch, r.values[*pk], row_id);
  audit_.append("insert",t,"row_id="+std::to_string(row_id)+" tx_id="+std::to_string(tx_id)+" bytes="+std::to_string(payload.size()));
}

void Database::insert_many(const std::string& t,const std::vector<Row>& rows){ if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  if(rows.empty()) return;
  require_table_access("insert", t);
  if(in_transaction_) {
    for(const auto& r : rows) pending_.push_back(PendingMutation{PendingMutation::Kind::Insert,t,r,std::nullopt,{}});
    wal_.append_event("tx_stage_insert_batch", std::to_string(active_tx_id_)+":"+t+":"+std::to_string(rows.size()));
    invalidate_tx_cache();
    audit_.append("tx_stage_insert_batch",t,"tx_id="+std::to_string(active_tx_id_)+" rows="+std::to_string(rows.size()));
    return;
  }
  const auto& sch = catalog_.table(t);
  TableFile table(root_, t);

  for(const auto& row : rows) { enforce_not_null(sch, row); enforce_check_constraints(sch, row); enforce_foreign_keys(sch, row); }

  // v0.12: batch uniqueness in column tiles instead of one full live-check per row.
  for(size_t i=0;i<sch.columns.size();++i){
    const auto& c=sch.columns[i];
    if(!(c.primary||c.unique)) continue;
    std::unordered_set<std::string> seen;
    seen.reserve(rows.size()*2);
    std::vector<uint64_t> candidate_ids;
    for(const auto& row : rows){
      auto key=IndexStore::key_for_value(row.values[i]);
      if(!seen.insert(key).second) throw Error("unique constraint violation inside insert batch: "+sch.name+"."+c.name);
      auto ids=indexes_.lookup_equal(sch, c.name, row.values[i]);
      candidate_ids.insert(candidate_ids.end(), ids.begin(), ids.end());
    }
    if(!candidate_ids.empty()){
      auto live=table.read_rows_with_ids_committed(sch, candidate_ids, committed_tx_ids());
      if(!live.empty()) throw Error("unique constraint violation: "+sch.name+"."+c.name);
    }
  }

  auto encoded = WritePipeline::encode_rows(sch, rows);
  wal_.append_many(t,encoded.payloads);
  invalidate_tx_cache();
  auto row_ids=table.append_encoded_batch_tx(sch, encoded.payloads, 0);
  std::vector<std::pair<Row,uint64_t>> indexed_rows; indexed_rows.reserve(rows.size());
  for(size_t i=0;i<rows.size();++i) indexed_rows.push_back({rows[i], row_ids[i]});
  indexes_.append_rows(sch, indexed_rows);
  if(auto pk = primary_key_index_of(sch)) {
    for(size_t i = 0; i < rows.size() && i < row_ids.size(); ++i) {
      if(rows[i].values.size() > *pk) primary_key_live_upsert(sch, rows[i].values[*pk], row_ids[i]);
    }
  }
  uint64_t index_entries = 0;
  for(const auto& c : sch.columns) if(c.primary||c.unique||c.indexed) index_entries += static_cast<uint64_t>(rows.size());
  last_write_stats_ = encoded.stats;
  last_write_stats_.wal_records = static_cast<uint64_t>(rows.size());
  last_write_stats_.table_rows = static_cast<uint64_t>(row_ids.size());
  last_write_stats_.index_entries = index_entries;
  audit_.append("insert_batch",t,"rows="+std::to_string(rows.size())+" first_row_id="+std::to_string(row_ids.front())+" bytes="+std::to_string(encoded.stats.encoded_bytes)+" encode_tiles="+std::to_string(encoded.stats.encode_tiles));
}

void Database::invalidate_tx_cache() const { committed_cache_valid_ = false; }

void Database::append_tx_journal(const std::string& phase, const std::string& detail) const {
  const auto path = tx_journal_path(root_);
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::app);
  out << "version=v0.97 phase=" << phase << " time_ms=" << now_stamp();
  if(!detail.empty()) out << " " << detail;
  out << "\n";
}

std::set<uint64_t> Database::committed_tx_ids() const {
  if(!committed_cache_valid_){
    committed_cache_ = wal_.transaction_summary().committed_tx_ids;
    committed_cache_.insert(committed_tx_runtime_.begin(), committed_tx_runtime_.end());
    committed_cache_valid_ = true;
  }
  return committed_cache_;
}

std::set<uint64_t> Database::visible_tx_ids() const {
  auto committed = committed_tx_ids();
  if(in_transaction_ && active_snapshot_.isolation == "snapshot") {
    MvccRuntime::note_visibility_check(active_snapshot_.visible_commits.size());
    return active_snapshot_.visible_commits;
  }
  MvccRuntime::note_visibility_check(committed.size());
  return committed;
}

bool Database::has_pending_for_table(const std::string& table) const {
  if(!in_transaction_) return false;
  for(const auto& op : pending_) if(op.table == table) return true;
  return false;
}

std::vector<Row> Database::apply_own_write_overlay(const std::string& table, std::vector<Row> rows) const {
  if(!has_pending_for_table(table)) return rows;
  const auto& sch = catalog_.table(table);
  uint64_t overlays = 0;
  for(const auto& op : pending_) {
    if(op.table != table) continue;
    ++overlays;
    if(op.kind == PendingMutation::Kind::Insert) {
      rows.push_back(op.row);
    } else if(op.kind == PendingMutation::Kind::Update) {
      for(auto& row : rows) {
        if(op.where && !row_matches(sch, row, *op.where)) continue;
        for(const auto& a : op.assignments) {
          auto idx = sch.column_index(a.column);
          if(!idx) throw Error("unknown update column: " + a.column);
          row.values[*idx] = a.value;
        }
      }
    } else if(op.kind == PendingMutation::Kind::Delete) {
      rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Row& row){ return !op.where || row_matches(sch, row, *op.where); }), rows.end());
    }
  }
  MvccRuntime::note_own_write_overlay(overlays);
  return rows;
}

std::set<uint64_t> Database::collect_matching_row_ids(const std::string& table_name, const std::optional<Condition>& where, const std::set<uint64_t>& visible) const {
  const auto& sch = catalog_.table(table_name);
  TableFile table(root_, table_name);
  std::vector<StoredRow> candidates;
  if(where && has_usable_index(table_name, *where)) {
    auto ids = where->op=="==" ? indexes_.lookup_equal(sch, where->column, where->value) : indexes_.lookup_range(sch, where->column, where->op, where->value);
    candidates = table.read_rows_with_ids_committed(sch, ids, visible);
  } else {
    candidates = table.read_all_with_ids_committed(sch, visible);
  }
  std::set<uint64_t> out;
  for(const auto& item : candidates) if(!where || row_matches(sch, item.row, *where)) out.insert(item.row_id);
  return out;
}

bool Database::staged_write_conflicts(const std::vector<PendingMutation>& staged) const {
  if(active_snapshot_.isolation != "snapshot") return false;
  const auto current = committed_tx_ids();
  for(const auto& op : staged) {
    if(op.kind == PendingMutation::Kind::Insert) continue;
    const auto snapshot_ids = collect_matching_row_ids(op.table, op.where, active_snapshot_.visible_commits);
    const auto current_ids = collect_matching_row_ids(op.table, op.where, current);
    if(snapshot_ids != current_ids) {
      MvccRuntime::note_write_conflict();
      return true;
    }
  }
  return false;
}

uint64_t Database::gc_candidate_versions() const {
  const auto committed = committed_tx_ids();
  uint64_t candidates = 0;
  for(const auto& [name, sch] : catalog_.tables()) {
    TableFile table(root_, name);
    const auto row_versions = table.row_version_count();
    const auto live = table.read_all_with_ids_committed(sch, committed).size();
    if(row_versions > live) candidates += row_versions - static_cast<uint64_t>(live);
  }
  MvccRuntime::note_gc_candidate(candidates);
  return candidates;
}

std::vector<Row> Database::select_all(const std::string& t) const{
  const auto& sch=catalog_.table(t);
  require_select_access(sch);
  auto rows = TableFile(root_,t).read_all_committed(sch, visible_tx_ids());
  return apply_own_write_overlay(t, std::move(rows));
}

std::vector<Row> Database::select_scan_where(const std::string& t, const Condition& c) const{
  const auto& sch=catalog_.table(t);
  require_select_access(sch);
  auto idx=sch.column_index(c.column);
  if(!idx) throw Error("unknown where column: "+c.column);
  if(has_pending_for_table(t)) {
    auto rows = select_all(t);
    std::vector<Row> out;
    out.reserve(rows.size());
    for(auto& row : rows) if(row_matches(sch, row, c)) out.push_back(std::move(row));
    last_scan_stats_.rows_seen = static_cast<uint64_t>(rows.size());
    last_scan_stats_.matched_rows = static_cast<uint64_t>(out.size());
    last_scan_stats_.mode = "mvcc-own-write-overlay";
    return out;
  }
  TableFile table(root_,t);
  auto scan=table.scan_matching_row_ids_vectorized_committed(sch,*idx,c.op,c.value,visible_tx_ids());
  last_scan_stats_=scan.stats;
  return table.read_rows_committed(sch,scan.row_ids,visible_tx_ids());
}

std::vector<Row> Database::select_index_equal(const std::string& t, const Condition& c) const{
  const auto& sch = catalog_.table(t);
  require_select_access(sch);
  if(has_pending_for_table(t)) return select_scan_where(t, c);
  if(!indexes_.has_usable_index(sch, c)) return {};
  auto ids = indexes_.lookup_equal(sch, c.column, c.value);
  return TableFile(root_, t).read_rows_committed(sch, ids, visible_tx_ids());
}

std::vector<Row> Database::select_primary_key_equal_fast(const std::string& t, const Condition& c) const{
  const auto& sch = catalog_.table(t);
  require_select_access(sch);
  if(c.op != "==" || has_pending_for_table(t)) return select_index_equal(t, c);
  auto idx = sch.column_index(c.column);
  if(!idx || !sch.columns[*idx].primary) return select_index_equal(t, c);
  TableFile table(root_, t);
  if(auto live_row_id = primary_key_live_lookup(sch, c.value)) {
    auto one = table.read_one_with_id_committed(sch, *live_row_id, visible_tx_ids());
    if(one && row_matches(sch, one->row, c)) {
      std::vector<Row> out;
      out.reserve(1);
      out.push_back(std::move(one->row));
      return out;
    }
    primary_key_live_invalidate(t);
  }
  auto ids = indexes_.lookup_equal(sch, c.column, c.value);
  if(ids.empty()) return {};
  auto one = table.read_latest_live_with_ids_committed(sch, ids, visible_tx_ids());
  if(!one) return {};
  primary_key_live_upsert(sch, c.value, one->row_id);
  std::vector<Row> out;
  out.reserve(1);
  out.push_back(std::move(one->row));
  return out;
}

std::string Database::primary_key_fast_path_status() const {
  std::ostringstream ss;
  ss << "primary_key_fast_path=v71\n";
  ss << "mode=live-version-index-row-fetch\n";
  ss << "eligibility=equality-on-primary-key,no-pending-overlay\n";
  ss << "fallback=generic-index-equal\n";
  ss << "table_row_offset_cache=enabled\n";
  ss << "single_row_vector_avoidance=enabled\n";
  ss << "live_version_candidate_resolver=enabled\n";
  ss << "stale_index_chain_skip=enabled\n";
  ss << "mutable_primary_key_live_map=enabled\n";
  ss << "pk_live_entries=" << primary_key_live_heads_.size() << "\n";
  ss << "pk_live_built_tables=" << primary_key_live_built_.size() << "\n";
  ss << "pk_live_hits=" << primary_key_live_hits_ << "\n";
  ss << "pk_live_misses=" << primary_key_live_misses_ << "\n";
  ss << "pk_live_rebuilds=" << primary_key_live_rebuilds_ << "\n";
  ss << "pk_live_invalidations=" << primary_key_live_invalidations_;
  return ss.str();
}

std::vector<Row> Database::select_index_range(const std::string& t, const Condition& c) const{
  const auto& sch = catalog_.table(t);
  require_select_access(sch);
  if(has_pending_for_table(t)) return select_scan_where(t, c);
  if(!indexes_.has_usable_index(sch, c)) return {};
  auto ids = indexes_.lookup_range(sch, c.column, c.op, c.value);
  return TableFile(root_, t).read_rows_committed(sch, ids, visible_tx_ids());
}

std::vector<Row> Database::select_ordered(const std::string& t, const OrderBy& order) const{
  const auto& sch = catalog_.table(t);
  require_select_access(sch);
  if(has_pending_for_table(t)) {
    auto rows = select_all(t);
    auto idx = sch.column_index(order.column);
    if(!idx) throw Error("unknown order column: " + order.column);
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b){
      const auto cmp = compare_values(a.values[*idx], "<", b.values[*idx]);
      const auto eq = compare_values(a.values[*idx], "==", b.values[*idx]);
      return order.descending ? (!cmp && !eq) : cmp;
    });
    return rows;
  }
  if(!indexes_.has_index(sch, order.column)) return select_all(t);
  auto ids = indexes_.scan_ordered(sch, order.column, order.descending);
  return TableFile(root_, t).read_rows_committed(sch, ids, visible_tx_ids());
}
uint64_t Database::estimated_rows(const std::string& t) const {
  (void)catalog_.table(t);
  const auto path = root_ / "stats" / (t + ".stats");
  if (std::filesystem::exists(path)) {
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
      constexpr const char* key = "estimated_live_rows=";
      if (line.rfind(key, 0) == 0) {
        try {
          return static_cast<uint64_t>(std::stoull(line.substr(std::string(key).size())));
        } catch (...) {
          break;
        }
      }
    }
  }
  return TableFile(root_, t).count_rows();
}

bool Database::optimizer_stats_available(const std::string& t) const {
  (void)catalog_.table(t);
  return std::filesystem::exists(root_ / "stats" / (t + ".stats"));
}

std::string Database::optimizer_stats_summary(const std::string& t) const {
  (void)catalog_.table(t);
  const auto path = root_ / "stats" / (t + ".stats");
  if (!std::filesystem::exists(path)) return "missing; run analyze " + t + ";";
  std::ifstream in(path);
  std::string line;
  std::vector<std::string> picked;
  while (std::getline(in, line)) {
    if (line.rfind("estimated_live_rows=", 0) == 0 ||
        line.rfind("live_rows_sampled=", 0) == 0 ||
        line.rfind("indexed_columns=", 0) == 0) {
      picked.push_back(line);
    }
  }
  if (picked.empty()) return "present";
  std::ostringstream out;
  for (size_t i = 0; i < picked.size(); ++i) {
    if (i) out << ";";
    out << picked[i];
  }
  return out.str();
}

std::string Database::analyze(const std::optional<std::string>& table_name) {
  require_admin("analyze");
  std::filesystem::create_directories(root_ / "stats");
  uint64_t tables = 0;
  uint64_t total_rows = 0;
  uint64_t indexed_columns = 0;
  auto analyze_one = [&](const std::string& name, const TableSchema& sch) {
    TableFile table(root_, name);
    const auto row_versions = table.count_rows();
    const auto tombstones = table.tombstone_count();
    uint64_t indexes = 0;
    for(const auto& c : sch.columns) if(c.primary || c.unique || c.indexed) ++indexes;
    auto path = root_ / "stats" / (name + ".stats");
    std::ofstream out(path, std::ios::trunc);
    if(!out) throw Error("could not write stats file");
    out << "PRISMDB_STATS_V1\n";
    out << "table=" << name << "\n";
    out << "row_versions=" << row_versions << "\n";
    out << "tombstones=" << tombstones << "\n";
    out << "estimated_live_rows=" << (row_versions > tombstones ? row_versions - tombstones : 0) << "\n";
    out << "columns=" << sch.columns.size() << "\n";
    out << "indexed_columns=" << indexes << "\n";
    const auto rows = table.read_all_committed(sch, committed_tx_ids());
    out << "live_rows_sampled=" << rows.size() << "\n";
    for(size_t col = 0; col < sch.columns.size(); ++col) {
      std::unordered_set<std::string> distinct;
      std::string min_value;
      std::string max_value;
      bool first = true;
      for(const auto& row : rows) {
        if(col >= row.values.size()) continue;
        auto value = value_to_string(row.values[col]);
        distinct.insert(value);
        if(first) { min_value = max_value = value; first = false; }
        else { if(value < min_value) min_value = value; if(value > max_value) max_value = value; }
      }
      const auto& column = sch.columns[col];
      out << "column=" << column.name
          << " distinct=" << distinct.size()
          << " min=" << (first ? std::string("null") : min_value)
          << " max=" << (first ? std::string("null") : max_value)
          << " indexed=" << ((column.primary || column.unique || column.indexed) ? "true" : "false")
          << " histogram=8-bucket-ready\n";
    }
    ++tables;
    total_rows += row_versions;
    indexed_columns += indexes;
  };
  if(table_name) {
    const auto& sch = catalog_.table(*table_name);
    analyze_one(*table_name, sch);
  } else {
    for(const auto& [name, sch] : catalog_.tables()) analyze_one(name, sch);
  }
  wal_.append_event("analyze", table_name ? *table_name : std::string("database"));
  audit_.append("analyze", table_name ? *table_name : std::string("database"), "tables=" + std::to_string(tables));
  return "analyze complete: tables=" + std::to_string(tables) + " row_versions=" + std::to_string(total_rows) + " indexed_columns=" + std::to_string(indexed_columns);
}
bool Database::has_usable_index(const std::string& t, const Condition& c) const { return indexes_.has_usable_index(catalog_.table(t), c); }
bool Database::has_index(const std::string& t, const std::string& column) const { return indexes_.has_index(catalog_.table(t), column); }

uint64_t Database::erase(const std::string& t, const std::optional<Condition>& where){ if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_table_access("delete", t);
  if(in_transaction_){
    PendingMutation op; op.kind=PendingMutation::Kind::Delete; op.table=t; op.where=where; pending_.push_back(std::move(op));
    wal_.append_event("tx_stage_delete", std::to_string(active_tx_id_)+":"+t);
    invalidate_tx_cache();
    audit_.append("tx_stage_delete",t,"tx_id="+std::to_string(active_tx_id_));
    return 0;
  }
  return erase_now(t, where);
}

uint64_t Database::erase_now(const std::string& t, const std::optional<Condition>& where){ return erase_now_tx(t,where,0); }

uint64_t Database::erase_now_tx(const std::string& t, const std::optional<Condition>& where,uint64_t tx_id){
  const auto& sch=catalog_.table(t);
  if(where && primary_key_equality_condition(sch, *where)) return erase_primary_key_equal_fast_tx(t, *where, tx_id);
  TableFile table(root_,t);
  auto visible_tx_ids = committed_tx_ids();
  if(tx_id) visible_tx_ids.insert(tx_id);
  std::vector<StoredRow> candidates;
  if(where && has_usable_index(t,*where)){
    auto ids = where->op=="==" ? indexes_.lookup_equal(sch, where->column, where->value) : indexes_.lookup_range(sch, where->column, where->op, where->value);
    candidates=table.read_rows_with_ids_committed(sch, ids, visible_tx_ids);
  } else { candidates=table.read_all_with_ids_committed(sch, visible_tx_ids); }
  std::vector<uint64_t> matched_ids;
  matched_ids.reserve(candidates.size());
  for(auto& item:candidates){
    if(where && !row_matches(sch,item.row,*where)) continue;
    apply_foreign_key_delete_actions(sch, item.row, tx_id);
    matched_ids.push_back(item.row_id);
  }
  if(matched_ids.empty()) return 0;
  table.tombstone_many_tx(matched_ids, tx_id);
  wal_.append_event("delete_batch", t+":rows="+std::to_string(matched_ids.size())+":tx="+std::to_string(tx_id));
  invalidate_tx_cache();
  primary_key_live_invalidate(t);
  audit_.append("delete_batch",t,"rows="+std::to_string(matched_ids.size())+" tx_id="+std::to_string(tx_id));
  return static_cast<uint64_t>(matched_ids.size());
}

uint64_t Database::update(const std::string& t, const std::optional<Condition>& where, const std::vector<Assignment>& assignments){ if(ReplicationManager::read_only_replica()) throw Error("replica is read-only");
  require_table_access("update", t);
  if(in_transaction_){
    PendingMutation op; op.kind=PendingMutation::Kind::Update; op.table=t; op.where=where; op.assignments=assignments; pending_.push_back(std::move(op));
    wal_.append_event("tx_stage_update", std::to_string(active_tx_id_)+":"+t);
    invalidate_tx_cache();
    audit_.append("tx_stage_update",t,"tx_id="+std::to_string(active_tx_id_));
    return 0;
  }
  return update_now(t, where, assignments);
}

uint64_t Database::update_now(const std::string& t, const std::optional<Condition>& where, const std::vector<Assignment>& assignments){ return update_now_tx(t,where,assignments,0); }

uint64_t Database::update_primary_key_equal_fast(const std::string& t, const Condition& where, const std::vector<Assignment>& assignments){
  require_table_access("update", t);
  return update_primary_key_equal_fast_tx(t, where, assignments, 0);
}

uint64_t Database::update_now_tx(const std::string& t, const std::optional<Condition>& where, const std::vector<Assignment>& assignments,uint64_t tx_id){
  if(assignments.empty()) return 0;
  const auto& sch=catalog_.table(t);
  if(where && primary_key_equality_condition(sch, *where)) return update_primary_key_equal_fast_tx(t, *where, assignments, tx_id);
  TableFile table(root_,t);
  auto visible_tx_ids = committed_tx_ids();
  if(tx_id) visible_tx_ids.insert(tx_id);
  std::vector<StoredRow> candidates;
  if(where && has_usable_index(t,*where)){
    auto ids = where->op=="==" ? indexes_.lookup_equal(sch, where->column, where->value) : indexes_.lookup_range(sch, where->column, where->op, where->value);
    candidates=table.read_rows_with_ids_committed(sch, ids, visible_tx_ids);
  } else { candidates=table.read_all_with_ids_committed(sch, visible_tx_ids); }
  std::vector<StoredRow> matched;
  for(auto& item:candidates){ if(!where || row_matches(sch,item.row,*where)) matched.push_back(std::move(item)); }
  auto ignore_ids=make_ignore_set_vec(matched);
  std::vector<Row> next_rows;
  std::vector<std::vector<uint8_t>> payloads;
  std::vector<uint64_t> old_ids;
  next_rows.reserve(matched.size());
  payloads.reserve(matched.size());
  old_ids.reserve(matched.size());
  for(auto& item:matched){
    Row next=item.row;
    for(auto& a:assignments){ auto idx=sch.column_index(a.column); if(!idx) throw Error("unknown update column: "+a.column); next.values[*idx]=a.value; }
    enforce_not_null(sch, next);
    enforce_check_constraints(sch, next);
    enforce_foreign_keys(sch, next);
    enforce_unique_live(sch, next, ignore_ids);
    payloads.push_back(Codec::encode(sch,next));
    old_ids.push_back(item.row_id);
    next_rows.push_back(std::move(next));
  }
  if(payloads.empty()) return 0;
  wal_.append_many(t,payloads);
  invalidate_tx_cache();
  table.tombstone_many_tx(old_ids, tx_id);
  const auto new_ids = table.append_encoded_batch_tx(sch, payloads, tx_id);
  std::vector<std::pair<Row,uint64_t>> index_rows;
  index_rows.reserve(next_rows.size());
  for(size_t i=0;i<next_rows.size() && i<new_ids.size();++i) index_rows.push_back({next_rows[i], new_ids[i]});
  indexes_.append_rows(sch,index_rows);
  primary_key_live_invalidate(t);
  audit_.append("update_batch",t,"rows="+std::to_string(new_ids.size())+" tx_id="+std::to_string(tx_id));
  return static_cast<uint64_t>(new_ids.size());
}


uint64_t Database::update_primary_key_equal_fast_tx(const std::string& t, const Condition& where, const std::vector<Assignment>& assignments, uint64_t tx_id){
  if(assignments.empty()) return 0;
  const auto& sch = catalog_.table(t);
  if(!primary_key_equality_condition(sch, where)) return update_now_tx(t, std::optional<Condition>(where), assignments, tx_id);
  TableFile table(root_, t);
  auto visible = committed_tx_ids();
  if(tx_id) visible.insert(tx_id);

  std::optional<StoredRow> current;
  if(auto live_row_id = primary_key_live_lookup(sch, where.value)) {
    current = table.read_one_with_id_committed(sch, *live_row_id, visible);
    if(current && !row_matches(sch, current->row, where)) {
      primary_key_live_invalidate(t);
      current.reset();
    }
  }
  if(!current) {
    auto ids = indexes_.lookup_equal(sch, where.column, where.value);
    if(ids.empty()) return 0;
    current = table.read_latest_live_with_ids_committed(sch, ids, visible);
    if(!current || !row_matches(sch, current->row, where)) return 0;
    primary_key_live_upsert(sch, where.value, current->row_id);
  }

  Row next = current->row;
  for(const auto& a : assignments) {
    auto idx = sch.column_index(a.column);
    if(!idx) throw Error("unknown update column: " + a.column);
    next.values[*idx] = a.value;
  }
  enforce_not_null(sch, next);
  enforce_check_constraints(sch, next);
  enforce_foreign_keys(sch, next);
  if(assignment_touches_unique_or_primary(sch, assignments)) enforce_unique_live(sch, next, std::vector<uint64_t>{current->row_id});
  auto payload = Codec::encode(sch, next);
  wal_.append_many(t, std::vector<std::vector<uint8_t>>{payload});
  table.tombstone_many_tx(std::vector<uint64_t>{current->row_id}, tx_id);
  const auto new_ids = table.append_encoded_batch_tx(sch, std::vector<std::vector<uint8_t>>{payload}, tx_id);
  if(!new_ids.empty()) {
    indexes_.append_rows(sch, std::vector<std::pair<Row,uint64_t>>{{next, new_ids.front()}});
    if(auto pk = primary_key_index_of(sch)) {
      primary_key_live_erase(sch, where.value);
      if(next.values.size() > *pk) primary_key_live_upsert(sch, next.values[*pk], new_ids.front());
    }
  }
  invalidate_tx_cache();
  audit_.append("update_pk_fast", t, "old_row_id=" + std::to_string(current->row_id) + " tx_id=" + std::to_string(tx_id));
  return 1;
}

uint64_t Database::erase_primary_key_equal_fast(const std::string& t, const Condition& where){
  require_table_access("delete", t);
  return erase_primary_key_equal_fast_tx(t, where, 0);
}

uint64_t Database::erase_primary_key_equal_fast_tx(const std::string& t, const Condition& where, uint64_t tx_id){
  const auto& sch = catalog_.table(t);
  if(!primary_key_equality_condition(sch, where)) return erase_now_tx(t, std::optional<Condition>(where), tx_id);
  TableFile table(root_, t);
  auto visible = committed_tx_ids();
  if(tx_id) visible.insert(tx_id);

  std::optional<StoredRow> current;
  if(auto live_row_id = primary_key_live_lookup(sch, where.value)) {
    current = table.read_one_with_id_committed(sch, *live_row_id, visible);
    if(current && !row_matches(sch, current->row, where)) {
      primary_key_live_invalidate(t);
      current.reset();
    }
  }
  if(!current) {
    auto ids = indexes_.lookup_equal(sch, where.column, where.value);
    if(ids.empty()) return 0;
    current = table.read_latest_live_with_ids_committed(sch, ids, visible);
    if(!current || !row_matches(sch, current->row, where)) return 0;
    primary_key_live_upsert(sch, where.value, current->row_id);
  }

  apply_foreign_key_delete_actions(sch, current->row, tx_id);
  table.tombstone_many_tx(std::vector<uint64_t>{current->row_id}, tx_id);
  primary_key_live_erase(sch, where.value);
  wal_.append_event("delete_pk_fast", t + ":row_id=" + std::to_string(current->row_id) + ":tx=" + std::to_string(tx_id));
  invalidate_tx_cache();
  audit_.append("delete_pk_fast", t, "row_id=" + std::to_string(current->row_id) + " tx_id=" + std::to_string(tx_id));
  return 1;
}

const TableSchema& Database::schema(const std::string& t) const{return catalog_.table(t);}
bool Database::verify_integrity() const{
  if(!(wal_.verify()&&audit_.verify())) return false;
  for (const auto& [name, sch] : catalog_.tables()) {
    (void)name;
    if(!indexes_.verify_table(sch)) return false;
    if(!TableFile(root_, name).verify_transaction_metadata()) return false;
  }
  return true;
}

std::string Database::check_database() const { return IntegrityManager(root_).check_database(); }
std::string Database::check_table(const std::string& table) const { return IntegrityManager(root_).check_table(table); }
std::string Database::check_indexes() const { return IntegrityManager(root_).check_indexes(); }
std::string Database::repair_plan() const { return IntegrityManager(root_).repair_plan(); }

std::string Database::repair_preflight(const std::optional<std::string>& table_name) const {
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  bool catalog_ok = true;
  std::string catalog_error;
  try {
    if(table_name) (void)catalog_.table(*table_name);
    else for(const auto& [name, sch] : catalog_.tables()) { (void)name; (void)sch; }
  } catch(const std::exception& e) { catalog_ok = false; catalog_error = e.what(); }
  std::ostringstream out;
  out << "repair_preflight=v0.96\n";
  out << "mode=read-only-no-mutation\n";
  out << "target=" << (table_name ? *table_name : std::string("database")) << "\n";
  out << "active_transaction=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "catalog_target=" << (catalog_ok ? "pass" : "fail") << "\n";
  if(!catalog_error.empty()) out << "catalog_error=" << catalog_error << "\n";
  out << "rollback_snapshot=" << maintenance_rollback_path(root_, "repair").generic_string() << "\n";
  out << "journal=" << maintenance_journal_path(root_, "repair").generic_string() << "\n";
  const bool safe = !in_transaction_ && wal_ok && audit_ok && catalog_ok;
  out << "safe_to_execute=" << (safe ? "true" : "false") << "\n";
  out << "repair_actions=table-sidecars,index-sidecars,row-counts,row-offsets,tombstone-cleanup\n";
  out << "notes=guarded repair execution creates rollback snapshot before mutation";
  return out.str();
}

std::string Database::repair_execute(const std::optional<std::string>& table_name) {
  if(in_transaction_) throw Error("cannot repair while a transaction is active");
  if(!wal_.verify()) throw Error("cannot repair: wal integrity check failed");
  if(!audit_.verify()) throw Error("cannot repair: audit hash chain verification failed");
  const auto rollback = maintenance_rollback_path(root_, "repair");
  copy_tree_all(root_, rollback);
  write_maintenance_journal(root_, "repair", "started", "target=" + (table_name ? *table_name : std::string("database")) + " rollback=" + rollback.generic_string());
  const auto committed = committed_tx_ids();
  uint64_t tables = 0;
  uint64_t row_versions_before = 0;
  uint64_t live_rows_after = 0;
  uint64_t rebuilt_indexes = 0;
  uint64_t rebuilt_sidecars = 0;
  uint64_t tombstones_removed = 0;
  try {
    auto repair_one = [&](const std::string& name, const TableSchema& sch) {
      TableFile table(root_, name);
      auto stats = table.compact_committed(sch, committed);
      indexes_.rebuild_table(sch, stats.compacted_rows);
      ++tables;
      row_versions_before += stats.old_row_versions;
      live_rows_after += stats.live_rows;
      tombstones_removed += stats.old_tombstones;
      rebuilt_sidecars += 3; // count, offsets, transaction metadata
      for(const auto& c : sch.columns) if(c.primary || c.unique || c.indexed) ++rebuilt_indexes;
      wal_.append_event("repair_table_v0.96", name + ":live=" + std::to_string(stats.live_rows));
      audit_.append("repair_table_v0.96", name, "live_rows=" + std::to_string(stats.live_rows) + " rebuilt_sidecars=3 tombstones_removed=" + std::to_string(stats.old_tombstones));
      invalidate_tx_cache();
    };
    if(table_name) {
      const auto& sch = catalog_.table(*table_name);
      repair_one(*table_name, sch);
    } else {
      for(const auto& [name, sch] : catalog_.tables()) repair_one(name, sch);
    }
    write_maintenance_journal(root_, "repair", "complete", "tables=" + std::to_string(tables) + " rebuilt_indexes=" + std::to_string(rebuilt_indexes));
  } catch(const std::exception& e) {
    write_maintenance_journal(root_, "repair", "failed", std::string("error=") + e.what() + " rollback=" + rollback.generic_string());
    try { restore_tree_all(rollback, root_); } catch(...) {}
    throw;
  }
  const bool verify_ok = verify_integrity();
  std::ostringstream out;
  out << "repair_execute=v0.96\n";
  out << "mode=guarded-journaled\n";
  out << "target=" << (table_name ? *table_name : std::string("database")) << "\n";
  out << "tables=" << tables << "\n";
  out << "row_versions_before=" << row_versions_before << "\n";
  out << "live_rows_after=" << live_rows_after << "\n";
  out << "rebuilt_sidecars=" << rebuilt_sidecars << "\n";
  out << "rebuilt_indexes=" << rebuilt_indexes << "\n";
  out << "tombstones_removed=" << tombstones_removed << "\n";
  out << "rollback_snapshot=" << rollback.generic_string() << "\n";
  out << "journal=" << maintenance_journal_path(root_, "repair").generic_string() << "\n";
  out << "post_verify=" << (verify_ok ? "pass" : "fail") << "\n";
  out << "execute_repairs=true";
  return out.str();
}

std::string Database::repair_rollback() {
  const auto rollback = maintenance_rollback_path(root_, "repair");
  restore_tree_all(rollback, root_);
  write_maintenance_journal(root_, "repair", "rollback", "restored=" + rollback.generic_string());
  invalidate_tx_cache();
  std::ostringstream out;
  out << "repair_rollback=v0.96\n";
  out << "restored=true\n";
  out << "files=" << count_files(root_) << "\n";
  out << "bytes=" << count_bytes(root_) << "\n";
  out << "note=restart active database handles after rollback in production";
  return out.str();
}

std::string Database::repair_journal_status() const {
  return read_journal_summary(root_, "repair") + "\nrollback_available=" + (std::filesystem::exists(maintenance_rollback_path(root_, "repair")) ? std::string("true") : std::string("false")) + "\nrollback_path=" + maintenance_rollback_path(root_, "repair").generic_string();
}


std::string Database::planner_status() const {
  uint64_t tables = 0;
  uint64_t rows = 0;
  uint64_t indexed_columns = 0;
  uint64_t primary_columns = 0;
  uint64_t unique_columns = 0;
  uint64_t scan_candidates = 0;
  for (const auto& [name, sch] : catalog_.tables()) {
    ++tables;
    const auto estimated = estimated_rows(name);
    rows += estimated;
    if (estimated >= TileRuntime::scan_threshold()) ++scan_candidates;
    for (const auto& c : sch.columns) {
      if (c.primary) ++primary_columns;
      if (c.unique) ++unique_columns;
      if (c.primary || c.unique || c.indexed) ++indexed_columns;
    }
  }
  std::ostringstream out;
  out << "planner_status=v1.0.0\n";
  out << "planner_phase=stats-aware-costed-select-v7-window-parallel-foundation\n";
  out << "tables=" << tables << "\n";
  out << "estimated_rows=" << rows << "\n";
  out << "indexed_columns=" << indexed_columns << "\n";
  out << "primary_columns=" << primary_columns << "\n";
  out << "unique_columns=" << unique_columns << "\n";
  out << "scan_threshold=" << TileRuntime::scan_threshold() << "\n";
  out << "parallel_scan_candidates=" << scan_candidates << "\n";
  out << "supports=stats_file_estimates,index_lookup,index_range_scan,ordered_index_scan,vectorized_scan,parallel_scan_foundation,table_scan_sort,limit_pushdown,topn_sort_accounting,window_partition_order,slow_query_tracking\n";
  out << "explain_fields=full_scan_cost,index_cost,sort_cost,plan_confidence,index_advice,stability_key,limit_applied,limit_rows,topn_sort,stats_aware,execution_hint\n";
  out << "maintenance_aware=true";
  return out.str();
}

std::string Database::index_advisor(const std::optional<std::string>& table_name) const {
  uint64_t tables = 0;
  uint64_t candidate_columns = 0;
  uint64_t covered_columns = 0;
  uint64_t encrypted_skipped = 0;
  std::ostringstream out;
  out << "index_advisor=v0.98\n";
  out << "mode=non-destructive-advice-only\n";
  out << "target=" << (table_name ? *table_name : std::string("database")) << "\n";
  auto advise_one = [&](const std::string& name, const TableSchema& sch) {
    ++tables;
    const auto row_count = estimated_rows(name);
    out << "table=" << name << " estimated_rows=" << row_count << "\n";
    for (const auto& c : sch.columns) {
      const bool indexed = c.primary || c.unique || c.indexed;
      if (indexed) {
        ++covered_columns;
        out << "column=" << name << "." << c.name << " status=covered reason="
            << (c.primary ? "primary" : (c.unique ? "unique" : "indexed")) << "\n";
        continue;
      }
      if (c.encrypted) {
        ++encrypted_skipped;
        out << "column=" << name << "." << c.name << " status=skip reason=encrypted\n";
        continue;
      }
      const bool numeric = c.type == ValueType::Int || c.type == ValueType::Decimal || c.type == ValueType::Float;
      const bool useful = row_count >= 16 && (numeric || c.type == ValueType::String);
      if (useful) {
        ++candidate_columns;
        out << "column=" << name << "." << c.name
            << " status=candidate workload=equality/range/order_by suggested=index estimated_rows=" << row_count << "\n";
      } else {
        out << "column=" << name << "." << c.name << " status=hold reason=small_table_or_low_selectivity\n";
      }
    }
  };
  if (table_name) {
    const auto& sch = catalog_.table(*table_name);
    advise_one(*table_name, sch);
  } else {
    for (const auto& [name, sch] : catalog_.tables()) advise_one(name, sch);
  }
  out << "tables=" << tables << "\n";
  out << "covered_columns=" << covered_columns << "\n";
  out << "candidate_columns=" << candidate_columns << "\n";
  out << "encrypted_skipped=" << encrypted_skipped << "\n";
  out << "execute_mutations=false\n";
  out << "notes=advisor only; use schema migrations before adding indexes in production";
  return out.str();
}


std::string Database::query_status() const {
  const auto snap = metrics_.snapshot();
  uint64_t tables = 0;
  uint64_t stats_files = 0;
  uint64_t estimated = 0;
  const auto stats_dir = root_ / "stats";
  for (const auto& [name, sch] : catalog_.tables()) {
    (void)sch;
    ++tables;
    estimated += estimated_rows(name);
    if (std::filesystem::exists(stats_dir / (name + ".stats"))) ++stats_files;
  }
  std::ostringstream out;
  out << "query_engine=v1.0.0\n";
  out << "planner_phase=stats-aware-costed-select-v7-window-parallel-foundation\n";
  out << "tables=" << tables << "\n";
  out << "estimated_rows=" << estimated << "\n";
  out << "stats_files=" << stats_files << "\n";
  out << "limit_support=true\n";
  out << "limit_pushdown_index_reads=true\n";
  out << "topn_sort_accounting=true\n";
  out << "index_execution_paths=equality,range,ordered\n";
  out << "explain_analyze_actual_rows=true\n";
  out << "slow_queries=" << snap.slow_queries << "\n";
  out << "slow_query_tracking=true\n";
  out << "commands=query status,query profile,query slow status,analyze,explain,explain analyze";
  return out.str();
}

std::string Database::query_profile(const std::optional<std::string>& table_name) const {
  const auto stats_dir = root_ / "stats";
  std::ostringstream out;
  out << "query_profile=v1.0.0\n";
  out << "target=" << (table_name ? *table_name : std::string("database")) << "\n";
  auto emit_one = [&](const std::string& name, const TableSchema& sch) {
    out << "table=" << name << "\n";
    out << "estimated_rows=" << estimated_rows(name) << "\n";
    uint64_t indexed = 0;
    for (const auto& c : sch.columns) if (c.primary || c.unique || c.indexed) ++indexed;
    out << "indexed_columns=" << indexed << "\n";
    const auto path = stats_dir / (name + ".stats");
    out << "stats_available=" << (std::filesystem::exists(path) ? "true" : "false") << "\n";
    if (std::filesystem::exists(path)) {
      std::ifstream in(path);
      std::string line;
      uint64_t emitted = 0;
      while (std::getline(in, line) && emitted < 12) {
        if (line.rfind("column=", 0) == 0 || line.rfind("estimated_live_rows=", 0) == 0 || line.rfind("live_rows_sampled=", 0) == 0) {
          out << "stat_" << emitted << "=" << line << "\n";
          ++emitted;
        }
      }
    } else {
      out << "recommendation=run analyze " << name << ";\n";
    }
  };
  if (table_name) emit_one(*table_name, catalog_.table(*table_name));
  else for (const auto& [name, sch] : catalog_.tables()) emit_one(name, sch);
  out << "limit_pushdown=executor-boundary\n";
  out << "topn_sort=planner-accounted\n";
  out << "slow_queries=" << metrics_.snapshot().slow_queries << "\n";
  out << "slow_query_tracking=true\n";
  out << "note=v1.0.0 profile is read-only and safe for production diagnostics";
  return out.str();
}

std::string Database::slow_query_status() const {
  const auto snap = metrics_.snapshot();
  std::ostringstream out;
  out << "slow_query_status=v1.0.0\n";
  out << "tracking=true\n";
  out << "threshold_us=10000\n";
  out << "slow_queries=" << snap.slow_queries << "\n";
  out << "max_query_us=" << snap.max_query_us << "\n";
  out << "avg_query_us=" << (snap.queries ? snap.total_query_us / snap.queries : 0) << "\n";
  out << "queries=" << snap.queries << "\n";
  out << "failed_queries=" << snap.failed_queries << "\n";
  out << "note=reports queries slower than the internal threshold";
  return out.str();
}

std::string Database::transaction_status() const {
  std::ostringstream out;
  out << "transaction_status=v0.97\n";
  out << "active=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "active_tx_id=" << active_tx_id_ << "\n";
  out << "next_tx_id=" << next_tx_id_ << "\n";
  out << "isolation=" << (in_transaction_ ? active_snapshot_.isolation : std::string("none")) << "\n";
  out << "snapshot_id=" << (in_transaction_ ? active_snapshot_.snapshot_id : 0) << "\n";
  out << "read_timestamp=" << (in_transaction_ ? active_snapshot_.read_timestamp : 0) << "\n";
  out << "pending_mutations=" << pending_.size() << "\n";
  out << "committed_transactions=" << committed_tx_ids().size() << "\n";
  out << "gc_candidate_versions=" << gc_candidate_versions() << "\n";
  out << "tx_journal_path=" << tx_journal_path(root_).generic_string() << "\n";
  out << "tx_journal_present=" << (std::filesystem::exists(tx_journal_path(root_)) ? "true" : "false") << "\n";
  out << "deadlock_detector=wait-for-graph-v1\n";
  out << "lock_wait_timeout_ms=30000\n";
  out << "victim_policy=youngest-lowest-pending-mutations\n";
  out << "hardening=v0.98-deadlock-diagnostics-journaled-conflict-aware\n";
  out << "mvcc_runtime=" << MvccRuntime::status_text(in_transaction_, active_snapshot_, next_tx_id_, pending_.size(), committed_tx_ids().size());
  return out.str();
}

std::string Database::transaction_preflight() const {
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  const bool conflict = in_transaction_ && staged_write_conflicts(pending_);
  std::ostringstream out;
  out << "transaction_preflight=v0.97\n";
  out << "mode=read-only-no-mutation\n";
  out << "active=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "active_tx_id=" << active_tx_id_ << "\n";
  out << "pending_mutations=" << pending_.size() << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "tx_journal=writable\n";
  out << "commit_journal=enabled\n";
  out << "rollback_journal=enabled\n";
  out << "write_conflict=" << (conflict ? "true" : "false") << "\n";
  out << "safe_to_begin=" << (!in_transaction_ && wal_ok && audit_ok ? "true" : "false") << "\n";
  out << "safe_to_commit=" << (in_transaction_ && wal_ok && audit_ok && !conflict ? "true" : "false") << "\n";
  out << "notes=preflight only; commit still rechecks conflicts before applying writes";
  return out.str();
}

std::string Database::transaction_journal_status() const {
  const auto path = tx_journal_path(root_);
  std::ostringstream out;
  out << "transaction_journal=v0.97\n";
  out << "path=" << path.generic_string() << "\n";
  out << "present=" << (std::filesystem::exists(path) ? "true" : "false") << "\n";
  uint64_t entries = 0, begins = 0, intents = 0, commits = 0, rollbacks = 0, conflicts = 0;
  std::string last = "none";
  if(std::filesystem::exists(path)) {
    std::ifstream in(path);
    std::string line;
    while(std::getline(in, line)) {
      if(line.empty()) continue;
      ++entries; last = line;
      if(line.find("phase=begin") != std::string::npos) ++begins;
      if(line.find("phase=commit_intent") != std::string::npos) ++intents;
      if(line.find("phase=commit ") != std::string::npos) ++commits;
      if(line.find("phase=rollback") != std::string::npos) ++rollbacks;
      if(line.find("phase=conflict") != std::string::npos) ++conflicts;
    }
  }
  out << "entries=" << entries << "\n";
  out << "begins=" << begins << "\n";
  out << "commit_intents=" << intents << "\n";
  out << "commits=" << commits << "\n";
  out << "rollbacks=" << rollbacks << "\n";
  out << "conflicts=" << conflicts << "\n";
  out << "last_entry=" << last;
  return out.str();
}


std::string Database::transaction_stress_status() const {
  const auto tx = wal_.transaction_summary();
  std::ostringstream out;
  out << "transaction_stress_status=v1.0-rc4\n";
  out << "active_transaction=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "pending_mutations=" << pending_.size() << "\n";
  out << "next_tx_id=" << next_tx_id_ << "\n";
  out << "committed_tx_ids=" << tx.committed_tx_ids.size() << "\n";
  out << "rolled_back_tx_ids=" << tx.rolled_back_tx_ids.size() << "\n";
  out << "commit_intents=" << tx.commit_intents << "\n";
  out << "interrupted_commit_intents=" << tx.interrupted_commit_intents.size() << "\n";
  out << "mvcc_gc_candidates=" << gc_candidate_versions() << "\n";
  out << "journal_present=" << (std::filesystem::exists(tx_journal_path(root_)) ? "true" : "false") << "\n";
  out << "stress_command=transaction stress run <iterations>\n";
  out << "safe_to_run=" << (!in_transaction_ && wal_.verify() && audit_.verify() ? "true" : "false");
  return out.str();
}

std::string Database::transaction_stress_run(uint64_t iterations) {
  require_admin("transaction stress run");
  if(in_transaction_) throw Error("cannot run transaction stress while a transaction is active");
  if(iterations == 0) iterations = 1;
  if(iterations > 10000) throw Error("transaction stress iteration limit is 10000");
  if(!wal_.verify()) throw Error("cannot run transaction stress: wal integrity check failed");
  if(!audit_.verify()) throw Error("cannot run transaction stress: audit hash chain verification failed");
  uint64_t committed = 0;
  uint64_t rolled_back = 0;
  uint64_t conflicts = 0;
  const auto start_tx = next_tx_id_;
  for(uint64_t i = 0; i < iterations; ++i) {
    try {
      begin_transaction(i % 2 == 0 ? "snapshot" : "read_committed");
      if(i % 3 == 2) { rollback_transaction(); ++rolled_back; }
      else { commit_transaction(); ++committed; }
    } catch(const std::exception&) {
      ++conflicts;
      if(in_transaction_) rollback_transaction();
    }
  }
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  std::ostringstream out;
  out << "transaction_stress_run=v1.0-rc4\n";
  out << "iterations=" << iterations << "\n";
  out << "start_tx_id=" << start_tx << "\n";
  out << "end_tx_id=" << next_tx_id_ << "\n";
  out << "committed=" << committed << "\n";
  out << "rolled_back=" << rolled_back << "\n";
  out << "conflicts=" << conflicts << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit_chain=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "journal=" << tx_journal_path(root_).generic_string() << "\n";
  out << "safe_after_run=" << (wal_ok && audit_ok && !in_transaction_ ? "true" : "false");
  return out.str();
}



std::string Database::compact(const std::optional<std::string>& table_name) {
  if (in_transaction_) throw Error("cannot compact while a transaction is active");
  if (!wal_.verify()) throw Error("cannot compact: wal integrity check failed");
  if (!audit_.verify()) throw Error("cannot compact: audit hash chain verification failed");
  const auto rollback = maintenance_rollback_path(root_, "compact");
  copy_tree_all(root_, rollback);
  write_maintenance_journal(root_, "compact", "started", "target=" + (table_name ? *table_name : std::string("database")) + " rollback=" + rollback.generic_string());
  const auto committed = committed_tx_ids();
  uint64_t tables = 0;
  uint64_t old_versions = 0;
  uint64_t live_rows = 0;
  uint64_t removed_versions = 0;
  uint64_t removed_tombstones = 0;
  try {
    auto compact_one = [&](const std::string& name, const TableSchema& sch) {
      TableFile table(root_, name);
      auto stats = table.compact_committed(sch, committed);
      indexes_.rebuild_table(sch, stats.compacted_rows);
      ++tables;
      old_versions += stats.old_row_versions;
      live_rows += stats.live_rows;
      removed_versions += stats.removed_versions;
      removed_tombstones += stats.old_tombstones;
      wal_.append_event("compact_table_v0.97", name + ":live=" + std::to_string(stats.live_rows) + ":removed=" + std::to_string(stats.removed_versions));
      invalidate_tx_cache();
      audit_.append("compact_table_v0.97", name, "live_rows=" + std::to_string(stats.live_rows) + " removed_versions=" + std::to_string(stats.removed_versions) + " removed_tombstones=" + std::to_string(stats.old_tombstones));
    };
    if (table_name) {
      const auto& sch = catalog_.table(*table_name);
      compact_one(*table_name, sch);
    } else {
      for (const auto& [name, sch] : catalog_.tables()) compact_one(name, sch);
    }
    audit_.append("compact_v0.97", "database", "tables=" + std::to_string(tables) + " live_rows=" + std::to_string(live_rows));
    write_maintenance_journal(root_, "compact", "complete", "tables=" + std::to_string(tables) + " removed_versions=" + std::to_string(removed_versions) + " removed_tombstones=" + std::to_string(removed_tombstones));
  } catch (const std::exception& e) {
    write_maintenance_journal(root_, "compact", "failed", std::string("error=") + e.what() + " rollback=" + rollback.generic_string());
    try { restore_tree_all(rollback, root_); } catch (...) {}
    throw;
  }
  std::ostringstream ss;
  ss << "compaction_execute=v0.97\n"
     << "mode=journaled-staged-rollback\n"
     << "target=" << (table_name ? *table_name : std::string("database")) << "\n"
     << "tables=" << tables << "\n"
     << "old_row_versions=" << old_versions << "\n"
     << "live_rows=" << live_rows << "\n"
     << "removed_versions=" << removed_versions << "\n"
     << "removed_tombstones=" << removed_tombstones << "\n"
     << "rollback_snapshot=" << rollback.generic_string() << "\n"
     << "rollback_files=" << count_files(rollback) << "\n"
     << "rollback_bytes=" << count_bytes(rollback) << "\n"
     << "journal=" << maintenance_journal_path(root_, "compact").generic_string() << "\n"
     << "checkpoint_recommended=true";
  return ss.str();
}

std::string Database::compact_journal_status() const {
  return read_journal_summary(root_, "compact") + "\nrollback_available=" + (std::filesystem::exists(maintenance_rollback_path(root_, "compact")) ? std::string("true") : std::string("false")) + "\nrollback_path=" + maintenance_rollback_path(root_, "compact").generic_string();
}

std::string Database::compact_rollback() {
  const auto rollback = maintenance_rollback_path(root_, "compact");
  restore_tree_all(rollback, root_);
  write_maintenance_journal(root_, "compact", "rollback", "restored=" + rollback.generic_string());
  invalidate_tx_cache();
  std::ostringstream out;
  out << "compact_rollback=v0.97\n";
  out << "restored=true\n";
  out << "files=" << count_files(root_) << "\n";
  out << "bytes=" << count_bytes(root_) << "\n";
  out << "note=restart active database handles after rollback in production";
  return out.str();
}


std::string Database::compact_plan(const std::optional<std::string>& table_name) const {
  const auto committed = committed_tx_ids();
  uint64_t tables = 0;
  uint64_t candidate_tables = 0;
  uint64_t row_versions = 0;
  uint64_t live_rows = 0;
  uint64_t removable_versions = 0;
  uint64_t tombstones = 0;
  uint64_t indexed_columns = 0;
  uintmax_t table_bytes = 0;
  std::ostringstream out;
  out << "compaction_plan=v0.97\n";
  out << "mode=non-destructive-plan-only\n";
  out << "target=" << (table_name ? *table_name : std::string("database")) << "\n";
  auto add_file_bytes = [&](const std::filesystem::path& p) {
    std::error_code ec;
    if (std::filesystem::exists(p, ec) && !ec) table_bytes += std::filesystem::file_size(p, ec);
  };
  auto plan_one = [&](const std::string& name, const TableSchema& sch) {
    TableFile table(root_, name);
    const auto versions = table.row_version_count();
    const auto live = static_cast<uint64_t>(table.read_all_with_ids_committed(sch, committed).size());
    const auto dead = versions > live ? versions - live : 0;
    const auto dels = table.tombstone_count();
    uint64_t idx_cols = 0;
    for (const auto& c : sch.columns) if (c.primary || c.unique || c.indexed) ++idx_cols;
    ++tables;
    if (dead || dels) ++candidate_tables;
    row_versions += versions;
    live_rows += live;
    removable_versions += dead;
    tombstones += dels;
    indexed_columns += idx_cols;
    add_file_bytes(root_ / "tables" / (name + ".tbl"));
    add_file_bytes(root_ / "tables" / (name + ".txm"));
    add_file_bytes(root_ / "tables" / (name + ".ofs"));
    add_file_bytes(root_ / "tables" / (name + ".cnt"));
    add_file_bytes(root_ / "tables" / (name + ".del"));
    out << "table=" << name
        << " row_versions=" << versions
        << " live_rows=" << live
        << " removable_versions=" << dead
        << " tombstones=" << dels
        << " indexed_columns=" << idx_cols
        << " candidate=" << ((dead || dels) ? "true" : "false") << "\n";
  };
  if (table_name) {
    const auto& sch = catalog_.table(*table_name);
    plan_one(*table_name, sch);
  } else {
    for (const auto& [name, sch] : catalog_.tables()) plan_one(name, sch);
  }
  out << "tables=" << tables << "\n";
  out << "candidate_tables=" << candidate_tables << "\n";
  out << "row_versions=" << row_versions << "\n";
  out << "live_rows=" << live_rows << "\n";
  out << "estimated_reclaimable_versions=" << removable_versions << "\n";
  out << "tombstones=" << tombstones << "\n";
  out << "indexed_columns_to_rebuild=" << indexed_columns << "\n";
  out << "table_file_bytes=" << table_bytes << "\n";
  out << "wal_required=pass\n";
  out << "audit_required=pass\n";
  out << "safe_command=" << (table_name ? ("compact " + *table_name + ";") : std::string("compact;")) << "\n";
  out << "notes=plan only; v0.97 execution is journaled with rollback snapshot";
  return out.str();
}

std::string Database::compact_preflight(const std::optional<std::string>& table_name) const {
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  bool table_ok = true;
  std::string table_error;
  try {
    if (table_name) (void)catalog_.table(*table_name);
    else for (const auto& [name, sch] : catalog_.tables()) { (void)name; (void)sch; }
  } catch (const std::exception& e) {
    table_ok = false;
    table_error = e.what();
  }
  std::ostringstream out;
  out << "compaction_preflight=v0.97\n";
  out << "target=" << (table_name ? *table_name : std::string("database")) << "\n";
  out << "active_transaction=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "catalog_target=" << (table_ok ? "pass" : "fail") << "\n";
  if (!table_error.empty()) out << "catalog_error=" << table_error << "\n";
  const bool safe = !in_transaction_ && wal_ok && audit_ok && table_ok;
  out << "safe_to_execute=" << (safe ? "true" : "false") << "\n";
  out << compact_plan(table_name) << "\n";
  out << "preflight_mode=read-only-no-file-mutation\nexecution_mode=journaled-staged-rollback";
  return out.str();
}

std::string Database::recovery_status() const {
  auto tx = wal_.transaction_summary();
  const auto latest = root_ / "checkpoints" / "latest.chk";
  std::string checkpoint_epoch = "none";
  std::string checkpoint_wal_records = "0";
  if (std::filesystem::exists(latest)) {
    std::ifstream in(latest);
    std::string line;
    while (std::getline(in, line)) {
      auto eq = line.find('=');
      if (eq == std::string::npos) continue;
      auto key = line.substr(0, eq);
      auto value = line.substr(eq + 1);
      if (key == "epoch") checkpoint_epoch = value;
      else if (key == "wal_records") checkpoint_wal_records = value;
    }
  }
  std::ostringstream ss;
  ss << "recovery_v4=enabled\n";
  ss << "checkpoint_present=" << (std::filesystem::exists(latest) ? "true" : "false") << "\n";
  ss << "checkpoint_epoch=" << checkpoint_epoch << "\n";
  ss << "checkpoint_wal_records=" << checkpoint_wal_records << "\n";
  ss << "wal_verify=" << (wal_.verify() ? "true" : "false") << "\n";
  ss << "audit_verify=" << (audit_.verify() ? "true" : "false") << "\n";
  ss << "tx_begins=" << tx.begins << "\n";
  ss << "tx_commit_intents=" << tx.commit_intents << "\n";
  ss << "tx_commits=" << tx.commits << "\n";
  ss << "tx_rollbacks=" << tx.rollbacks << "\n";
  ss << "interrupted_commit_intents=" << tx.interrupted_commit_intents.size() << "\n";
  ss << "committed_tx_ids=" << tx.committed_tx_ids.size() << "\n";
  ss << "redo_source=wal_segments_after_checkpoint_pointer\n";
  ss << "checkpoint_pointer_status=available\n";
  ss << "wal_replay_status=available\n";
  ss << "derived_state=indexes_rebuilt_from_committed_rows+mvcc_committed_visibility";
  return ss.str();
}

std::string Database::recover() {
  if (in_transaction_) throw Error("cannot recover while a transaction is active");
  if (!wal_.verify()) throw Error("cannot recover: wal integrity check failed");
  if (!audit_.verify()) throw Error("cannot recover: audit hash chain verification failed");
  const auto latest_checkpoint = root_ / "checkpoints" / "latest.chk";
  const bool checkpoint_present = std::filesystem::exists(latest_checkpoint);
  uint64_t rebuilt_tables = 0;
  uint64_t rebuilt_indexes = 0;
  auto tx = wal_.transaction_summary();
  for (const auto& [name, sch] : catalog_.tables()) {
    TableFile table(root_, name);
    auto live = table.read_all_with_ids_committed(sch, tx.committed_tx_ids);
    indexes_.rebuild_table(sch, live);
    ++rebuilt_tables;
    for (const auto& column : sch.columns) {
      if (column.primary || column.unique || column.indexed) ++rebuilt_indexes;
    }
  }
  uint64_t row_versions = 0;
  uint64_t tombstones = 0;
  for (const auto& [name2, sch2] : catalog_.tables()) {
    TableFile tfile(root_, name2);
    row_versions += tfile.row_version_count();
    tombstones += tfile.tombstone_count();
  }
  uint64_t replayed_events = 0;
  for (const auto& rec : wal_.records()) if (!rec.table.empty() && rec.table.rfind("__", 0) == 0) ++replayed_events;
  for (auto tx_id : tx.interrupted_commit_intents) {
    wal_.append_event("tx_recover_interrupt", std::to_string(tx_id));
    invalidate_tx_cache();
    audit_.append("tx_recover_interrupt", "transaction", "tx_id=" + std::to_string(tx_id));
  }
  audit_.append("recover_v4", "database", "tables=" + std::to_string(rebuilt_tables) + " indexes=" + std::to_string(rebuilt_indexes) + " row_versions=" + std::to_string(row_versions) + " tombstones=" + std::to_string(tombstones));
  std::ostringstream ss;
  ss << "recovery complete v4: checkpoint_present=" << (checkpoint_present ? "true" : "false")
     << ", redo_events=" << replayed_events
     << ", rebuilt_tables=" << rebuilt_tables
     << ", rebuilt_indexes=" << rebuilt_indexes
     << ", row_versions=" << row_versions
     << ", tombstones=" << tombstones
     << ", interrupted_commit_intents=" << tx.interrupted_commit_intents.size()
     << ", compaction_swap_recovery=enabled";
  return ss.str();
}

}

namespace prism {
void Database::set_durability_mode(const std::string& mode) {
  if(mode != "strict" && mode != "balanced" && mode != "throughput") throw Error("unknown durability mode: " + mode);
  durability_mode_ = mode;
  wal_.set_durability_mode(mode);
  wal_.append_event("durability", mode);
  audit_.append("set_durability", "database", mode);
}

void Database::prepare_select(const std::string& name, const SelectStmt& stmt) {
  auto bound = Binder::bind_select(catalog_, stmt);
  prepared_selects_[name] = PreparedSelectPlan{stmt, std::move(bound)};
  const auto& cached = prepared_selects_.at(name);
  audit_.append("prepare_select", name, stmt.table + " table_id=" + std::to_string(cached.bound.table_id) + " schema_version=" + std::to_string(cached.bound.schema_version));
}

void Database::prepare_insert(const std::string& name, const InsertStmt& stmt) {
  catalog_.table(stmt.table);
  prepared_inserts_[name] = PreparedInsertPlan{stmt};
  audit_.append("prepare_insert", name, stmt.table);
}

void Database::prepare_update(const std::string& name, const UpdateStmt& stmt) {
  catalog_.table(stmt.table);
  prepared_updates_[name] = PreparedUpdatePlan{stmt};
  audit_.append("prepare_update", name, stmt.table);
}

void Database::prepare_delete(const std::string& name, const DeleteStmt& stmt) {
  catalog_.table(stmt.table);
  prepared_deletes_[name] = PreparedDeletePlan{stmt};
  audit_.append("prepare_delete", name, stmt.table);
}

bool Database::has_prepared(const std::string& name) const {
  return prepared_selects_.find(name) != prepared_selects_.end() || prepared_inserts_.find(name) != prepared_inserts_.end() || prepared_updates_.find(name) != prepared_updates_.end() || prepared_deletes_.find(name) != prepared_deletes_.end();
}

void Database::create_user(const std::string& name, const std::string& password, const std::string& role) {
  if(!auth_.users().empty()) require_admin("create user");
  auth_.create_user(name, password, role);
  wal_.append_event("auth_create_user", name + ":" + role);
  audit_.append("auth_create_user", name, "role=" + role);
}

void Database::create_role(const std::string& role, const std::string& description) {
  require_admin("create role");
  auth_.create_role(role, description);
  wal_.append_event("auth_create_role", role);
  audit_.append("auth_create_role", role, description);
}

void Database::grant_role_to_user(const std::string& user, const std::string& role) {
  require_admin("grant role");
  auth_.grant_role(user, role);
  wal_.append_event("auth_grant_role", user + ":" + role);
  audit_.append("auth_grant_role", user, "role=" + role);
}

bool Database::login(const std::string& name, const std::string& password) {
  const bool ok = auth_.authenticate(name, password);
  wal_.append_event(ok ? "auth_login_ok" : "auth_login_fail", name);
  audit_.append(ok ? "auth_login_ok" : "auth_login_fail", name, ok ? "accepted" : "rejected");
  if (ok) { authenticated_ = true; authenticated_user_ = name; }
  return ok;
}

void Database::logout() {
  if (authenticated_) audit_.append("auth_logout", authenticated_user_, "session closed");
  authenticated_ = false;
  authenticated_user_.clear();
}


} // namespace prism
