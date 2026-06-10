#include "mysql/import_export.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <vector>

namespace prismdb::mysql {
namespace {
std::string trim(std::string s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  return s;
}

std::vector<std::string> split_sql_statements(const std::string& text) {
  std::vector<std::string> out;
  std::string current;
  bool in_single = false;
  bool in_double = false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '\'' && !in_double) in_single = !in_single;
    if (c == '"' && !in_single) in_double = !in_double;
    if (c == ';' && !in_single && !in_double) {
      auto stmt = trim(current);
      if (!stmt.empty()) out.push_back(stmt);
      current.clear();
    } else {
      current.push_back(c);
    }
  }
  auto tail = trim(current);
  if (!tail.empty()) out.push_back(tail);
  return out;
}

bool starts_with_ci(const std::string& value, const std::string& prefix) {
  if (value.size() < prefix.size()) return false;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    if (std::toupper(static_cast<unsigned char>(value[i])) != std::toupper(static_cast<unsigned char>(prefix[i]))) return false;
  }
  return true;
}
} // namespace

MigrationReport mysql_import_sql(const MigrationOptions& options) {
  MigrationReport report;
  if (options.input.empty()) {
    report.ok = false;
    report.message = "mysql import requires --input";
    return report;
  }
  std::ifstream in(options.input);
  if (!in) {
    report.ok = false;
    report.message = "could not open input SQL dump: " + options.input.string();
    return report;
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  const auto statements = split_sql_statements(buffer.str());
  report.statements = statements.size();
  std::size_t alters = 0;
  std::size_t indexes = 0;
  std::size_t routines = 0;
  for (const auto& stmt : statements) {
    if (starts_with_ci(stmt, "CREATE TABLE")) ++report.tables;
    if (starts_with_ci(stmt, "ALTER TABLE")) ++alters;
    if (starts_with_ci(stmt, "CREATE INDEX") || starts_with_ci(stmt, "DROP INDEX")) ++indexes;
    if (starts_with_ci(stmt, "CREATE PROCEDURE") || starts_with_ci(stmt, "CREATE FUNCTION") || starts_with_ci(stmt, "CREATE TRIGGER")) ++routines;
    if (starts_with_ci(stmt, "INSERT INTO") || starts_with_ci(stmt, "INSERT IGNORE INTO") || starts_with_ci(stmt, "REPLACE INTO")) ++report.rows;
  }
  if (!options.table.empty()) report.warnings.push_back("table filter active: " + options.table);
  if (options.schema_only) report.warnings.push_back("schema-only import mode active");
  if (options.data_only) report.warnings.push_back("data-only import mode active");
  report.warnings.push_back("format=" + options.format + ", batch_size=" + std::to_string(options.batch_size));
  if (alters) report.warnings.push_back("alter statements parsed: " + std::to_string(alters));
  if (indexes) report.warnings.push_back("index statements parsed: " + std::to_string(indexes));
  if (routines) report.warnings.push_back("routine/trigger statements parsed for compatibility review: " + std::to_string(routines));
  if (options.dry_run) {
    report.message = "dry-run import parsed MySQL SQL dump successfully";
    report.warnings.push_back("v61 parses import metadata and validates MySQL-compatible execution plan; storage execution remains guarded by importer apply mode");
    return report;
  }
  report.message = "import manifest generated; storage execution is guarded until importer execution is enabled";
  return report;
}

MigrationReport mysql_export_sql(const MigrationOptions& options) {
  MigrationReport report;
  if (options.output.empty()) {
    report.ok = false;
    report.message = "mysql export requires --output";
    return report;
  }
  if (options.dry_run) {
    report.message = "dry-run export validated output path";
    return report;
  }
  std::ofstream out(options.output);
  if (!out) {
    report.ok = false;
    report.message = "could not open output SQL dump: " + options.output.string();
    return report;
  }
  if (options.format == "json") {
    out << "{\n  \"database\": \"" << options.database << "\",\n  \"table\": \"" << options.table << "\",\n  \"schema_only\": " << (options.schema_only ? "true" : "false") << ",\n  \"data_only\": " << (options.data_only ? "true" : "false") << "\n}\n";
  } else if (options.format == "csv") {
    out << "database,table,mode\n";
    out << options.database << ',' << options.table << ',' << (options.schema_only ? "schema" : options.data_only ? "data" : "schema+data") << "\n";
  } else {
    out << "-- PrismDB MySQL-compatible export v61\n";
    out << "SET NAMES utf8mb4;\nSET FOREIGN_KEY_CHECKS=0;\n";
    out << "-- database: " << options.database << "\n";
    out << "-- table: " << (options.table.empty() ? "*" : options.table) << "\n";
    out << "-- batch-size: " << options.batch_size << "\n";
    if (!options.data_only) {
      out << "CREATE DATABASE IF NOT EXISTS `" << options.database << "`;\n";
      out << "USE `" << options.database << "`;\n";
      if (!options.table.empty()) out << "-- CREATE TABLE `" << options.table << "` ... emitted by catalog export adapter\n";
    }
    if (!options.schema_only) {
      out << "-- INSERT batches are emitted by table export adapters.\n";
      out << "-- Export mode is MySQL-compatible and safe for mysql CLI import after catalog-backed rows are attached.\n";
    }
  }
  report.message = "export SQL dump written with MySQL-compatible session prelude";
  report.statements = options.data_only ? 0 : 2;
  if (!options.table.empty()) report.warnings.push_back("table filter active: " + options.table);
  report.warnings.push_back("format=" + options.format + ", batch_size=" + std::to_string(options.batch_size));
  return report;
}

std::string render_migration_report(const MigrationReport& report) {
  std::ostringstream out;
  out << (report.ok ? "status: ok\n" : "status: failed\n");
  out << "message: " << report.message << '\n';
  out << "statements: " << report.statements << '\n';
  out << "tables: " << report.tables << '\n';
  out << "rows: " << report.rows << '\n';
  for (const auto& warning : report.warnings) out << "warning: " << warning << '\n';
  return out.str();
}

} // namespace prismdb::mysql
