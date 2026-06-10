#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace prismdb::mysql {

struct MigrationOptions {
  std::filesystem::path input;
  std::filesystem::path output;
  std::string database{"prismdb"};
  std::string table;
  std::string format{"sql"};
  std::size_t batch_size{1000};
  bool schema_only{false};
  bool data_only{false};
  bool dry_run{false};
};

struct MigrationReport {
  bool ok{true};
  std::string message;
  std::size_t statements{0};
  std::size_t tables{0};
  std::size_t rows{0};
  std::vector<std::string> warnings;
};

MigrationReport mysql_import_sql(const MigrationOptions& options);
MigrationReport mysql_export_sql(const MigrationOptions& options);
std::string render_migration_report(const MigrationReport& report);

} // namespace prismdb::mysql
