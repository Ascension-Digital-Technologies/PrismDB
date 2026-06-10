#include "cli/shell.hpp"
#include "core/database.hpp"
#include "runtime/error.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

static void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}

static void require_contains(const std::string& text, const std::string& needle, const char* message) {
  if (text.find(needle) == std::string::npos) throw std::runtime_error(message);
}

static std::string extract_backup_id(const std::string& message) {
  const std::string key = "backup_id=";
  const auto pos = message.find(key);
  if (pos == std::string::npos) return {};
  const auto begin = pos + key.size();
  auto end = message.find(' ', begin);
  if (end == std::string::npos) end = message.size();
  return message.substr(begin, end - begin);
}

int main() {
  auto root = std::filesystem::temp_directory_path() / "prismdb_conformance_test";
  std::filesystem::remove_all(root);
  prism::Database db(root);
  db.open();
  prism::Shell sh(db);

  // Auth/admin bootstrap and secure-by-default permissions.
  require_contains(sh.eval("auth create user admin password \"change-me-strong\" role admin;").message, "created user", "admin user should be created");
  require_contains(sh.eval("auth login admin password \"change-me-strong\";").message, "accepted", "admin login should work");

  // DDL, DML, indexes, range scans, and order-by.
  sh.eval("table users { id int primary; name string index; email string unique; balance decimal encrypted; }");
  sh.eval("insert users { id: 1; name: \"Mario\"; email: \"mario@example.com\"; balance: 250.50; }");
  sh.eval("insert users { id: 2; name: \"Alice\"; email: \"alice@example.com\"; balance: 50.00; }");
  require(sh.eval("select users where id == 1;").rows.size() == 1, "indexed equality should return one row");
  require(sh.eval("select users where id >= 1;").rows.size() == 2, "indexed range should return two rows");
  require(sh.eval("select users order by name desc;").rows.size() == 2, "ordered scan should return rows");

  // Updates/deletes and transaction visibility.
  sh.eval("begin;");
  sh.eval("insert users { id: 3; name: \"Commit\"; email: \"commit@example.com\"; balance: 300.00; }");
  sh.eval("commit;");
  sh.eval("begin;");
  sh.eval("insert users { id: 4; name: \"Rollback\"; email: \"rollback@example.com\"; balance: 400.00; }");
  sh.eval("rollback;");
  require(sh.eval("select users where id >= 1;").rows.size() == 3, "rollback should not leak inserted row");
  sh.eval("update users where id == 1 { balance: 999.25; };");
  require(sh.eval("select users where balance > 900;").rows.size() == 1, "update should create visible new version");
  sh.eval("delete users where id == 2;");
  require(sh.eval("select users where id >= 1;").rows.size() == 2, "delete tombstone should hide row");

  // Optimizer/vector/metrics/reporting command surface.
  require(sh.eval("explain analyze select users where balance > 100;").rows.size() >= 8, "explain analyze should include plan/stat rows");
  require_contains(sh.eval("vector status;").message, "vector_chunks", "vector status should expose scan stats");
  require_contains(sh.eval("metrics;").message, "p95_query_us", "metrics should include percentile estimates");
  require_contains(sh.eval("latency;").message, "select_p99_us<=", "latency should include per-category p99 estimates");
  require_contains(sh.eval("database status;").message, "database_status=v1.0-rc4", "database status should work");
  require_contains(sh.eval("storage stats;").message, "storage_stats=v1.0-rc4", "storage stats should work");
  require_contains(sh.eval("wal stats;").message, "wal_stats=v1.0-rc4", "wal stats should work");
  require_contains(sh.eval("query stats;").message, "query_stats=v1.0.0", "query stats should work");
  require_contains(sh.eval("backup stats;").message, "backup_stats=v1.0-rc4", "backup stats should work");
  require_contains(sh.eval("health check;").message, "health_check=v1.0-rc4", "health check should work");

  // Cache/Redis-style structures.
  sh.eval("cache set \"session:1\" \"abc\" ttl 60;");
  require(sh.eval("cache get \"session:1\";").rows.size() == 1, "cache get should return string value");
  sh.eval("cache list push jobs \"task1\";");
  require(sh.eval("cache list pop jobs;").rows.size() == 1, "cache list pop should return pushed item");
  sh.eval("cache setadd online \"mario\";");
  require(sh.eval("cache sethas online \"mario\";").rows.size() == 1, "cache set membership should work");
  sh.eval("cache zadd leaderboard 100 \"Mario\";");
  require(sh.eval("cache zrange leaderboard 0 10;").rows.size() == 1, "cache sorted set range should work");
  sh.eval("cache stream add events \"login\";");
  require(sh.eval("cache stream read events;").rows.size() == 1, "cache stream read should return entries");

  // Maintenance/admin paths.
  require_contains(sh.eval("checkpoint;").message, "checkpoint", "checkpoint command should run");
  require_contains(sh.eval("recover;").message, "recovery", "recover command should run");
  require_contains(sh.eval("compact status;").message, "compaction_engine=v0.97", "compact status should report v0.97 engine");
  require_contains(sh.eval("planner status;").message, "planner_status=v1.0.0", "planner status should work");
  require_contains(sh.eval("index advisor users;").message, "index_advisor=v0.98", "index advisor should work");
  require_contains(sh.eval("query status;").message, "query_engine=v1.0.0", "query status should work");
  require_contains(sh.eval("query profile users;").message, "query_profile=v1.0.0", "query profile should work");
  require_contains(sh.eval("query slow status;").message, "slow_query_status=v1.0.0", "query slow status should work");
  require_contains(sh.eval("server status;").message, "server_status=v0.99", "server status should work");
  require_contains(sh.eval("server protocol;").message, "wire_version=2", "server protocol should work");
  require_contains(sh.eval("server health;").message, "server_health=v0.99", "server health should work");
  require(sh.eval("select users order by id asc limit 1;").rows.size() == 1, "limit should cap rows");
  require_contains(sh.eval("transaction status;").message, "transaction_status=v0.97", "transaction status should work");
  require_contains(sh.eval("transaction preflight;").message, "transaction_preflight=v0.97", "transaction preflight should work");
  require_contains(sh.eval("transaction journal status;").message, "transaction_journal=v0.97", "transaction journal should work");
  require_contains(sh.eval("transaction stress status;").message, "transaction_stress_status=v1.0-rc4", "transaction stress status should work");
  require_contains(sh.eval("transaction stress run 4;").message, "transaction_stress_run=v1.0-rc4", "transaction stress run should work");
  require_contains(sh.eval("auth enforcement status;").message, "auth_enforcement=v1.0-rc4", "auth enforcement status should work");
  require_contains(sh.eval("compact plan users;").message, "compaction_plan=v0.97", "compact plan should work");
  require_contains(sh.eval("compact journal status;").message, "compact_journal=v0.97", "compact journal should work");
  require_contains(sh.eval("compact preflight users;").message, "safe_to_execute=true", "compact preflight should approve safe compaction");
  require(!sh.eval("compact users;").message.empty(), "compact users should compact table");
  require_contains(sh.eval("worker status;").message, "workers", "worker status should report worker state");

  // Import/export/backup/migration command surface.
  const auto csv = (root / "users.csv").string();
  const auto chain_root = root.parent_path() / "prismdb_conformance_chain_v87";
  const auto backup = (chain_root / "full-001").string();
  std::filesystem::remove_all(chain_root);
  require_contains(sh.eval("export users to \"" + csv + "\";").message, "exported", "CSV export should work");
  const auto full_backup = sh.eval("backup to \"" + backup + "\";");
  require_contains(full_backup.message, "backup", "backup should work");
  const auto full_backup_id = extract_backup_id(full_backup.message);
  require(!full_backup_id.empty(), "full backup should report backup_id");
  require_contains(sh.eval("backup verify \"" + backup + "\";").message, "passed", "backup verify should work");
  require_contains(sh.eval("restore plan \"" + backup + "\";").message, "restore_plan=v0.84", "restore plan should work");
  const auto incremental = (chain_root / "inc-002").string();
  const auto incremental_result = sh.eval("backup incremental to \"" + incremental + "\";");
  require_contains(incremental_result.message, "version=3", "incremental backup should work");
  const auto incremental_backup_id = extract_backup_id(incremental_result.message);
  require(!incremental_backup_id.empty(), "incremental backup should report backup_id");
  require_contains(sh.eval("backup pitr status;").message, "pitr=v0.84", "PITR status should work");
  require_contains(sh.eval("backup chain status;").message, "backup_chain=v0.89", "backup chain status should work");
  require_contains(sh.eval("backup chain verify \"" + chain_root.string() + "\";").message, "backup_chain_verify=v0.89", "backup chain verify should work");
  require_contains(sh.eval("restore chain plan \"" + chain_root.string() + "\";").message, "restore_chain_plan=v0.89", "restore chain plan should work");
  require_contains(sh.eval("restore chain preflight \"" + chain_root.string() + "\";").message, "restore_chain_preflight=v0.89", "restore chain preflight should work");
  require_contains(sh.eval("restore chain plan \"" + chain_root.string() + "\" to \"" + full_backup_id + "\";").message, "target_backup_id=" + full_backup_id, "targeted full chain plan should work");
  const auto restore_target = root.parent_path() / "prismdb_conformance_restore_target";
  std::filesystem::remove_all(restore_target);
  prism::Database restore_db(restore_target);
  restore_db.open();
  prism::Shell restore_sh(restore_db);
  require_contains(restore_sh.eval("restore chain from \"" + chain_root.string() + "\" to \"" + incremental_backup_id + "\";").message, "version=0.89", "restore chain execution should work");
  require_contains(restore_sh.eval("restore journal status;").message, "restore_journal=v0.89", "restore journal status should work");
  require_contains(restore_sh.eval("restore chain rollback;").message, "version=0.89", "restore chain rollback should work");
  require_contains(sh.eval("check database;").message, "database_integrity=v0.91", "database integrity check should work");
  require_contains(sh.eval("check table users;").message, "table_integrity=v0.91", "table integrity check should work");
  require_contains(sh.eval("check indexes;").message, "index_integrity=v0.91", "index integrity check should work");
  require_contains(sh.eval("repair plan;").message, "repair_plan=v0.91", "repair plan should work");
  require_contains(sh.eval("repair preflight;").message, "repair_preflight=v0.96", "repair preflight should work");
  require_contains(sh.eval("repair journal status;").message, "repair_journal=v0.97", "repair journal should work");
  require_contains(sh.eval("migration create add_users;").message, "migration", "migration create should work");
  require_contains(sh.eval("migration status;").message, "migrations", "migration status should work");

  // Permission denial check.
  sh.eval("auth create user analyst password \"analyst-pass\" role analyst;");
  require_contains(sh.eval("auth create role auditor \"audit only\";").message, "created role", "auth create role should work");
  require_contains(sh.eval("auth grant role auditor to user analyst;").message, "granted role", "auth grant role should work");
  sh.eval("auth grant role analyst to user analyst;");
  sh.eval("auth logout;");
  sh.eval("auth login analyst password \"analyst-pass\";");
  bool denied = false;
  try { sh.eval("select users;"); } catch (const prism::Error&) { denied = true; }
  require(denied, "analyst without grants should be denied");

  std::filesystem::remove_all(root);
  std::filesystem::remove_all(chain_root);
  std::filesystem::remove_all(restore_target);
  return 0;
}
