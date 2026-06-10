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
#include "server/protocol.hpp"
#include "server/result_codec.hpp"
#include <algorithm>
#include <sstream>
#include <fstream>
#include <filesystem>

namespace prism {


namespace {
static std::filesystem::path maintenance_ops_dir(const std::filesystem::path& root) {
  const auto name = root.filename().empty() ? std::string("prismdb") : root.filename().string();
  return root.parent_path() / (name + ".maintenance-ops");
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
}

std::string Database::auth_status() const {
  return auth_.status() + " authenticated=" + (authenticated_ ? std::string("true user=") + authenticated_user_ : "false") + " auth_hardening=v1.0-rc4";
}

std::string Database::auth_users_status() const { return auth_.users_status(); }

std::string Database::auth_roles_status() const { return auth_.roles_status(); }

std::string Database::audit_status() const { return audit_.status(); }

std::string Database::auth_policy_status() const {
  const bool users_ready = !auth_.users().empty();
  const bool admin_ready = auth_.has_user("admin") || (authenticated_ && current_role() == "admin");
  const bool roles_ready = auth_.has_role("admin") && auth_.has_role("user") && auth_.has_role("readonly");
  const bool audit_ok = audit_.verify();
  const bool wal_ok = wal_.verify();
  std::ostringstream out;
  out << "auth_policy=v1.0-rc4\n";
  out << "users_initialized=" << (users_ready ? "true" : "false") << "\n";
  out << "admin_available=" << (admin_ready ? "true" : "false") << "\n";
  out << "builtin_roles=" << (roles_ready ? "present" : "missing") << "\n";
  out << "permission_rules=" << access_.rules().size() << "\n";
  out << "audit_chain=" << (audit_ok ? "ok" : "failed") << "\n";
  out << "wal=" << (wal_ok ? "ok" : "failed") << "\n";
  out << "password_verifiers=redacted\n";
  out << "server_auth_required_default=true\n";
  out << "safe_for_production=" << (users_ready && admin_ready && roles_ready && audit_ok && wal_ok ? "true" : "false");
  return out.str();
}



std::string Database::auth_enforcement_status() const {
  const bool users_ready = !auth_.users().empty();
  const bool authenticated_now = authenticated_;
  std::string role = "bootstrap";
  if (users_ready && authenticated_now) role = auth_.user_role(authenticated_user_).value_or("missing");
  std::ostringstream out;
  out << "auth_enforcement=v1.0-rc4\n";
  out << "users_initialized=" << (users_ready ? "true" : "false") << "\n";
  out << "mode=" << (users_ready ? "enforced" : "bootstrap-admin-until-first-user") << "\n";
  out << "authenticated=" << (authenticated_now ? "true" : "false") << "\n";
  out << "user=" << (authenticated_now ? authenticated_user_ : std::string("none")) << "\n";
  out << "role=" << role << "\n";
  out << "admin_required_for=ddl,auth,maintenance,backup,restore,repair,compaction,migration,security\n";
  out << "table_permissions=select,insert,update,delete,create\n";
  out << "permission_rules=" << access_.rules().size() << "\n";
  out << "server_auth_required_default=true\n";
  out << "readonly_builtin_select_all=true\n";
  out << "safe_default=" << (users_ready ? "deny-unauthenticated" : "bootstrap-only");
  return out.str();
}

std::string Database::security_status() const {
  return "security=v1.0-rc4 tde=enabled provider=local-dev-authenticated-envelopes tde_perf=v0.64 " + keyring_.status() + " tls_required=true plaintext_default=false audit_chain=" + std::string(audit_.verify() ? "ok" : "failed") + " wal=" + std::string(wal_.verify() ? "ok" : "failed") + " " + auth_status() + " " + permissions_status();
}


std::string Database::server_status() const {
  std::ostringstream out;
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  out << "server_status=v0.99\n";
  out << "server_binary=prismdb-server\n";
  out << "bind_default=127.0.0.1\n";
  out << "default_port=7777\n";
  out << "run_modes=once,loop\n";
  out << "loop_flag=--serve\n";
  out << "protocol_version=" << ProtocolLimits::version << "\n";
  out << "plaintext_default=false\n";
  out << "plaintext_dev_env=PRISMDB_ALLOW_PLAINTEXT\n";
  out << "tls_required=true\n";
  out << "auth_required_default=true\n";
  out << "wal=" << (wal_ok ? "ok" : "failed") << "\n";
  out << "audit_chain=" << (audit_ok ? "ok" : "failed") << "\n";
  out << "database_open=true\n";
  out << "tables=" << catalog_.tables().size() << "\n";
  out << "json_results=true\n";
  out << "binary_results=true\n";
  out << "chunked_results=true\n";
  out << "max_requests_per_connection=1024\n";
  out << "health=" << (wal_ok && audit_ok ? "pass" : "check");
  return out.str();
}

std::string Database::server_protocol_status() const {
  std::ostringstream out;
  out << "server_protocol=v0.99\n";
  out << "wire_magic=ASTD\n";
  out << "wire_version=" << ProtocolLimits::version << "\n";
  out << "result_payload_version=" << ResultCodec::version << "\n";
  out << "header_bytes=28\n";
  out << "checksum=fnv1a32\n";
  out << "max_payload_bytes=" << ProtocolLimits::max_payload_bytes << "\n";
  out << "known_flags=more,final,binary,json,compressed-reserved\n";
  out << "request_frames=query,auth,prepare,execute,cancel,hello,ping\n";
  out << "response_frames=result,result_chunk,result_end,error,pong,ready\n";
  out << "default_result_format=binary\n";
  out << "json_result_flag=available\n";
  out << "chunk_size_rows=128\n";
  out << "capabilities=" << BinaryProtocol::capabilities();
  return out.str();
}

std::string Database::server_health() const {
  const bool integrity_ok = verify_integrity();
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  const bool ready = integrity_ok && wal_ok && audit_ok;
  std::ostringstream out;
  out << "server_health=v0.99\n";
  out << "ready=" << (ready ? "true" : "false") << "\n";
  out << "integrity=" << (integrity_ok ? "pass" : "fail") << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit_chain=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "active_transaction=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "pending_mutations=" << pending_.size() << "\n";
  out << "auth_initialized=" << (auth_status().find("users=0") == std::string::npos ? "true" : "false") << "\n";
  out << "protocol=" << ProtocolLimits::version << "\n";
  out << "server_status_command=server status\n";
  out << "server_protocol_command=server protocol";
  return out.str();
}


std::string Database::database_status() const {
  uint64_t row_versions = 0;
  uint64_t tombstones = 0;
  uint64_t live_rows = 0;
  uint64_t indexed_columns = 0;
  const auto committed = committed_tx_ids();
  for (const auto& [name, sch] : catalog_.tables()) {
    TableFile table(root_, name);
    row_versions += table.row_version_count();
    tombstones += table.tombstone_count();
    live_rows += static_cast<uint64_t>(table.read_all_with_ids_committed(sch, committed).size());
    for (const auto& c : sch.columns) if (c.primary || c.unique || c.indexed) ++indexed_columns;
  }
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  const bool integrity_ok = verify_integrity();
  std::ostringstream out;
  out << "database_status=v1.0-rc4\n";
  out << "root=" << root_.generic_string() << "\n";
  out << "tables=" << catalog_.tables().size() << "\n";
  out << "live_rows=" << live_rows << "\n";
  out << "row_versions=" << row_versions << "\n";
  out << "tombstones=" << tombstones << "\n";
  out << "indexed_columns=" << indexed_columns << "\n";
  out << "files=" << count_files(root_) << "\n";
  out << "bytes=" << count_bytes(root_) << "\n";
  out << "active_transaction=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "pending_mutations=" << pending_.size() << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit_chain=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "integrity=" << (integrity_ok ? "pass" : "fail") << "\n";
  out << "auth_initialized=" << (!auth_.users().empty() ? "true" : "false") << "\n";
  out << "health=" << ((wal_ok && audit_ok && integrity_ok) ? "pass" : "check");
  return out.str();
}

std::string Database::storage_stats() const {
  uint64_t tables = 0;
  uint64_t row_versions = 0;
  uint64_t tombstones = 0;
  uint64_t live_rows = 0;
  const auto committed = committed_tx_ids();
  for (const auto& [name, sch] : catalog_.tables()) {
    TableFile table(root_, name);
    ++tables;
    row_versions += table.row_version_count();
    tombstones += table.tombstone_count();
    live_rows += static_cast<uint64_t>(table.read_all_with_ids_committed(sch, committed).size());
  }
  std::ostringstream out;
  out << "storage_stats=v1.0-rc4\n";
  out << "tables=" << tables << "\n";
  out << "live_rows=" << live_rows << "\n";
  out << "row_versions=" << row_versions << "\n";
  out << "dead_versions=" << (row_versions > live_rows ? row_versions - live_rows : 0) << "\n";
  out << "tombstones=" << tombstones << "\n";
  out << "root_bytes=" << count_bytes(root_) << "\n";
  out << "table_bytes=" << count_bytes(root_ / "tables") << "\n";
  out << "index_bytes=" << count_bytes(root_ / "indexes") << "\n";
  out << "wal_bytes=" << count_bytes(root_ / "wal") << "\n";
  out << "cache_bytes=" << count_bytes(root_ / "cache") << "\n";
  out << "maintenance_bytes=" << count_bytes(maintenance_ops_dir(root_)) << "\n";
  out << "compaction_recommended=" << ((row_versions > live_rows || tombstones > 0) ? "true" : "false");
  return out.str();
}

std::string Database::wal_stats() const {
  const auto st = wal_.stats();
  const auto tx = wal_.transaction_summary();
  std::ostringstream out;
  out << "wal_stats=v1.0-rc4\n";
  out << "path=" << wal_.path().generic_string() << "\n";
  out << "records=" << st.records << "\n";
  out << "bytes=" << st.bytes << "\n";
  out << "append_calls=" << st.append_calls << "\n";
  out << "flushes=" << st.flushes << "\n";
  out << "group_batches=" << st.group_batches << "\n";
  out << "next_lsn=" << st.next_lsn << "\n";
  out << "last_lsn=" << st.last_lsn << "\n";
  out << "segment_writes=" << st.segment_writes << "\n";
  out << "segment_bytes=" << st.segment_bytes << "\n";
  out << "begins=" << tx.begins << "\n";
  out << "commits=" << tx.commits << "\n";
  out << "rollbacks=" << tx.rollbacks << "\n";
  out << "commit_intents=" << tx.commit_intents << "\n";
  out << "interrupted_commit_intents=" << tx.interrupted_commit_intents.size() << "\n";
  out << "verify=" << (wal_.verify() ? "pass" : "fail");
  return out.str();
}

std::string Database::query_stats() const {
  const auto snap = metrics_.snapshot();
  std::ostringstream out;
  out << "query_stats=v1.0.0\n";
  out << "queries=" << snap.queries << "\n";
  out << "failed_queries=" << snap.failed_queries << "\n";
  out << "select_queries=" << snap.select_queries << "\n";
  out << "write_queries=" << snap.write_queries << "\n";
  out << "admin_queries=" << snap.admin_queries << "\n";
  out << "cache_queries=" << snap.cache_queries << "\n";
  out << "avg_query_us=" << (snap.queries ? snap.total_query_us / snap.queries : 0) << "\n";
  out << "max_query_us=" << snap.max_query_us << "\n";
  out << "slow_queries=" << snap.slow_queries << "\n";
  out << "slow_query_threshold_us=10000\n";
  out << "last_scan_rows_seen=" << last_scan_stats_.rows_seen << "\n";
  out << "last_scan_matched_rows=" << last_scan_stats_.matched_rows << "\n";
  out << "last_scan_mode=" << last_scan_stats_.mode << "\n";
  out << "planner=" << planner_status();
  return out.str();
}

std::string Database::backup_stats() const {
  const auto backup_dir = root_ / "backups";
  const auto restore_ops = root_.parent_path() / ((root_.filename().empty() ? std::string("prismdb") : root_.filename().string()) + ".restore-ops");
  std::ostringstream out;
  out << "backup_stats=v1.0-rc4\n";
  out << "backup_dir=" << backup_dir.generic_string() << "\n";
  out << "backup_files=" << count_files(backup_dir) << "\n";
  out << "backup_bytes=" << count_bytes(backup_dir) << "\n";
  out << "wal_archive_files=" << count_files(root_ / "wal" / "archive") << "\n";
  out << "wal_archive_bytes=" << count_bytes(root_ / "wal" / "archive") << "\n";
  out << "restore_ops_files=" << count_files(restore_ops) << "\n";
  out << "restore_ops_bytes=" << count_bytes(restore_ops) << "\n";
  out << "chain_catalog_present=" << (std::filesystem::exists(backup_dir / "chain-catalog.v4") ? "true" : "false") << "\n";
  out << "pitr_status_available=true\n";
  out << "restore_journal_available=" << (std::filesystem::exists(restore_ops / "PRISMDB_RESTORE_JOURNAL_V5") ? "true" : "false");
  return out.str();
}

std::string Database::health_check() const {
  const bool wal_ok = wal_.verify();
  const bool audit_ok = audit_.verify();
  const bool integrity_ok = verify_integrity();
  const bool auth_ready = !auth_.users().empty();
  const bool no_interrupted = wal_.transaction_summary().interrupted_commit_intents.empty();
  const bool ready = wal_ok && audit_ok && integrity_ok && no_interrupted;
  const bool safe_to_operate = ready && !in_transaction_ && pending_.empty();
  std::ostringstream out;
  out << "health_check=v1.0-rc4\n";
  out << "ready=" << (ready ? "true" : "false") << "\n";
  out << "safe_to_operate=" << (safe_to_operate ? "true" : "false") << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit_chain=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "integrity=" << (integrity_ok ? "pass" : "fail") << "\n";
  out << "auth_initialized=" << (auth_ready ? "true" : "false") << "\n";
  out << "auth_enforcement=" << (auth_ready ? "enabled" : "bootstrap") << "\n";
  out << "active_transaction=" << (in_transaction_ ? "true" : "false") << "\n";
  out << "pending_mutations=" << pending_.size() << "\n";
  out << "interrupted_commit_intents=" << wal_.transaction_summary().interrupted_commit_intents.size() << "\n";
  out << "recommended_action=" << (ready ? "none" : "run check database; wal replay verify; auth policy status;");
  return out.str();
}
}
