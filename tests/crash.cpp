#include "core/database.hpp"
#include "query/executor.hpp"
#include "query/lexer.hpp"
#include "query/parser.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace prism;

namespace {
std::filesystem::path make_root(const std::string& name) {
  auto p = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(p);
  std::filesystem::create_directories(p);
  return p;
}

void run(Database& db, const std::string& source) {
  Lexer lx(source);
  Parser parser(lx.lex());
  auto statements = parser.parse_all();
  Executor ex(db);
  for (auto& st : statements) ex.execute(*st);
}

void assert_true(bool ok, const std::string& msg) {
  if (!ok) {
    std::cerr << msg << "\n";
    std::exit(10);
  }
}

uint64_t select_count(Database& db, const std::string& q) {
  Lexer lx(q);
  Parser parser(lx.lex());
  auto statements = parser.parse_all();
  Executor ex(db);
  uint64_t rows = 0;
  for (auto& st : statements) rows += static_cast<uint64_t>(ex.execute(*st).rows.size());
  return rows;
}

void missing_index_recovery() {
  auto root = make_root("prismdb-crash-index-v049");
  {
    Database db(root);
    db.open();
    run(db, "table users { id int primary; name string index; balance decimal; };"
            "insert users { id: 1; name: \"A\"; balance: 1.0; };"
            "insert users { id: 2; name: \"B\"; balance: 2.0; };");
    assert_true(db.verify_integrity(), "initial integrity failed");
  }
  auto index_dir = root / "indexes";
  if (std::filesystem::exists(index_dir)) std::filesystem::remove_all(index_dir);
  {
    Database db(root);
    db.open();
    auto report = db.recover();
    (void)report;
    assert_true(db.verify_integrity(), "integrity failed after missing-index recovery");
    assert_true(select_count(db, "select users where id == 1;") == 1, "indexed lookup failed after recovery");
  }
}

void interrupted_commit_intent_hidden() {
  auto root = make_root("prismdb-crash-tx-v049");
  {
    Database db(root);
    db.open();
    run(db, "table users { id int primary; name string index; balance decimal; };"
            "begin; insert users { id: 1; name: \"Committed\"; balance: 5.0; }; commit;");
  }

  // Simulate a crash after intent by creating an incomplete lifecycle record in the WAL.
  std::ofstream wal(root / "database.wal", std::ios::app | std::ios::binary);
  wal << "tx_commit_intent simulated_crash_tx\n";
  wal.close();

  {
    Database db(root);
    db.open();
    auto report = db.recover();
    assert_true(report.find("interrupted_commit_intents") != std::string::npos, "recovery did not report commit-intent scan");
    assert_true(select_count(db, "select users where id == 1;") == 1, "committed row was lost after interrupted intent simulation");
  }
}

void compaction_interruption_repair_surface() {
  auto root = make_root("prismdb-crash-compact-v049");
  {
    Database db(root);
    db.open();
    run(db, "table users { id int primary; name string index; balance decimal; };"
            "insert users { id: 1; name: \"A\"; balance: 1.0; };"
            "insert users { id: 2; name: \"B\"; balance: 2.0; };"
            "update users where id == 2 { balance: 9.0; };"
            "delete users where id == 1;"
            "compact users;");
    assert_true(select_count(db, "select users;") == 1, "unexpected rows after compaction setup");
  }
  // Simulate a stale temporary artifact from a failed compaction; recovery should not be confused by it.
  std::ofstream tmp(root / "users.tbl.compacting", std::ios::binary);
  tmp << "partial compact artifact";
  tmp.close();
  {
    Database db(root);
    db.open();
    db.recover();
    assert_true(db.verify_integrity(), "integrity failed with stale compaction artifact");
    assert_true(select_count(db, "select users where id == 2;") == 1, "live row missing after stale compaction artifact");
  }
}
}

int main() {
  missing_index_recovery();
  interrupted_commit_intent_hidden();
  compaction_interruption_repair_surface();
  std::cout << "prismdb crash simulation foundation passed\n";
  return 0;
}
