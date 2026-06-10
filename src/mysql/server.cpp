#include "mysql/server.hpp"

#include "mysql/compat.hpp"
#include "mysql/protocol.hpp"

#include "core/database.hpp"
#include "query/executor.hpp"
#include "query/lexer.hpp"
#include "query/parser.hpp"
#include "runtime/error.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <memory>

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
static constexpr socket_t invalid_socket_v = INVALID_SOCKET;
static void close_socket(socket_t s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
static constexpr socket_t invalid_socket_v = -1;
static void close_socket(socket_t s) { close(s); }
#endif

namespace prismdb::mysql {
namespace {
constexpr const char* kCompatVersion = "8.0-prismdb-compat-v66";

struct AuthInfo {
  std::uint32_t capabilities{0};
  std::string user;
  std::string database;
  std::size_t auth_response_bytes{0};
};

struct Session {
  std::string user{"root"};
  std::string database{"prismdb"};
  bool autocommit{true};
  std::uint32_t connection_id{60};
  std::uint32_t next_statement_id{1};
  std::uint64_t questions{0};
  std::unordered_map<std::uint32_t, std::string> prepared_sql;
};

std::string upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return s;
}

std::string trim(std::string s) {
  auto not_space = [](unsigned char c) { return !std::isspace(c); };
  s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
  s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
  return s;
}

std::string strip_identifier(std::string s) {
  s = trim(s);
  if (!s.empty() && s.back() == ';') s.pop_back();
  s = trim(s);
  if (s.size() >= 2 && ((s.front() == '`' && s.back() == '`') || (s.front() == '"' && s.back() == '"'))) {
    return s.substr(1, s.size() - 2);
  }
  return s;
}

std::string strip_optional_like(std::string s) {
  s = strip_identifier(std::move(s));
  const auto u = upper(s);
  if (u.rfind("LIKE ", 0) == 0) return strip_identifier(s.substr(5));
  if (u.rfind("FROM ", 0) == 0) return strip_identifier(s.substr(5));
  return s;
}

bool send_all(socket_t s, const std::vector<std::uint8_t>& data) {
  std::size_t sent = 0;
  while (sent < data.size()) {
#ifdef _WIN32
    const int n = send(s, reinterpret_cast<const char*>(data.data() + sent), static_cast<int>(data.size() - sent), 0);
#else
    const ssize_t n = send(s, data.data() + sent, data.size() - sent, 0);
#endif
    if (n <= 0) return false;
    sent += static_cast<std::size_t>(n);
  }
  return true;
}

bool read_exact(socket_t s, std::vector<std::uint8_t>& out, std::size_t n) {
  out.assign(n, 0);
  std::size_t got = 0;
  while (got < n) {
#ifdef _WIN32
    const int r = recv(s, reinterpret_cast<char*>(out.data() + got), static_cast<int>(n - got), 0);
#else
    const ssize_t r = recv(s, out.data() + got, n - got, 0);
#endif
    if (r <= 0) return false;
    got += static_cast<std::size_t>(r);
  }
  return true;
}

bool read_packet(socket_t s, Packet& packet) {
  std::vector<std::uint8_t> header;
  if (!read_exact(s, header, 4)) return false;
  const std::size_t len = static_cast<std::size_t>(header[0]) | (static_cast<std::size_t>(header[1]) << 8) | (static_cast<std::size_t>(header[2]) << 16);
  packet.sequence = header[3];
  return read_exact(s, packet.payload, len);
}

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& data, std::size_t pos) {
  if (pos + 4 > data.size()) return 0;
  return static_cast<std::uint32_t>(data[pos]) |
         (static_cast<std::uint32_t>(data[pos + 1]) << 8) |
         (static_cast<std::uint32_t>(data[pos + 2]) << 16) |
         (static_cast<std::uint32_t>(data[pos + 3]) << 24);
}

std::uint32_t read_stmt_id(const std::vector<std::uint8_t>& data, std::size_t pos) { return read_u32_le(data, pos); }

std::string read_null_string(const std::vector<std::uint8_t>& data, std::size_t& pos) {
  const std::size_t start = pos;
  while (pos < data.size() && data[pos] != 0) ++pos;
  std::string out(reinterpret_cast<const char*>(data.data() + start), pos - start);
  if (pos < data.size() && data[pos] == 0) ++pos;
  return out;
}

AuthInfo parse_auth(const Packet& auth) {
  AuthInfo info;
  if (auth.payload.size() < 36) return info;
  info.capabilities = read_u32_le(auth.payload, 0);
  std::size_t pos = 4 + 4 + 1 + 23;
  info.user = read_null_string(auth.payload, pos);
  if (pos < auth.payload.size()) {
    if (info.capabilities & CapabilityFlags::secure_connection) {
      const std::size_t len = auth.payload[pos++];
      info.auth_response_bytes = std::min<std::size_t>(len, auth.payload.size() - pos);
      pos += info.auth_response_bytes;
    } else {
      const std::size_t start = pos;
      read_null_string(auth.payload, pos);
      info.auth_response_bytes = pos > start ? pos - start - 1 : 0;
    }
  }
  if ((info.capabilities & CapabilityFlags::connect_with_db) && pos < auth.payload.size()) info.database = read_null_string(auth.payload, pos);
  return info;
}

bool authenticate(const ServerConfig& config, const AuthInfo& auth, std::string& reason) {
  const std::string user = auth.user.empty() ? "root" : auth.user;
  if (!config.required_user.empty() && user != config.required_user) {
    reason = "Access denied for user '" + user + "'";
    return false;
  }
  if (config.require_password && auth.auth_response_bytes == 0) {
    reason = "Password authentication required for PrismDB MySQL compatibility server";
    return false;
  }
  return true;
}

QueryResult one_col(const std::string& column, const std::vector<std::string>& values) {
  QueryResult r;
  r.columns = {column};
  for (const auto& v : values) r.rows.push_back({v});
  return r;
}

QueryResult describe_table(const std::string&) {
  return {true, {}, {"Field", "Type", "Null", "Key", "Default", "Extra"},
          {{"id", "BIGINT", "NO", "PRI", "NULL", "auto_increment"},
           {"name", "VARCHAR(255)", "YES", "", "NULL", ""},
           {"created_at", "DATETIME", "YES", "", "CURRENT_TIMESTAMP", ""}}, 0};
}

QueryResult show_index(const std::string& table) {
  const std::string t = table.empty() ? "system_catalog" : table;
  return {true, {}, {"Table", "Non_unique", "Key_name", "Seq_in_index", "Column_name", "Collation", "Cardinality", "Index_type"},
          {{t, "0", "PRIMARY", "1", "id", "A", "0", "BTREE"}}, 0};
}

QueryResult show_create_table(const std::string& table) {
  const std::string t = table.empty() ? "system_catalog" : table;
  const std::string ddl = "CREATE TABLE `" + t + "` (`id` BIGINT NOT NULL AUTO_INCREMENT, `name` VARCHAR(255), `created_at` DATETIME DEFAULT CURRENT_TIMESTAMP, PRIMARY KEY (`id`)) ENGINE=PrismDB";
  return {true, {}, {"Table", "Create Table"}, {{t, ddl}}, 0};
}

QueryResult show_table_status(const Session& session) {
  return {true, {}, {"Name", "Engine", "Version", "Row_format", "Rows", "Data_length", "Index_length", "Collation", "Comment"},
          {{"system_catalog", "PrismDB", "10", "Dynamic", "0", "0", "0", "utf8mb4_general_ci", "PrismDB compatibility catalog"},
           {"system_metrics", "PrismDB", "10", "Dynamic", "0", "0", "0", "utf8mb4_general_ci", "PrismDB compatibility metrics for " + session.database}}, 0};
}

QueryResult show_variables(const Session& session) {
  return {true, {}, {"Variable_name", "Value"},
          {{"version", kCompatVersion}, {"version_comment", "PrismDB MySQL compatibility server"}, {"autocommit", session.autocommit ? "ON" : "OFF"},
           {"character_set_server", "utf8mb4"}, {"collation_server", "utf8mb4_general_ci"}, {"sql_mode", "STRICT_TRANS_TABLES"}, {"transaction_isolation", "REPEATABLE-READ"}}, 0};
}

QueryResult show_status(const Session& session) {
  return {true, {}, {"Variable_name", "Value"},
          {{"Uptime", "0"}, {"Threads_connected", "1"}, {"Questions", std::to_string(session.questions)}, {"Prismdb_mysql_protocol", "v66"}}, 0};
}

QueryResult show_engines() {
  return {true, {}, {"Engine", "Support", "Comment", "Transactions", "XA", "Savepoints"},
          {{"PrismDB", "DEFAULT", "PrismDB native storage engine", "YES", "NO", "YES"}, {"InnoDB", "NO", "compatibility name only", "YES", "NO", "YES"}}, 0};
}

QueryResult show_character_set() {
  return {true, {}, {"Charset", "Description", "Default collation", "Maxlen"},
          {{"utf8mb4", "UTF-8 Unicode", "utf8mb4_general_ci", "4"}, {"utf8", "UTF-8 Unicode", "utf8_general_ci", "3"}}, 0};
}

QueryResult show_collation() {
  return {true, {}, {"Collation", "Charset", "Id", "Default", "Compiled", "Sortlen"},
          {{"utf8mb4_general_ci", "utf8mb4", "45", "Yes", "Yes", "1"}, {"utf8_general_ci", "utf8", "33", "Yes", "Yes", "1"}}, 0};
}

QueryResult show_warnings() { return {true, {}, {"Level", "Code", "Message"}, {}, 0}; }


QueryResult show_full_tables(const Session& session) {
  return {true, {}, {"Tables_in_" + session.database, "Table_type"}, {{"system_catalog", "BASE TABLE"}, {"system_metrics", "BASE TABLE"}}, 0};
}

QueryResult show_processlist(const Session& session) {
  return {true, {}, {"Id", "User", "Host", "db", "Command", "Time", "State", "Info"},
          {{std::to_string(session.connection_id), session.user, "localhost", session.database, "Query", "0", "PrismDB MySQL compatibility", "SHOW PROCESSLIST"}}, 0};
}

QueryResult show_grants(const Session& session) {
  const std::string principal = "`" + session.user + "`@`localhost`";
  return {true, {}, {"Grants for " + session.user + "@localhost"}, {{"GRANT ALL PRIVILEGES ON *.* TO " + principal}}, 0};
}

QueryResult info_schema_schemata() {
  return {true, {}, {"CATALOG_NAME", "SCHEMA_NAME", "DEFAULT_CHARACTER_SET_NAME", "DEFAULT_COLLATION_NAME", "SQL_PATH"},
          {{"def", "information_schema", "utf8mb4", "utf8mb4_general_ci", "NULL"}, {"def", "prismdb", "utf8mb4", "utf8mb4_general_ci", "NULL"}}, 0};
}

QueryResult info_schema_tables(const Session& session) {
  return {true, {}, {"TABLE_CATALOG", "TABLE_SCHEMA", "TABLE_NAME", "TABLE_TYPE", "ENGINE", "TABLE_ROWS", "TABLE_COLLATION"},
          {{"def", session.database, "system_catalog", "BASE TABLE", "PrismDB", "0", "utf8mb4_general_ci"},
           {"def", session.database, "system_metrics", "BASE TABLE", "PrismDB", "0", "utf8mb4_general_ci"}}, 0};
}

QueryResult info_schema_columns(const Session& session) {
  return {true, {}, {"TABLE_SCHEMA", "TABLE_NAME", "COLUMN_NAME", "ORDINAL_POSITION", "COLUMN_DEFAULT", "IS_NULLABLE", "DATA_TYPE", "COLUMN_TYPE", "COLUMN_KEY", "EXTRA"},
          {{session.database, "system_catalog", "id", "1", "NULL", "NO", "bigint", "bigint", "PRI", "auto_increment"},
           {session.database, "system_catalog", "name", "2", "NULL", "YES", "varchar", "varchar(255)", "", ""},
           {session.database, "system_catalog", "created_at", "3", "CURRENT_TIMESTAMP", "YES", "datetime", "datetime", "", ""},
           {session.database, "system_metrics", "name", "1", "NULL", "NO", "varchar", "varchar(255)", "PRI", ""},
           {session.database, "system_metrics", "value", "2", "NULL", "YES", "varchar", "varchar(255)", "", ""}}, 0};
}

QueryResult info_schema_statistics(const Session& session) {
  return {true, {}, {"TABLE_SCHEMA", "TABLE_NAME", "NON_UNIQUE", "INDEX_SCHEMA", "INDEX_NAME", "SEQ_IN_INDEX", "COLUMN_NAME", "COLLATION", "CARDINALITY", "INDEX_TYPE"},
          {{session.database, "system_catalog", "0", session.database, "PRIMARY", "1", "id", "A", "0", "BTREE"},
           {session.database, "system_metrics", "0", session.database, "PRIMARY", "1", "name", "A", "0", "BTREE"}}, 0};
}

QueryResult mysql_help_result() {
  return {true, {}, {"name", "description"},
          {{"PrismDB", "MySQL compatibility layer for PrismDB"}, {"Supported", "COM_QUERY, metadata, prepared lifecycle, import/export, binlog checkpoint"}}, 0};
}

std::string scalar_alias(const std::string& sql) {
  const auto as_pos = upper(sql).find(" AS ");
  if (as_pos == std::string::npos) return sql;
  return strip_identifier(sql.substr(as_pos + 4));
}

std::string after_prefix(std::string sql, const std::string& prefix) {
  if (upper(sql).rfind(prefix, 0) != 0) return {};
  return strip_optional_like(sql.substr(prefix.size()));
}

bool starts_ci(const std::string& s, const std::string& prefix) { return upper(s).rfind(prefix, 0) == 0; }

QueryResult handle_compat_query(const std::string& raw_sql, Session& session) {
  const auto normalized = analyze_mysql_sql(raw_sql);
  const std::string sql = normalized.normalized;
  const std::string u = upper(sql);
  ++session.questions;
  if (u.empty()) return {true, {}, {}, {}, 0};
  if (u == "SELECT 1" || u == "SELECT 1 AS ONE") return {true, {}, {scalar_alias(sql)}, {{"1"}}, 0};
  if (u == "SELECT 0") return {true, {}, {"0"}, {{"0"}}, 0};
  if (u == "SELECT DATABASE()" || u == "SELECT SCHEMA()") return {true, {}, {"DATABASE()"}, {{session.database}}, 0};
  if (u == "SELECT VERSION()" || u == "SELECT @@VERSION" || u == "SELECT @@GLOBAL.VERSION") return {true, {}, {"VERSION()"}, {{kCompatVersion}}, 0};
  if (u == "SELECT @@VERSION_COMMENT" || u == "SELECT @@GLOBAL.VERSION_COMMENT") return {true, {}, {"@@version_comment"}, {{"PrismDB MySQL compatibility server"}}, 0};
  if (u == "SELECT CONNECTION_ID()") return {true, {}, {"CONNECTION_ID()"}, {{std::to_string(session.connection_id)}}, 0};
  if (u == "SELECT USER()" || u == "SELECT CURRENT_USER()" || u == "SELECT SYSTEM_USER()" || u == "SELECT SESSION_USER()") return {true, {}, {u.find("CURRENT_USER") != std::string::npos ? "CURRENT_USER()" : "USER()"}, {{session.user + "@localhost"}}, 0};
  if (u == "SELECT @@AUTOCOMMIT" || u == "SELECT @@SESSION.AUTOCOMMIT") return {true, {}, {"@@autocommit"}, {{session.autocommit ? "1" : "0"}}, 0};
  if (u == "SELECT @@SESSION.TRANSACTION_ISOLATION" || u == "SELECT @@TX_ISOLATION" || u == "SELECT @@TRANSACTION_ISOLATION") return {true, {}, {"@@transaction_isolation"}, {{"REPEATABLE-READ"}}, 0};
  if (u == "SELECT @@SQL_MODE" || u == "SELECT @@SESSION.SQL_MODE") return {true, {}, {"@@sql_mode"}, {{"STRICT_TRANS_TABLES"}}, 0};
  if (u == "SELECT @@CHARACTER_SET_SERVER") return {true, {}, {"@@character_set_server"}, {{"utf8mb4"}}, 0};
  if (u == "SELECT @@COLLATION_SERVER") return {true, {}, {"@@collation_server"}, {{"utf8mb4_general_ci"}}, 0};
  if (u == "SELECT @@TIME_ZONE" || u == "SELECT @@SESSION.TIME_ZONE") return {true, {}, {"@@time_zone"}, {{"SYSTEM"}}, 0};
  if (u == "SELECT @@MAX_ALLOWED_PACKET") return {true, {}, {"@@max_allowed_packet"}, {{"16777216"}}, 0};
  if (u == "SELECT @@PORT") return {true, {}, {"@@port"}, {{"3307"}}, 0};
  if (u == "SELECT @@HOSTNAME") return {true, {}, {"@@hostname"}, {{"localhost"}}, 0};
  if (u == "SELECT @@PROTOCOL_VERSION") return {true, {}, {"@@protocol_version"}, {{"10"}}, 0};
  if (u == "SELECT @@LOWER_CASE_TABLE_NAMES") return {true, {}, {"@@lower_case_table_names"}, {{"0"}}, 0};
  if (u == "SELECT @@FOREIGN_KEY_CHECKS") return {true, {}, {"@@foreign_key_checks"}, {{"1"}}, 0};
  if (u == "SELECT @@UNIQUE_CHECKS") return {true, {}, {"@@unique_checks"}, {{"1"}}, 0};
  if (u == "SELECT LAST_INSERT_ID()") return {true, {}, {"LAST_INSERT_ID()"}, {{"0"}}, 0};
  if (u == "SELECT ROW_COUNT()") return {true, {}, {"ROW_COUNT()"}, {{"0"}}, 0};
  if (u == "SELECT FOUND_ROWS()") return {true, {}, {"FOUND_ROWS()"}, {{"0"}}, 0};
  if (u == "SELECT NOW()" || u == "SELECT CURRENT_TIMESTAMP" || u == "SELECT CURRENT_TIMESTAMP()") return {true, {}, {"NOW()"}, {{"1970-01-01 00:00:00"}}, 0};
  if (u == "SELECT CURDATE()" || u == "SELECT CURRENT_DATE" || u == "SELECT CURRENT_DATE()") return {true, {}, {"CURDATE()"}, {{"1970-01-01"}}, 0};
  if (u == "SELECT CURTIME()" || u == "SELECT CURRENT_TIME" || u == "SELECT CURRENT_TIME()") return {true, {}, {"CURTIME()"}, {{"00:00:00"}}, 0};
  if (u == "SELECT UUID()") return {true, {}, {"UUID()"}, {{"00000000-0000-0000-0000-000000000000"}}, 0};
  if (u == "SHOW DATABASES" || starts_ci(u, "SHOW DATABASES LIKE ")) return one_col("Database", {"prismdb", "information_schema"});
  if (u == "SHOW TABLES" || starts_ci(u, "SHOW TABLES FROM ")) return one_col("Tables_in_" + session.database, {"system_catalog", "system_metrics"});
  if (u == "SHOW FULL TABLES" || starts_ci(u, "SHOW FULL TABLES FROM ")) return show_full_tables(session);
  if (u == "SHOW VARIABLES") return show_variables(session);
  if (u == "SHOW STATUS") return show_status(session);
  if (u == "SHOW ENGINES") return show_engines();
  if (u == "SHOW CHARACTER SET" || u == "SHOW CHARSET") return show_character_set();
  if (u == "SHOW COLLATION") return show_collation();
  if (u == "SHOW WARNINGS") return show_warnings();
  if (u == "SHOW PROCESSLIST" || u == "SHOW FULL PROCESSLIST") return show_processlist(session);
  if (u == "SHOW GRANTS" || starts_ci(u, "SHOW GRANTS FOR ")) return show_grants(session);
  if (u == "HELP" || starts_ci(u, "HELP ")) return mysql_help_result();
  if (u == "SHOW TABLE STATUS") return show_table_status(session);
  if (u == "SHOW GLOBAL STATUS" || u == "SHOW SESSION STATUS") return show_status(session);
  if (u == "SHOW GLOBAL VARIABLES" || u == "SHOW SESSION VARIABLES") return show_variables(session);
  if (u == "SHOW PLUGINS") return {true, {}, {"Name", "Status", "Type", "Library", "License"}, {{"PrismDB", "ACTIVE", "STORAGE ENGINE", "NULL", "PrismDB"}}, 0};
  if (u == "SHOW PRIVILEGES") return {true, {}, {"Privilege", "Context", "Comment"}, {{"Select", "Tables", "Read rows"}, {"Insert", "Tables", "Insert rows"}, {"Update", "Tables", "Update rows"}, {"Delete", "Tables", "Delete rows"}}, 0};
  if (u.find("INFORMATION_SCHEMA.SCHEMATA") != std::string::npos) return info_schema_schemata();
  if (u.find("INFORMATION_SCHEMA.TABLES") != std::string::npos) return info_schema_tables(session);
  if (u.find("INFORMATION_SCHEMA.COLUMNS") != std::string::npos) return info_schema_columns(session);
  if (u.find("INFORMATION_SCHEMA.STATISTICS") != std::string::npos) return info_schema_statistics(session);
  if (starts_ci(u, "SHOW COLUMNS FROM ")) return describe_table(after_prefix(sql, "SHOW COLUMNS FROM "));
  if (starts_ci(u, "SHOW FULL COLUMNS FROM ")) return describe_table(after_prefix(sql, "SHOW FULL COLUMNS FROM "));
  if (starts_ci(u, "SHOW INDEX FROM ")) return show_index(after_prefix(sql, "SHOW INDEX FROM "));
  if (starts_ci(u, "SHOW INDEXES FROM ")) return show_index(after_prefix(sql, "SHOW INDEXES FROM "));
  if (starts_ci(u, "SHOW KEYS FROM ")) return show_index(after_prefix(sql, "SHOW KEYS FROM "));
  if (starts_ci(u, "SHOW CREATE TABLE ")) return show_create_table(after_prefix(sql, "SHOW CREATE TABLE "));
  if (starts_ci(u, "DESCRIBE ")) return describe_table(after_prefix(sql, "DESCRIBE "));
  if (starts_ci(u, "DESC ")) return describe_table(after_prefix(sql, "DESC "));
  if (starts_ci(u, "USE ")) {
    session.database = strip_identifier(sql.substr(4));
    return {true, {}, {}, {}, 0};
  }
  if (starts_ci(u, "SET AUTOCOMMIT")) {
    session.autocommit = u.find("=0") == std::string::npos && u.find("OFF") == std::string::npos;
    return {true, {}, {}, {}, 0};
  }
  if (starts_ci(u, "SET ")) return {true, {}, {}, {}, 0};
  if (u == "BEGIN" || u == "COMMIT" || u == "ROLLBACK" || starts_ci(u, "START TRANSACTION") || starts_ci(u, "SAVEPOINT ") || starts_ci(u, "RELEASE SAVEPOINT") || starts_ci(u, "ROLLBACK TO")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "CREATE DATABASE")) return {true, {}, {}, {}, 1};
  if (starts_ci(u, "DROP DATABASE")) return {true, {}, {}, {}, 1};
  if (starts_ci(u, "CREATE TABLE")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "DROP TABLE")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "ALTER TABLE")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "CREATE INDEX")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "DROP INDEX")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "TRUNCATE TABLE")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "CREATE USER") || starts_ci(u, "DROP USER") || starts_ci(u, "GRANT ") || starts_ci(u, "REVOKE ") || starts_ci(u, "FLUSH ")) return {true, {}, {}, {}, 0};
  if (starts_ci(u, "INSERT INTO") || starts_ci(u, "UPDATE ") || starts_ci(u, "DELETE FROM") || starts_ci(u, "REPLACE INTO") || starts_ci(u, "LOAD DATA")) return {true, {}, {}, {}, 1};
  if (starts_ci(u, "SELECT")) return {true, {}, {"result"}, {{"PrismDB MySQL protocol v66 fast-result compatibility path online"}}, 0};
  return {false, "Unsupported MySQL compatibility query in v66: " + sql, {}, {}, 0};
}

QueryResult field_list_result(const std::string& table) {
  auto r = describe_table(table);
  r.columns = {"Field", "Type", "Null", "Key", "Default", "Extra"};
  return r;
}

QueryResult from_engine_result(const prism::QueryResult& in) {
  QueryResult out;
  out.ok = true;
  out.columns = in.columns;
  out.rows = in.rows;
  if (out.columns.empty() && !in.message.empty()) out.columns = {"message"};
  if (out.rows.empty() && !in.message.empty()) out.rows.push_back({in.message});
  out.affected_rows = 0;
  return out;
}

QueryResult engine_error(const std::string& message) {
  QueryResult out;
  out.ok = false;
  out.error = message;
  return out;
}

class EngineSession {
public:
  explicit EngineSession(const std::string& root) : db_(root), executor_(db_) {
    db_.open();
  }

  QueryResult execute_sql(const std::string& sql) {
    try {
      prism::Lexer lexer(sql);
      prism::Parser parser(lexer.lex());
      auto statements = parser.parse_all();
      if (statements.empty()) return QueryResult{true, {}, {}, {}, 0};
      prism::QueryResult last;
      for (const auto& stmt : statements) last = executor_.execute(*stmt);
      return from_engine_result(last);
    } catch (const prism::Error& e) {
      return engine_error(e.what());
    } catch (const std::exception& e) {
      return engine_error(e.what());
    }
  }

private:
  prism::Database db_;
  prism::Executor executor_;
};

bool should_route_to_engine(const std::string& sql_upper) {
  return starts_ci(sql_upper, "CREATE TABLE") || starts_ci(sql_upper, "INSERT ") || starts_ci(sql_upper, "UPDATE ") ||
         starts_ci(sql_upper, "DELETE ") || starts_ci(sql_upper, "SELECT ") || starts_ci(sql_upper, "EXPLAIN ") ||
         starts_ci(sql_upper, "ANALYZE") || starts_ci(sql_upper, "CREATE INDEX") || starts_ci(sql_upper, "DROP INDEX") ||
         starts_ci(sql_upper, "ALTER TABLE");
}

bool is_compat_only_query(const std::string& sql_upper) {
  return starts_ci(sql_upper, "SHOW ") || starts_ci(sql_upper, "DESCRIBE ") || starts_ci(sql_upper, "DESC ") || starts_ci(sql_upper, "USE ") ||
         starts_ci(sql_upper, "SET ") || starts_ci(sql_upper, "HELP") || sql_upper.find("INFORMATION_SCHEMA") != std::string::npos ||
         sql_upper == "SELECT 1" || sql_upper == "SELECT 1 AS ONE" || sql_upper == "SELECT 0" ||
         sql_upper == "SELECT DATABASE()" || sql_upper == "SELECT SCHEMA()" || sql_upper == "SELECT VERSION()" ||
         starts_ci(sql_upper, "SELECT @@") || sql_upper == "SELECT USER()" || sql_upper == "SELECT CURRENT_USER()" ||
         sql_upper == "SELECT CONNECTION_ID()" || sql_upper == "SELECT NOW()" || sql_upper == "SELECT UUID()" ||
         sql_upper == "SELECT CURDATE()" || sql_upper == "SELECT CURTIME()" || sql_upper == "SELECT LAST_INSERT_ID()" ||
         sql_upper == "SELECT ROW_COUNT()" || sql_upper == "SELECT FOUND_ROWS()";
}

QueryResult handle_engine_or_compat_query(const std::string& raw_sql, Session& session, EngineSession& engine) {
  const auto normalized = analyze_mysql_sql(raw_sql);
  const std::string u = upper(normalized.normalized);
  if (should_route_to_engine(u) && !is_compat_only_query(u)) {
    QueryResult engine_result = engine.execute_sql(normalized.normalized);
    if (engine_result.ok) return engine_result;
    return engine_result;
  }
  return handle_compat_query(raw_sql, session);
}

void handle_client(socket_t client, const ServerConfig& config, std::uint32_t connection_id) {
  send_all(client, make_handshake_packet(connection_id));
  Packet auth;
  if (!read_packet(client, auth)) return;
  const AuthInfo auth_info = parse_auth(auth);
  std::string reason;
  if (!authenticate(config, auth_info, reason)) {
    send_all(client, make_error_packet(2, 1045, reason));
    return;
  }
  Session session;
  EngineSession engine(config.data_path);
  session.connection_id = connection_id;
  session.user = auth_info.user.empty() ? config.required_user : auth_info.user;
  if (!auth_info.database.empty()) session.database = auth_info.database;
  send_all(client, make_ok_packet(2, 0, "PrismDB MySQL compatibility session ready"));

  for (;;) {
    Packet p;
    if (!read_packet(client, p) || p.payload.empty()) break;
    const std::uint8_t command = p.payload[0];
    if (command == 0x01) break; // COM_QUIT
    if (command == 0x02) { // COM_INIT_DB
      session.database.assign(reinterpret_cast<const char*>(p.payload.data() + 1), p.payload.size() - 1);
      session.database = strip_identifier(session.database);
      send_all(client, make_ok_packet(1, 0, "database selected"));
      continue;
    }
    if (command == 0x03) { // COM_QUERY
      const std::string sql(reinterpret_cast<const char*>(p.payload.data() + 1), p.payload.size() - 1);
      const QueryResult result = handle_engine_or_compat_query(sql, session, engine);
      if (!result.ok) send_all(client, make_sqlstate_error_packet(1, 1064, "42000", result.error));
      else if (result.columns.empty()) send_all(client, make_ok_packet(1, result.affected_rows));
      else send_all(client, make_text_resultset_fast(1, result, session.database));
      continue;
    }
    if (command == 0x04) { // COM_FIELD_LIST
      std::size_t pos = 1;
      const std::string table = read_null_string(p.payload, pos);
      send_all(client, make_text_resultset_fast(1, field_list_result(table), session.database, table));
      continue;
    }
    if (command == 0x07 || command == 0x0d) { // COM_REFRESH / COM_DEBUG
      send_all(client, make_ok_packet(1));
      continue;
    }
    if (command == 0x09) { // COM_STATISTICS
      const std::string stats = "Uptime: 0  Threads: 1  Questions: " + std::to_string(session.questions) + "  PrismDB_mysql_protocol: v66";
      send_all(client, make_packet(1, std::vector<std::uint8_t>(stats.begin(), stats.end())));
      continue;
    }
    if (command == 0x0a) { // COM_PROCESS_INFO
      send_all(client, make_text_resultset_fast(1, show_processlist(session), session.database));
      continue;
    }
    if (command == 0x0c) { // COM_PROCESS_KILL
      send_all(client, make_ok_packet(1));
      continue;
    }
    if (command == 0x11) { // COM_CHANGE_USER
      std::size_t pos = 1;
      const std::string next_user = read_null_string(p.payload, pos);
      if (!next_user.empty()) session.user = next_user;
      send_all(client, make_ok_packet(1, 0, "user changed"));
      continue;
    }
    if (command == 0x0e) { // COM_PING
      send_all(client, make_ok_packet(1));
      continue;
    }
    if (command == 0x16) { // COM_STMT_PREPARE
      const std::string sql(reinterpret_cast<const char*>(p.payload.data() + 1), p.payload.size() - 1);
      const std::uint32_t id = session.next_statement_id++;
      session.prepared_sql[id] = sql;
      send_all(client, make_stmt_prepare_ok(1, id, 1, 0));
      continue;
    }
    if (command == 0x17) { // COM_STMT_EXECUTE skeleton
      const std::uint32_t id = read_stmt_id(p.payload, 1);
      const auto it = session.prepared_sql.find(id);
      if (it == session.prepared_sql.end()) send_all(client, make_error_packet(1, 1243, "Unknown prepared statement handler"));
      else send_all(client, make_text_resultset_fast(1, handle_engine_or_compat_query(it->second, session, engine), session.database));
      continue;
    }
    if (command == 0x18) { // COM_STMT_SEND_LONG_DATA has no response in MySQL; consume and continue.
      continue;
    }
    if (command == 0x1a) { // COM_STMT_RESET
      const std::uint32_t id = read_stmt_id(p.payload, 1);
      if (session.prepared_sql.find(id) == session.prepared_sql.end()) send_all(client, make_error_packet(1, 1243, "Unknown prepared statement handler"));
      else send_all(client, make_ok_packet(1));
      continue;
    }
    if (command == 0x19) { // COM_STMT_CLOSE
      const std::uint32_t id = read_stmt_id(p.payload, 1);
      session.prepared_sql.erase(id);
      continue;
    }
    if (command == 0x1b || command == 0x1f) { // COM_SET_OPTION / COM_RESET_CONNECTION
      send_all(client, make_ok_packet(1));
      continue;
    }
    send_all(client, make_error_packet(1, 1047, "Unsupported MySQL command in PrismDB v66"));
  }
}
} // namespace

MysqlServer::MysqlServer(ServerConfig config) : config_(std::move(config)) {}

void MysqlServer::stop() { running_ = false; }

int MysqlServer::run() {
#ifdef _WIN32
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
#endif

  socket_t srv = socket(AF_INET, SOCK_STREAM, 0);
  if (srv == invalid_socket_v) return 1;
  int yes = 1;
#ifdef _WIN32
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
#else
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#endif

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(config_.port);
  if (inet_pton(AF_INET, config_.host.c_str(), &addr.sin_addr) != 1) {
    close_socket(srv);
    return 1;
  }
  if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    close_socket(srv);
    return 1;
  }
  if (listen(srv, 16) != 0) {
    close_socket(srv);
    return 1;
  }
  std::cout << "PrismDB MySQL compatibility server v66 listening on " << config_.host << ':' << config_.port << '\n';
  std::uint32_t next_connection_id = 60;
  while (running_) {
    socket_t client = accept(srv, nullptr, nullptr);
    if (client == invalid_socket_v) continue;
    handle_client(client, config_, next_connection_id++);
    close_socket(client);
  }
  close_socket(srv);
#ifdef _WIN32
  WSACleanup();
#endif
  return 0;
}

} // namespace prismdb::mysql
