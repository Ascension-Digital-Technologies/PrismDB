#pragma once
#include <filesystem>
#include <string>

namespace prism {
struct FormatVersion {
  static constexpr const char* database = "PRISMDB_FORMAT_V1";
  static constexpr const char* catalog = "PRISMDB_CATALOG_V1";
  static constexpr const char* table = "PRISMDB_TABLE_V2";
  static constexpr const char* row = "PRISMDB_ROW_V2";
  static constexpr const char* wal = "PRISMDB_WAL_V2";
  static constexpr const char* index = "PRISMDB_INDEX_V2";
  static constexpr const char* cache = "PRISMDB_CACHE_SNAPSHOT_V1";
  static constexpr const char* protocol = "PRISMDB_PROTOCOL_V1";
  static constexpr const char* backup = "PRISMDB_BACKUP_V1";
};

std::string format_manifest_text();
void write_format_manifest(const std::filesystem::path& root);
bool verify_format_manifest(const std::filesystem::path& root);
std::string format_status_text(const std::filesystem::path& root);
std::string release_gate_status_text(const std::filesystem::path& root, bool integrity_ok);
}
