#include "mysql/bridge.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace {
std::string arg_value(int argc, char** argv, const std::string& name, const std::string& fallback = {}) {
  for (int i = 1; i + 1 < argc; ++i) if (argv[i] == name) return argv[i + 1];
  return fallback;
}

bool has_arg(int argc, char** argv, const std::string& name) {
  for (int i = 1; i < argc; ++i) if (argv[i] == name) return true;
  return false;
}

prismdb::mysql::SyncDirection parse_direction(const std::string& value) {
  if (value == "push") return prismdb::mysql::SyncDirection::PushToMysql;
  if (value == "both") return prismdb::mysql::SyncDirection::Bidirectional;
  return prismdb::mysql::SyncDirection::PullFromMysql;
}
} // namespace

int main(int argc, char** argv) {
  if (has_arg(argc, argv, "--help")) {
    std::cout << "Usage: prismdb-mysql-bridge --mysql-dsn <dsn> [--direction pull|push|both] [--live] [--apply]\n";
    return 0;
  }
  prismdb::mysql::BridgeConfig config;
  config.mysql_dsn = arg_value(argc, argv, "--mysql-dsn", std::getenv("PRISMDB_MYSQL_DSN") ? std::getenv("PRISMDB_MYSQL_DSN") : "");
  config.prismdb_data = arg_value(argc, argv, "--data", "data");
  config.direction = parse_direction(arg_value(argc, argv, "--direction", "pull"));
  config.once = !has_arg(argc, argv, "--live");
  config.dry_run = !has_arg(argc, argv, "--apply");

  do {
    const auto status = prismdb::mysql::run_bridge_once(config);
    std::cout << "status: " << (status.ok ? "ok" : "failed") << '\n'
              << "mode: " << status.mode << '\n'
              << "checkpoint: " << status.checkpoint << '\n'
              << "message: " << status.message << '\n';
    if (!status.ok) return 1;
    if (!config.once) std::this_thread::sleep_for(config.poll_interval);
  } while (!config.once);
  return 0;
}
