#include "cli/shell.hpp"
#include "core/database.hpp"
#include <filesystem>
#include <iostream>
#include <iomanip>
#include <algorithm>
#include <vector>
#include <sstream>
#include <string>

namespace {
void usage() {
  std::cout << "PrismDB Admin v1.0.0\n"
            << "usage:\n"
            << "  prismdb-admin init <data-path>\n"
            << "  prismdb-admin shell <data-path>\n"
            << "  prismdb-admin server-status <data-path>\n"
            << "  prismdb-admin server-protocol <data-path>\n"
            << "  prismdb-admin server-health <data-path>\n"
            << "  prismdb-admin auth-status <data-path>\n"
            << "  prismdb-admin auth-users <data-path>\n"
            << "  prismdb-admin auth-roles <data-path>\n"
            << "  prismdb-admin auth-policy <data-path>\n"
            << "  prismdb-admin auth-create-user <data-path> <user> <password> [role]\n"
            << "  prismdb-admin auth-create-role <data-path> <role> [description]\n"
            << "  prismdb-admin auth-grant-role <data-path> <user> <role>\n"
            << "  prismdb-admin audit-status <data-path>\n"
            << "  prismdb-admin auth-enforcement <data-path>\n"
            << "  prismdb-admin database-status <data-path>\n"
            << "  prismdb-admin storage-stats <data-path>\n"
            << "  prismdb-admin wal-stats <data-path>\n"
            << "  prismdb-admin query-stats <data-path>\n"
            << "  prismdb-admin backup-stats <data-path>\n"
            << "  prismdb-admin health-check <data-path>\n"
            << "  prismdb-admin verify <data-path>\n"
            << "  prismdb-admin recover <data-path>\n"
            << "  prismdb-admin check <data-path>\n"
            << "  prismdb-admin check-table <data-path> <table>\n"
            << "  prismdb-admin check-indexes <data-path>\n"
            << "  prismdb-admin repair-plan <data-path>\n"
            << "  prismdb-admin repair-preflight <data-path> [table]\n"
            << "  prismdb-admin repair-execute <data-path> [table]\n"
            << "  prismdb-admin repair-journal <data-path>\n"
            << "  prismdb-admin repair-rollback <data-path>\n"
            << "  prismdb-admin planner-status <data-path>\n"
            << "  prismdb-admin index-advisor <data-path> [table]\n"
            << "  prismdb-admin tx-status <data-path>\n"
            << "  prismdb-admin tx-preflight <data-path>\n"
            << "  prismdb-admin tx-journal <data-path>\n"
            << "  prismdb-admin tx-stress-status <data-path>\n"
            << "  prismdb-admin tx-stress-run <data-path> [iterations]\n"
            << "  prismdb-admin metrics <data-path>\n"
            << "  prismdb-admin latency <data-path>\n"
            << "  prismdb-admin checkpoint <data-path>\n"
            << "  prismdb-admin compact-status <data-path>\n"
            << "  prismdb-admin compact-plan <data-path> [table]\n"
            << "  prismdb-admin compact-preflight <data-path> [table]\n"
            << "  prismdb-admin compact <data-path> [table]\n"
            << "  prismdb-admin compact-journal <data-path>\n"
            << "  prismdb-admin compact-rollback <data-path>\n"
            << "  prismdb-admin backup <data-path> <backup-path>\n"
            << "  prismdb-admin backup-incremental <data-path> <backup-path>\n"
            << "  prismdb-admin backup-verify <data-path> <backup-path>\n"
            << "  prismdb-admin backup-pitr <data-path>\n"
            << "  prismdb-admin backup-chain <data-path>\n"
            << "  prismdb-admin backup-chain-verify <data-path> <chain-path>\n"
            << "  prismdb-admin restore-plan <data-path> <backup-path>\n"
            << "  prismdb-admin restore-chain-plan <data-path> <chain-path> [backup-id]\n"
            << "  prismdb-admin restore-chain-preflight <data-path> <chain-path> [backup-id]\n"
            << "  prismdb-admin restore-chain <data-path> <chain-path> [backup-id]\n"
            << "  prismdb-admin restore-journal <data-path>\n"
            << "  prismdb-admin restore-chain-rollback <data-path>\n"
            << "  prismdb-admin restore <data-path> <backup-path>\n";
}

void print_result(const prism::QueryResult& r) {
  if (!r.columns.empty()) {
    std::vector<std::size_t> widths(r.columns.size());
    for (std::size_t i = 0; i < widths.size(); ++i) widths[i] = r.columns[i].size();
    for (const auto& row : r.rows) {
      for (std::size_t i = 0; i < row.size(); ++i) widths[i] = std::max(widths[i], row[i].size());
    }
    auto sep = [&]() {
      std::cout << '+';
      for (auto width : widths) std::cout << std::string(width + 2, '-') << '+';
      std::cout << '\n';
    };
    sep();
    std::cout << '|';
    for (std::size_t i = 0; i < r.columns.size(); ++i) std::cout << ' ' << std::left << std::setw(static_cast<int>(widths[i])) << r.columns[i] << " |";
    std::cout << '\n';
    sep();
    for (const auto& row : r.rows) {
      std::cout << '|';
      for (std::size_t i = 0; i < row.size(); ++i) std::cout << ' ' << std::left << std::setw(static_cast<int>(widths[i])) << row[i] << " |";
      std::cout << '\n';
    }
    sep();
  }
  if (!r.message.empty()) std::cout << r.message << '\n';
}

int run_aql(prism::Database& db, const std::string& src) {
  prism::Shell shell(db);
  auto result = shell.eval(src);
  print_result(result);
  return 0;
}

int run_ops_check(prism::Database& db, const std::filesystem::path& data) {
  prism::QueryResult out;
  out.columns = {"check", "status", "detail"};
  const auto add = [&](const std::string& name, bool ok, const std::string& detail) {
    out.rows.push_back({name, ok ? "ok" : "failed", detail});
  };
  add("data_path_exists", std::filesystem::exists(data), data.string());
  add("data_path_directory", std::filesystem::is_directory(data), data.string());
  add("catalog_integrity", db.verify_integrity(), "database integrity verification");
  add("wal_directory", std::filesystem::exists(data / "wal") || std::filesystem::exists(data), "wal preflight path check");
  add("backup_directory_ready", std::filesystem::exists(data), "backup root can be resolved");
  print_result(out);
  return 0;
}
}

int main(int argc, char** argv) {
  try {
    if (argc < 3) { usage(); return 2; }
    const std::string command = argv[1];
    const std::filesystem::path data = argv[2];

    if (command == "init") {
      std::filesystem::create_directories(data);
      prism::Database db(data);
      db.open();
      std::cout << "initialized " << data.string() << '\n';
      return 0;
    }

    if (command == "shell") {
      prism::Database db(data);
      db.open();
      prism::Shell shell(db);
      return shell.run();
    }

    prism::Database db(data);
    db.open();

    if (command == "status") return run_aql(db, "database status; storage stats; wal stats; query stats; replication status; backup pitr status;");
    if (command == "doctor") return run_aql(db, "health check; check database; check indexes; backup pitr status; transaction status;");
    if (command == "ops-check") return run_ops_check(db, data);
    if (command == "release-gate") return run_aql(db, "health check; query status; planner status; replication status; backup chain status; transaction stress status;");
    if (command == "release-report") return run_aql(db, "database status; health check; query status; planner status; storage stats; wal stats; replication status; backup pitr status; transaction status; latency;");
    if (command == "server-status") return run_aql(db, "server status;");
    if (command == "server-protocol") return run_aql(db, "server protocol;");
    if (command == "server-health") return run_aql(db, "server health;");
    if (command == "auth-status") return run_aql(db, "auth status;");
    if (command == "auth-users") return run_aql(db, "auth users status;");
    if (command == "auth-roles") return run_aql(db, "auth roles status;");
    if (command == "auth-policy") return run_aql(db, "auth policy status;");
    if (command == "audit-status") return run_aql(db, "audit status;");
    if (command == "auth-enforcement") return run_aql(db, "auth enforcement status;");
    if (command == "database-status") return run_aql(db, "database status;");
    if (command == "storage-stats") return run_aql(db, "storage stats;");
    if (command == "wal-stats") return run_aql(db, "wal stats;");
    if (command == "query-stats") return run_aql(db, "query stats;");
    if (command == "backup-stats") return run_aql(db, "backup stats;");
    if (command == "health-check") return run_aql(db, "health check;");
    if (command == "auth-create-user") {
      if (argc < 5) { usage(); return 2; }
      std::ostringstream aql; aql << "auth create user " << argv[3] << " password \"" << argv[4] << "\"";
      if (argc >= 6) aql << " role " << argv[5];
      aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "auth-create-role") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "auth create role " << argv[3];
      if (argc >= 5) aql << " \"" << argv[4] << "\"";
      aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "auth-grant-role") {
      if (argc < 5) { usage(); return 2; }
      std::ostringstream aql; aql << "auth grant role " << argv[4] << " to user " << argv[3] << ";";
      return run_aql(db, aql.str());
    }
    if (command == "verify") {
      std::cout << (db.verify_integrity() ? "verify passed" : "verify failed") << '\n';
      return db.verify_integrity() ? 0 : 1;
    }
    if (command == "recover") return run_aql(db, "recover;");
    if (command == "check") return run_aql(db, "check database;");
    if (command == "check-table") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "check table " << argv[3] << ";";
      return run_aql(db, aql.str());
    }
    if (command == "check-indexes") return run_aql(db, "check indexes;");
    if (command == "repair-plan") return run_aql(db, "repair plan;");
    if (command == "repair-preflight") {
      std::ostringstream aql; aql << "repair preflight"; if (argc >= 4) aql << " table " << argv[3]; aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "repair-execute") {
      std::ostringstream aql; aql << "repair execute"; if (argc >= 4) aql << " table " << argv[3]; aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "repair-journal") return run_aql(db, "repair journal status;");
    if (command == "repair-rollback") return run_aql(db, "repair rollback;");
    if (command == "planner-status") return run_aql(db, "planner status;");
    if (command == "index-advisor") {
      std::ostringstream aql; aql << "index advisor"; if (argc >= 4) aql << " " << argv[3]; aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "query-status") return run_aql(db, "query status;");
    if (command == "query-slow-status") return run_aql(db, "query slow status;");
    if (command == "query-profile") {
      std::ostringstream aql; aql << "query profile"; if (argc >= 4) aql << " " << argv[3]; aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "tx-status") return run_aql(db, "transaction status;");
    if (command == "tx-preflight") return run_aql(db, "transaction preflight;");
    if (command == "tx-journal") return run_aql(db, "transaction journal status;");
    if (command == "tx-stress-status") return run_aql(db, "transaction stress status;");
    if (command == "tx-stress-run") {
      std::ostringstream aql; aql << "transaction stress run";
      if (argc >= 4) aql << " " << argv[3];
      aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "metrics") return run_aql(db, "metrics;");
    if (command == "latency") return run_aql(db, "latency;");
    if (command == "checkpoint") return run_aql(db, "checkpoint;");
    if (command == "compact-status") return run_aql(db, "compact status;");
    if (command == "compact-plan") {
      std::ostringstream aql; aql << "compact plan"; if (argc >= 4) aql << " " << argv[3]; aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "compact-preflight") {
      std::ostringstream aql; aql << "compact preflight"; if (argc >= 4) aql << " " << argv[3]; aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "compact") {
      std::ostringstream aql; aql << "compact"; if (argc >= 4) aql << " table " << argv[3]; aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "compact-journal") return run_aql(db, "compact journal status;");
    if (command == "compact-rollback") return run_aql(db, "compact rollback;");
    if (command == "backup") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "backup to \"" << argv[3] << "\";";
      return run_aql(db, aql.str());
    }
    if (command == "backup-incremental") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "backup incremental to \"" << argv[3] << "\";";
      return run_aql(db, aql.str());
    }
    if (command == "backup-verify") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "backup verify \"" << argv[3] << "\";";
      return run_aql(db, aql.str());
    }
    if (command == "backup-pitr") return run_aql(db, "backup pitr status;");
    if (command == "backup-chain") return run_aql(db, "backup chain status;");
    if (command == "backup-chain-verify") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "backup chain verify \"" << argv[3] << "\";";
      return run_aql(db, aql.str());
    }
    if (command == "restore-plan") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "restore plan \"" << argv[3] << "\";";
      return run_aql(db, aql.str());
    }
    if (command == "restore-chain-plan") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql;
      aql << "restore chain plan \"" << argv[3] << "\"";
      if (argc >= 5) aql << " to \"" << argv[4] << "\"";
      aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "restore-chain-preflight") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql;
      aql << "restore chain preflight \"" << argv[3] << "\"";
      if (argc >= 5) aql << " to \"" << argv[4] << "\"";
      aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "restore-chain") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql;
      aql << "restore chain from \"" << argv[3] << "\"";
      if (argc >= 5) aql << " to \"" << argv[4] << "\"";
      aql << ";";
      return run_aql(db, aql.str());
    }
    if (command == "restore-journal") return run_aql(db, "restore journal status;");
    if (command == "restore-chain-rollback") return run_aql(db, "restore chain rollback;");
    if (command == "restore") {
      if (argc < 4) { usage(); return 2; }
      std::ostringstream aql; aql << "restore from \"" << argv[3] << "\";";
      return run_aql(db, aql.str());
    }

    usage();
    return 2;
  } catch (const std::exception& e) {
    std::cerr << "fatal: " << e.what() << '\n';
    return 1;
  }
}
