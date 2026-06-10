#include "mysql/binlog.hpp"
#include "mysql/import_export.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {
void usage() {
  std::cout << "Usage:\n"
            << "  prismdb-mysql-tool import --input dump.sql [--database prismdb] [--table name] [--schema-only|--data-only] [--batch-size 1000] [--format sql|csv|json] [--dry-run]\n"
            << "  prismdb-mysql-tool export --output dump.sql [--database prismdb] [--table name] [--schema-only|--data-only] [--batch-size 1000] [--format sql|csv|json] [--dry-run]\n"
            << "  prismdb-mysql-tool binlog-checkpoint [--file data/mysql-binlog.checkpoint]\n"
            << "  prismdb-mysql-tool binlog-init [--file data/mysql-binlog.checkpoint] [--binlog mysql-bin.000001] [--offset 4] [--gtid value]\n"
            << "  prismdb-mysql-tool binlog-advance [--file data/mysql-binlog.checkpoint] [--bytes 1] [--gtid value]\n"
            << "  prismdb-mysql-tool binlog-follow-once [--file data/mysql-binlog.checkpoint] [--database app] [--apply]\n"
            << "  prismdb-mysql-tool binlog-decode --input mock-events.txt\n";
}

bool has_arg(int argc, char** argv, const std::string& name) {
  for (int i = 0; i < argc; ++i) if (argv[i] == name) return true;
  return false;
}

std::string arg_value(int argc, char** argv, const std::string& name, const std::string& fallback = {}) {
  for (int i = 0; i + 1 < argc; ++i) if (argv[i] == name) return argv[i + 1];
  return fallback;
}
} // namespace

int main(int argc, char** argv) {
  if (argc < 2 || has_arg(argc, argv, "--help")) {
    usage();
    return argc < 2 ? 1 : 0;
  }
  const std::string command = argv[1];
  if (command == "import") {
    prismdb::mysql::MigrationOptions options;
    options.input = arg_value(argc, argv, "--input");
    options.database = arg_value(argc, argv, "--database", options.database);
    options.table = arg_value(argc, argv, "--table", options.table);
    options.format = arg_value(argc, argv, "--format", options.format);
    options.batch_size = static_cast<std::size_t>(std::stoull(arg_value(argc, argv, "--batch-size", "1000")));
    options.schema_only = has_arg(argc, argv, "--schema-only");
    options.data_only = has_arg(argc, argv, "--data-only");
    options.dry_run = has_arg(argc, argv, "--dry-run");
    const auto report = prismdb::mysql::mysql_import_sql(options);
    std::cout << prismdb::mysql::render_migration_report(report);
    return report.ok ? 0 : 1;
  }
  if (command == "export") {
    prismdb::mysql::MigrationOptions options;
    options.output = arg_value(argc, argv, "--output");
    options.database = arg_value(argc, argv, "--database", options.database);
    options.table = arg_value(argc, argv, "--table", options.table);
    options.format = arg_value(argc, argv, "--format", options.format);
    options.batch_size = static_cast<std::size_t>(std::stoull(arg_value(argc, argv, "--batch-size", "1000")));
    options.schema_only = has_arg(argc, argv, "--schema-only");
    options.data_only = has_arg(argc, argv, "--data-only");
    options.dry_run = has_arg(argc, argv, "--dry-run");
    const auto report = prismdb::mysql::mysql_export_sql(options);
    std::cout << prismdb::mysql::render_migration_report(report);
    return report.ok ? 0 : 1;
  }
  if (command == "binlog-checkpoint" || command == "binlog-status") {
    const auto file = arg_value(argc, argv, "--file", "data/mysql-binlog.checkpoint");
    const auto state = prismdb::mysql::read_binlog_checkpoint(file);
    std::cout << prismdb::mysql::render_binlog_state(state);
    return 0;
  }
  if (command == "binlog-init") {
    prismdb::mysql::BinlogPosition pos;
    pos.file = arg_value(argc, argv, "--binlog", pos.file);
    pos.offset = static_cast<std::uint64_t>(std::strtoull(arg_value(argc, argv, "--offset", "4").c_str(), nullptr, 10));
    pos.gtid = arg_value(argc, argv, "--gtid", "");
    prismdb::mysql::write_binlog_checkpoint(arg_value(argc, argv, "--file", "data/mysql-binlog.checkpoint"), pos);
    std::cout << "status: ok\nmessage: binlog checkpoint initialized\n";
    return 0;
  }
  if (command == "binlog-advance") {
    const auto file = arg_value(argc, argv, "--file", "data/mysql-binlog.checkpoint");
    auto state = prismdb::mysql::read_binlog_checkpoint(file);
    const auto bytes = static_cast<std::uint64_t>(std::strtoull(arg_value(argc, argv, "--bytes", "1").c_str(), nullptr, 10));
    const auto next = prismdb::mysql::advance_binlog_position(state.position, bytes, arg_value(argc, argv, "--gtid", ""));
    prismdb::mysql::write_binlog_checkpoint(file, next);
    std::cout << prismdb::mysql::render_binlog_state(prismdb::mysql::read_binlog_checkpoint(file));
    return 0;
  }
  if (command == "binlog-follow-once") {
    prismdb::mysql::BinlogConfig cfg;
    cfg.checkpoint_file = arg_value(argc, argv, "--file", cfg.checkpoint_file.string());
    cfg.database = arg_value(argc, argv, "--database", "");
    cfg.dry_run = !has_arg(argc, argv, "--apply");
    const auto state = prismdb::mysql::run_binlog_follower_once(cfg);
    std::cout << prismdb::mysql::render_binlog_state(state);
    return 0;
  }
  if (command == "binlog-decode") {
    const auto input = arg_value(argc, argv, "--input", "");
    const auto status = prismdb::mysql::decode_mock_row_events(input);
    std::cout << "status: " << (status.ok ? "ok" : "failed") << '\n' << "message: " << status.message << '\n';
    for (const auto& event : status.events) {
      std::cout << "event: " << event.type << " db=" << event.database << " table=" << event.table << " pos=" << event.position << " summary=" << event.summary << '\n';
    }
    return status.ok ? 0 : 1;
  }
  usage();
  return 1;
}
