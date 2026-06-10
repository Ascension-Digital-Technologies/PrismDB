#include "cli/shell.hpp"
#include "core/database.hpp"
#include "runtime/error.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace prism;

static void require_true(bool ok, const std::string& msg) {
  if (!ok) throw std::runtime_error(msg);
}

static void require_contains(const std::string& text, const std::string& needle, const std::string& msg) {
  if (text.find(needle) == std::string::npos) throw std::runtime_error(msg + " missing=" + needle + " got=" + text);
}

static std::filesystem::path temp_root(const std::string& name) {
  auto root = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  return root;
}

static void transaction_visibility_and_rollback() {
  auto root = temp_root("prismdb-prod-tx-visibility-v54");
  Database db(root);
  db.open();
  Shell sh(db);
  sh.eval("table accounts { id int primary; owner string index; balance decimal; };");
  sh.eval("begin;");
  sh.eval("insert accounts { id: 1; owner: \"committed\"; balance: 100.00; };");
  sh.eval("commit;");
  sh.eval("begin;");
  sh.eval("insert accounts { id: 2; owner: \"rollback\"; balance: 200.00; };");
  sh.eval("rollback;");
  require_true(sh.eval("select accounts where id >= 1;").rows.size() == 1, "rollback leaked staged write");
  require_contains(sh.eval("transaction status;").message, "deadlock_detector=wait-for-graph-v1", "transaction status should expose deadlock detector");
  std::filesystem::remove_all(root);
}

static void savepoint_and_recovery_preflight() {
  auto root = temp_root("prismdb-prod-tx-savepoint-v54");
  Database db(root);
  db.open();
  Shell sh(db);
  sh.eval("table ledger { id int primary; memo string index; amount decimal; };");
  sh.eval("begin;");
  sh.eval("insert ledger { id: 1; memo: \"base\"; amount: 10.00; };");
  sh.eval("savepoint before_extra;");
  sh.eval("insert ledger { id: 2; memo: \"extra\"; amount: 20.00; };");
  sh.eval("rollback to before_extra;");
  sh.eval("commit;");
  require_true(sh.eval("select ledger where id >= 1;").rows.size() == 1, "savepoint rollback failed");
  require_contains(sh.eval("transaction preflight;").message, "safe_to_begin=true", "transaction preflight should allow next transaction");
  require_contains(sh.eval("health check;").message, "safe_to_operate=true", "health check should be safe after transaction workflow");
  std::filesystem::remove_all(root);
}

static void concurrent_open_close_smoke() {
  auto root = temp_root("prismdb-prod-concurrent-smoke-v54");
  {
    Database db(root);
    db.open();
    Shell sh(db);
    sh.eval("table items { id int primary; name string index; qty int; };");
    sh.eval("insert items { id: 1; name: \"one\"; qty: 1; };");
  }
  std::vector<std::thread> threads;
  std::vector<std::string> failures(4);
  for (int i = 0; i < 4; ++i) {
    threads.emplace_back([&, i] {
      try {
        Database db(root);
        db.open();
        Shell sh(db);
        auto rows = sh.eval("select items where id == 1;").rows.size();
        if (rows != 1) failures[static_cast<size_t>(i)] = "unexpected row count";
      } catch (const std::exception& e) {
        failures[static_cast<size_t>(i)] = e.what();
      }
    });
  }
  for (auto& t : threads) t.join();
  for (const auto& f : failures) require_true(f.empty(), "concurrent read smoke failed: " + f);
  std::filesystem::remove_all(root);
}

int main() {
  try {
    transaction_visibility_and_rollback();
    savepoint_and_recovery_preflight();
    concurrent_open_close_smoke();
    std::cout << "production transaction/concurrency gate passed\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "production transaction/concurrency gate failed: " << e.what() << "\n";
    return 1;
  }
}
