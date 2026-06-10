#include "mysql/compat.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace prismdb::mysql {
namespace {
std::string trim(std::string s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  return s;
}

std::string upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return s;
}

bool starts_with_ci(const std::string& value, const std::string& prefix) {
  if (value.size() < prefix.size()) return false;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    if (std::toupper(static_cast<unsigned char>(value[i])) != std::toupper(static_cast<unsigned char>(prefix[i]))) return false;
  }
  return true;
}

std::string compact_space(std::string text) {
  std::string out;
  bool last_space = false;
  bool in_single = false;
  bool in_double = false;
  for (char c : text) {
    if (c == '\'' && !in_double) in_single = !in_single;
    if (c == '"' && !in_single) in_double = !in_double;
    if (!in_single && !in_double && std::isspace(static_cast<unsigned char>(c))) {
      if (!last_space) out.push_back(' ');
      last_space = true;
    } else {
      out.push_back(c);
      last_space = false;
    }
  }
  return trim(out);
}

std::string remove_mysql_comments(const std::string& sql, std::vector<std::string>* rewrites) {
  std::string out;
  bool in_single = false;
  bool in_double = false;
  for (std::size_t i = 0; i < sql.size(); ++i) {
    const char c = sql[i];
    if (c == '\'' && !in_double) in_single = !in_single;
    if (c == '"' && !in_single) in_double = !in_double;
    if (!in_single && !in_double && c == '/' && i + 1 < sql.size() && sql[i + 1] == '*') {
      i += 2;
      while (i + 1 < sql.size() && !(sql[i] == '*' && sql[i + 1] == '/')) ++i;
      if (i + 1 < sql.size()) ++i;
      if (rewrites) rewrites->push_back("removed block comment");
      continue;
    }
    if (!in_single && !in_double && c == '-' && i + 1 < sql.size() && sql[i + 1] == '-') {
      while (i < sql.size() && sql[i] != '\n') ++i;
      if (rewrites) rewrites->push_back("removed dash comment");
      continue;
    }
    if (!in_single && !in_double && c == '#') {
      while (i < sql.size() && sql[i] != '\n') ++i;
      if (rewrites) rewrites->push_back("removed hash comment");
      continue;
    }
    out.push_back(c);
  }
  return out;
}

std::string unquote_backticks(const std::string& sql, std::vector<std::string>* rewrites) {
  std::string out;
  bool changed = false;
  for (char c : sql) {
    if (c == '`') { changed = true; continue; }
    out.push_back(c);
  }
  if (changed && rewrites) rewrites->push_back("removed MySQL backtick identifier quotes");
  return out;
}

std::string rewrite_insert_ignore(std::string sql, std::vector<std::string>* rewrites) {
  if (starts_with_ci(compact_space(sql), "INSERT IGNORE INTO ")) {
    const auto pos = upper(sql).find("INSERT IGNORE INTO");
    if (pos != std::string::npos) {
      sql.replace(pos, std::string("INSERT IGNORE INTO").size(), "INSERT INTO");
      if (rewrites) rewrites->push_back("normalized INSERT IGNORE to INSERT for compatibility planning");
    }
  }
  return sql;
}

std::string rewrite_limit_offset_count(std::string sql, std::vector<std::string>* rewrites) {
  const std::string u = upper(sql);
  const auto pos = u.rfind(" LIMIT ");
  if (pos == std::string::npos) return sql;
  std::string tail = trim(sql.substr(pos + 7));
  const auto comma = tail.find(',');
  if (comma == std::string::npos) return sql;
  const std::string off = trim(tail.substr(0, comma));
  const std::string cnt = trim(tail.substr(comma + 1));
  if (off.empty() || cnt.empty()) return sql;
  const std::string head = trim(sql.substr(0, pos));
  if (rewrites) rewrites->push_back("rewrote MySQL LIMIT offset,count to LIMIT count OFFSET offset");
  return head + " LIMIT " + cnt + " OFFSET " + off;
}

std::string strip_unsigned_and_width(std::string type) {
  type = upper(trim(type));
  const auto paren = type.find('(');
  if (paren != std::string::npos) type = type.substr(0, paren);
  const auto unsigned_pos = type.find(" UNSIGNED");
  if (unsigned_pos != std::string::npos) type = type.substr(0, unsigned_pos);
  return trim(type);
}
} // namespace

SqlNormalizationReport analyze_mysql_sql(std::string sql) {
  SqlNormalizationReport report;
  report.original = sql;
  sql = trim(sql);
  if (!sql.empty() && sql.back() == ';') {
    sql.pop_back();
    report.rewrites.push_back("removed trailing semicolon");
  }
  sql = remove_mysql_comments(sql, &report.rewrites);
  sql = unquote_backticks(sql, &report.rewrites);
  sql = rewrite_insert_ignore(sql, &report.rewrites);
  sql = rewrite_limit_offset_count(sql, &report.rewrites);
  sql = compact_space(sql);
  report.normalized = sql;
  return report;
}

std::string normalize_mysql_sql(std::string sql) { return analyze_mysql_sql(std::move(sql)).normalized; }

TypeMapping normalize_mysql_type(std::string mysql_type) {
  const std::string raw = trim(mysql_type);
  const std::string base = strip_unsigned_and_width(raw);
  if (base == "BOOL" || base == "BOOLEAN") return {raw, "BOOLEAN", "boolean alias; MySQL often stores this as TINYINT(1)"};
  if (base == "TINYINT") return {raw, "INTEGER", "8-bit integer; TINYINT(1) can be treated as boolean by clients"};
  if (base == "SMALLINT") return {raw, "INTEGER", "16-bit integer normalized to PrismDB integer"};
  if (base == "MEDIUMINT") return {raw, "INTEGER", "24-bit MySQL integer normalized to PrismDB integer"};
  if (base == "INT" || base == "INTEGER") return {raw, "INTEGER", "native integer"};
  if (base == "BIGINT") return {raw, "BIGINT", "64-bit integer"};
  if (base == "FLOAT" || base == "DOUBLE" || base == "REAL") return {raw, "REAL", "floating-point value"};
  if (base == "DECIMAL" || base == "NUMERIC") return {raw, "DECIMAL", "fixed decimal compatibility target; preserve precision/scale metadata"};
  if (base == "VARCHAR" || base == "CHAR" || base == "TEXT" || base == "TINYTEXT" || base == "MEDIUMTEXT" || base == "LONGTEXT") return {raw, "TEXT", "UTF-8 text compatibility path"};
  if (base == "BLOB" || base == "TINYBLOB" || base == "MEDIUMBLOB" || base == "LONGBLOB" || base == "BINARY" || base == "VARBINARY") return {raw, "BLOB", "binary payload compatibility path"};
  if (base == "DATE") return {raw, "DATE", "calendar date"};
  if (base == "TIME") return {raw, "TIME", "time-of-day"};
  if (base == "DATETIME" || base == "TIMESTAMP") return {raw, "TIMESTAMP", "timestamp-compatible"};
  if (base == "JSON") return {raw, "JSON", "JSON/text-backed until binary JSON lands"};
  if (base == "ENUM" || base == "SET") return {raw, "TEXT", "MySQL enum/set compatibility maps to text plus future constraint metadata"};
  return {raw, "TEXT", "fallback MySQL type mapping; review during migration"};
}

std::vector<TypeMapping> mysql_type_mappings() {
  return {
    normalize_mysql_type("TINYINT(1)"), normalize_mysql_type("SMALLINT"), normalize_mysql_type("MEDIUMINT"), normalize_mysql_type("INT"), normalize_mysql_type("BIGINT UNSIGNED"),
    normalize_mysql_type("FLOAT"), normalize_mysql_type("DOUBLE"), normalize_mysql_type("DECIMAL(20,8)"), normalize_mysql_type("NUMERIC(30,10)"),
    normalize_mysql_type("VARCHAR(255)"), normalize_mysql_type("CHAR(32)"), normalize_mysql_type("TEXT"), normalize_mysql_type("LONGTEXT"),
    normalize_mysql_type("BLOB"), normalize_mysql_type("LONGBLOB"), normalize_mysql_type("DATE"), normalize_mysql_type("TIME"), normalize_mysql_type("DATETIME"), normalize_mysql_type("TIMESTAMP"),
    normalize_mysql_type("JSON"), normalize_mysql_type("ENUM('a','b')"), normalize_mysql_type("BOOLEAN")
  };
}

std::string render_type_mapping_table() {
  std::ostringstream out;
  out << "mysql_type,prism_type,note\n";
  for (const auto& m : mysql_type_mappings()) out << m.mysql_type << ',' << m.prism_type << ',' << m.note << '\n';
  return out.str();
}

} // namespace prismdb::mysql
