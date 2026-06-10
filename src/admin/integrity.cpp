#include "admin/integrity.hpp"
#include "runtime/hash.hpp"
#include "schema/catalog.hpp"
#include "storage/table.hpp"
#include "storage/wal.hpp"
#include "security/audit.hpp"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace prism {
namespace {
static constexpr const char* TABLE_MAGIC = "PRISMTB3\n";
static constexpr std::size_t TABLE_MAGIC_LEN = 9;

struct TableCheckResult {
  std::string name;
  bool ok = true;
  bool table_present = false;
  bool table_magic_ok = true;
  bool count_ok = true;
  bool offsets_ok = true;
  bool metadata_ok = true;
  bool tombstones_ok = true;
  uint64_t rows = 0;
  uint64_t cnt_rows = 0;
  uint64_t offset_entries = 0;
  uint64_t metadata_entries = 0;
  uint64_t tombstone_entries = 0;
  std::vector<std::string> issues;
  std::vector<std::string> repair_actions;
};

static void add_issue(TableCheckResult& r, const std::string& issue, const std::string& action) {
  r.ok = false;
  r.issues.push_back(issue);
  if (!action.empty()) r.repair_actions.push_back(action);
}

static uint64_t read_u64_file_or_zero(const std::filesystem::path& path, bool& ok) {
  ok = false;
  if (!std::filesystem::exists(path)) return 0;
  if (std::filesystem::file_size(path) != sizeof(uint64_t)) return 0;
  std::ifstream in(path, std::ios::binary);
  uint64_t v = 0;
  in.read(reinterpret_cast<char*>(&v), sizeof(v));
  ok = static_cast<bool>(in);
  return ok ? v : 0;
}

static bool read_payload_header(std::ifstream& in, uint64_t& pos, uint32_t& len, uint64_t& checksum) {
  pos = static_cast<uint64_t>(in.tellg());
  len = 0;
  checksum = 0;
  in.read(reinterpret_cast<char*>(&len), sizeof(len));
  if (!in) return false;
  if (len > 128u * 1024u * 1024u) throw std::runtime_error("row payload too large");
  std::vector<uint8_t> payload(len);
  in.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
  in.read(reinterpret_cast<char*>(&checksum), sizeof(checksum));
  if (!in) throw std::runtime_error("truncated row payload");
  if (fnv1a64(payload) != checksum) throw std::runtime_error("row checksum mismatch");
  return true;
}

static TableCheckResult check_table_files(const std::filesystem::path& root, const TableSchema& schema) {
  TableCheckResult r;
  r.name = schema.name;
  const auto dir = root / "tables";
  const auto tbl = dir / (schema.name + ".tbl");
  const auto del = dir / (schema.name + ".del");
  const auto txm = dir / (schema.name + ".txm");
  const auto ofs = dir / (schema.name + ".ofs");
  const auto cnt = dir / (schema.name + ".cnt");
  r.table_present = std::filesystem::exists(tbl);

  try {
    if (!r.table_present) {
      add_issue(r, "table_file_missing", "create empty table file or restore table from backup/WAL");
      return r;
    }
    std::ifstream in(tbl, std::ios::binary);
    char magic[TABLE_MAGIC_LEN]{};
    in.read(magic, TABLE_MAGIC_LEN);
    if (std::string(magic, TABLE_MAGIC_LEN) != TABLE_MAGIC) {
      r.table_magic_ok = false;
      add_issue(r, "bad_table_magic", "restore table file from backup or rebuild from WAL before opening writes");
      return r;
    }

    std::vector<uint64_t> actual_offsets;
    while (true) {
      uint64_t pos = 0;
      uint32_t len = 0;
      uint64_t checksum = 0;
      if (!read_payload_header(in, pos, len, checksum)) break;
      (void)len;
      (void)checksum;
      actual_offsets.push_back(pos);
    }
    r.rows = static_cast<uint64_t>(actual_offsets.size());

    bool count_read_ok = false;
    r.cnt_rows = read_u64_file_or_zero(cnt, count_read_ok);
    if (!count_read_ok || r.cnt_rows != r.rows) {
      r.count_ok = false;
      add_issue(r, count_read_ok ? "row_count_metadata_mismatch" : "row_count_metadata_missing_or_truncated", "rebuild row count metadata from table scan");
    }

    if (!std::filesystem::exists(ofs) || std::filesystem::file_size(ofs) != actual_offsets.size() * sizeof(uint64_t)) {
      r.offsets_ok = false;
      add_issue(r, "offset_sidecar_missing_or_wrong_size", "rebuild row offset sidecar from table scan");
    } else {
      std::ifstream off_in(ofs, std::ios::binary);
      for (uint64_t i = 0; i < actual_offsets.size(); ++i) {
        uint64_t off = 0;
        off_in.read(reinterpret_cast<char*>(&off), sizeof(off));
        if (!off_in || off != actual_offsets[static_cast<std::size_t>(i)]) {
          r.offsets_ok = false;
          add_issue(r, "offset_sidecar_mismatch", "rebuild row offset sidecar from table scan");
          break;
        }
      }
      r.offset_entries = static_cast<uint64_t>(actual_offsets.size());
    }

    if (!std::filesystem::exists(txm) || std::filesystem::file_size(txm) % (sizeof(uint64_t) + sizeof(uint64_t) + sizeof(uint8_t)) != 0) {
      r.metadata_ok = false;
      add_issue(r, "transaction_metadata_missing_or_truncated", "rebuild transaction metadata conservatively or restore from backup/WAL");
    } else {
      r.metadata_entries = static_cast<uint64_t>(std::filesystem::file_size(txm) / (sizeof(uint64_t) + sizeof(uint64_t) + sizeof(uint8_t)));
      if (!TableFile(root, schema.name).verify_transaction_metadata()) {
        r.metadata_ok = false;
        add_issue(r, "transaction_metadata_invalid", "rebuild table metadata from table scan and committed WAL state");
      }
    }

    if (std::filesystem::exists(del)) {
      if (std::filesystem::file_size(del) % (sizeof(uint64_t) + sizeof(uint64_t)) != 0) {
        r.tombstones_ok = false;
        add_issue(r, "tombstone_file_truncated", "rebuild or discard invalid tombstone sidecar after backup");
      } else {
        r.tombstone_entries = static_cast<uint64_t>(std::filesystem::file_size(del) / (sizeof(uint64_t) + sizeof(uint64_t)));
      }
    }
  } catch (const std::exception& e) {
    add_issue(r, std::string("table_scan_error:") + e.what(), "restore affected table from backup/WAL or run repair under maintenance mode");
  }
  return r;
}


static std::string clean_name(const std::string& input) {
  std::string out;
  out.reserve(input.size());
  for (char ch : input) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') out.push_back(ch);
    else out.push_back('_');
  }
  return out;
}

static bool file_has_magic(const std::filesystem::path& path, const std::string& magic) {
  if (!std::filesystem::exists(path)) return false;
  std::ifstream in(path, std::ios::binary);
  std::string got(magic.size(), '\0');
  in.read(got.data(), static_cast<std::streamsize>(got.size()));
  return static_cast<bool>(in) && got == magic;
}

struct IndexReadOnlyCheck {
  uint64_t indexed_tables = 0;
  uint64_t failed_tables = 0;
  std::vector<std::string> lines;
};

static IndexReadOnlyCheck check_indexes_readonly(const std::filesystem::path& root, const Catalog& catalog) {
  IndexReadOnlyCheck out;
  for (const auto& [name, schema] : catalog.tables()) {
    bool has_index = false;
    bool table_ok = true;
    for (const auto& c : schema.columns) {
      if (!(c.primary || c.unique || c.indexed)) continue;
      has_index = true;
      const auto base = root / "indexes" / (clean_name(schema.name) + "__" + clean_name(c.name));
      const auto log = base.string() + ".aix";
      const auto block = base.string() + ".abx";
      const auto page = base.string() + ".abp";
      const bool log_ok = file_has_magic(log, "PRISMIX1\n");
      const bool block_ok = file_has_magic(block, "PRISMIB2\n");
      const bool page_ok = file_has_magic(page, "PRISMPG2\n");
      if (!log_ok || !block_ok || !page_ok) table_ok = false;
    }
    if (!has_index) continue;
    ++out.indexed_tables;
    if (!table_ok) ++out.failed_tables;
    out.lines.push_back("table=" + name + " indexes=" + (table_ok ? "pass" : "fail"));
  }
  return out;
}

static Catalog loaded_catalog(const std::filesystem::path& root, bool& catalog_ok, std::string& catalog_error) {
  Catalog catalog(root);
  try {
    catalog.load();
    catalog_ok = true;
  } catch (const std::exception& e) {
    catalog_ok = false;
    catalog_error = e.what();
  }
  return catalog;
}

static std::string bool_text(bool v) { return v ? "true" : "false"; }

static void append_table_result(std::ostringstream& out, const TableCheckResult& r) {
  out << "table=" << r.name << " ok=" << bool_text(r.ok)
      << " rows=" << r.rows
      << " count_rows=" << r.cnt_rows
      << " offsets=" << (r.offsets_ok ? "ok" : "repair")
      << " metadata=" << (r.metadata_ok ? "ok" : "repair")
      << " tombstones=" << (r.tombstones_ok ? "ok" : "repair") << "\n";
  for (const auto& issue : r.issues) out << "issue table=" << r.name << " code=" << issue << "\n";
}

static std::vector<TableCheckResult> check_all_tables(const std::filesystem::path& root, const Catalog& catalog) {
  std::vector<TableCheckResult> out;
  for (const auto& [name, schema] : catalog.tables()) {
    (void)name;
    out.push_back(check_table_files(root, schema));
  }
  return out;
}
}

IntegrityManager::IntegrityManager(std::filesystem::path root) : root_(std::move(root)) {}

std::string IntegrityManager::check_database() const {
  bool catalog_ok = false;
  std::string catalog_error;
  auto catalog = loaded_catalog(root_, catalog_ok, catalog_error);
  bool wal_ok = false;
  bool audit_ok = false;
  try { wal_ok = WriteAheadLog(root_).verify(); } catch (...) { wal_ok = false; }
  try { audit_ok = AuditLog(root_).verify(); } catch (...) { audit_ok = false; }
  const auto table_results = catalog_ok ? check_all_tables(root_, catalog) : std::vector<TableCheckResult>{};
  bool tables_ok = catalog_ok;
  for (const auto& r : table_results) tables_ok = tables_ok && r.ok;
  const auto index_check = catalog_ok ? check_indexes_readonly(root_, catalog) : IndexReadOnlyCheck{};
  const bool index_ok = catalog_ok && index_check.failed_tables == 0;
  const bool ok = catalog_ok && wal_ok && audit_ok && tables_ok && index_ok;
  uint64_t issues = 0;
  for (const auto& r : table_results) issues += static_cast<uint64_t>(r.issues.size());
  if (!catalog_ok) ++issues;
  if (!wal_ok) ++issues;
  if (!audit_ok) ++issues;
  if (!index_ok) ++issues;

  std::ostringstream out;
  out << "database_integrity=v0.91\n";
  out << "root=" << root_.generic_string() << "\n";
  out << "verdict=" << (ok ? "pass" : "fail") << "\n";
  out << "catalog=" << (catalog_ok ? "pass" : "fail") << "\n";
  if (!catalog_ok) out << "catalog_error=" << catalog_error << "\n";
  out << "wal=" << (wal_ok ? "pass" : "fail") << "\n";
  out << "audit=" << (audit_ok ? "pass" : "fail") << "\n";
  out << "tables=" << table_results.size() << "\n";
  out << "tables_ok=" << bool_text(tables_ok) << "\n";
  out << "indexes=" << (index_ok ? "pass" : "fail") << "\n";
  out << "issues=" << issues << "\n";
  for (const auto& r : table_results) append_table_result(out, r);
  out << "repair_plan=" << (ok ? "not-needed" : "available; run repair plan") << "\n";
  out << "safe_mode=non-destructive-check-only";
  return out.str();
}

std::string IntegrityManager::check_table(const std::string& table) const {
  bool catalog_ok = false;
  std::string catalog_error;
  auto catalog = loaded_catalog(root_, catalog_ok, catalog_error);
  std::ostringstream out;
  out << "table_integrity=v0.91\n";
  out << "table=" << table << "\n";
  if (!catalog_ok) {
    out << "verdict=fail\ncatalog=fail\ncatalog_error=" << catalog_error << "\nrepair_plan=available; run repair plan";
    return out.str();
  }
  if (!catalog.has_table(table)) {
    out << "verdict=fail\nissue=unknown_table\nrepair_action=restore catalog entry or correct table name";
    return out.str();
  }
  const auto result = check_table_files(root_, catalog.table(table));
  out << "verdict=" << (result.ok ? "pass" : "fail") << "\n";
  append_table_result(out, result);
  out << "safe_mode=non-destructive-check-only";
  return out.str();
}

std::string IntegrityManager::check_indexes() const {
  bool catalog_ok = false;
  std::string catalog_error;
  auto catalog = loaded_catalog(root_, catalog_ok, catalog_error);
  std::ostringstream out;
  out << "index_integrity=v0.91\n";
  if (!catalog_ok) {
    out << "verdict=fail\ncatalog=fail\ncatalog_error=" << catalog_error;
    return out.str();
  }
  const auto check = check_indexes_readonly(root_, catalog);
  for (const auto& line : check.lines) out << line << "\n";
  out << "indexed_tables=" << check.indexed_tables << "\n";
  out << "failed_tables=" << check.failed_tables << "\n";
  out << "verdict=" << (check.failed_tables == 0 ? "pass" : "fail") << "\n";
  out << "repair_action=" << (check.failed_tables == 0 ? "none" : "rebuild affected index logs and sidecars from table rows") << "\n";
  out << "safe_mode=non-destructive-check-only";
  return out.str();
}

std::string IntegrityManager::repair_plan() const {
  bool catalog_ok = false;
  std::string catalog_error;
  auto catalog = loaded_catalog(root_, catalog_ok, catalog_error);
  bool wal_ok = false;
  bool audit_ok = false;
  try { wal_ok = WriteAheadLog(root_).verify(); } catch (...) { wal_ok = false; }
  try { audit_ok = AuditLog(root_).verify(); } catch (...) { audit_ok = false; }
  const auto table_results = catalog_ok ? check_all_tables(root_, catalog) : std::vector<TableCheckResult>{};
  std::ostringstream out;
  out << "repair_plan=v0.91\n";
  out << "root=" << root_.generic_string() << "\n";
  out << "mode=non-destructive-plan-only\n";
  out << "execute_repairs=false\n";
  uint64_t action_count = 0;
  if (!catalog_ok) {
    ++action_count;
    out << "action priority=critical target=catalog operation=restore-or-rebuild-catalog reason=" << catalog_error << "\n";
  }
  if (!wal_ok) {
    ++action_count;
    out << "action priority=critical target=wal operation=restore-from-backup-or-replay-verified-segments reason=wal-verification-failed\n";
  }
  if (!audit_ok) {
    ++action_count;
    out << "action priority=high target=audit operation=preserve-corrupt-chain-and-start-new-audit-chain reason=audit-verification-failed\n";
  }
  for (const auto& r : table_results) {
    for (const auto& action : r.repair_actions) {
      ++action_count;
      out << "action priority=high target=table:" << r.name << " operation=" << action << "\n";
    }
  }
  if (catalog_ok) {
    const auto check = check_indexes_readonly(root_, catalog);
    for (const auto& line : check.lines) {
      const auto name_pos = line.find("table=");
      const auto status_pos = line.find(" indexes=fail");
      if (name_pos != std::string::npos && status_pos != std::string::npos) {
        ++action_count;
        out << "action priority=medium target=indexes:" << line.substr(name_pos + 6, status_pos - (name_pos + 6)) << " operation=rebuild index log and sidecars from committed table rows\n";
      }
    }
  }
  out << "actions=" << action_count << "\n";
  out << "safe_to_auto_execute=false\n";
  out << "recommended_sequence=backup-current-root,stop-writers,repair-table-sidecars,rebuild-indexes,verify-wal-audit,run-check-database\n";
  out << "notes=planner intentionally does not mutate data in v0.91";
  return out.str();
}
}
