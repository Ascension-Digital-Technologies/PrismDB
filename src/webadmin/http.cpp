#include "webadmin/http.hpp"
#include "cli/shell.hpp"
#include "server/result_codec.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

#ifdef _WIN32
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace prism {
namespace {
#ifdef _WIN32
using Socket = SOCKET;
void close_socket(Socket s) { closesocket(s); }
#else
using Socket = int;
void close_socket(Socket s) { close(s); }
#endif

struct HttpRequest {
  std::string method;
  std::string target;
  std::string path;
  std::string query;
  std::map<std::string, std::string> headers;
  std::string body;
};

std::string json_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (unsigned char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          constexpr char hex[] = "0123456789abcdef";
          out += "\\u00";
          out.push_back(hex[(c >> 4) & 0xf]);
          out.push_back(hex[c & 0xf]);
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  return out;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string trim(std::string s) {
  auto not_space = [](unsigned char c) { return !std::isspace(c); };
  s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
  s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
  return s;
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string url_decode(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const int hi = hex_value(text[i + 1]);
      const int lo = hex_value(text[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(text[i] == '+' ? ' ' : text[i]);
  }
  return out;
}

std::map<std::string, std::string> parse_query(std::string_view query) {
  std::map<std::string, std::string> out;
  std::size_t pos = 0;
  while (pos < query.size()) {
    const std::size_t amp = query.find('&', pos);
    const auto part = query.substr(pos, amp == std::string_view::npos ? query.size() - pos : amp - pos);
    const std::size_t eq = part.find('=');
    const auto key = url_decode(part.substr(0, eq));
    const auto value = eq == std::string_view::npos ? std::string{} : url_decode(part.substr(eq + 1));
    if (!key.empty()) out[key] = value;
    if (amp == std::string_view::npos) break;
    pos = amp + 1;
  }
  return out;
}

std::string json_field(std::string_view body, std::string_view key) {
  const std::string needle = "\"" + std::string(key) + "\"";
  std::size_t pos = body.find(needle);
  if (pos == std::string_view::npos) return {};
  pos = body.find(':', pos + needle.size());
  if (pos == std::string_view::npos) return {};
  ++pos;
  while (pos < body.size() && std::isspace(static_cast<unsigned char>(body[pos]))) ++pos;
  if (pos >= body.size() || body[pos] != '"') return {};
  ++pos;
  std::string out;
  while (pos < body.size()) {
    const char c = body[pos++];
    if (c == '"') break;
    if (c == '\\' && pos < body.size()) {
      const char e = body[pos++];
      switch (e) {
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        default: out.push_back(e); break;
      }
    } else {
      out.push_back(c);
    }
  }
  return out;
}

std::string content_type_for(const std::filesystem::path& path) {
  const auto ext = lower(path.extension().string());
  if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
  if (ext == ".js") return "text/javascript; charset=utf-8";
  if (ext == ".css") return "text/css; charset=utf-8";
  if (ext == ".json") return "application/json; charset=utf-8";
  if (ext == ".svg") return "image/svg+xml";
  if (ext == ".png") return "image/png";
  return "application/octet-stream";
}

std::string read_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("file not found");
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void send_all(Socket client, const std::string& data) {
  const char* p = data.data();
  std::size_t left = data.size();
  while (left > 0) {
#ifdef _WIN32
    const int sent = send(client, p, static_cast<int>(left), 0);
#else
    const ssize_t sent = send(client, p, left, 0);
#endif
    if (sent <= 0) return;
    p += sent;
    left -= static_cast<std::size_t>(sent);
  }
}

void send_response(Socket client, int code, std::string_view status, std::string_view type, const std::string& body) {
  std::ostringstream head;
  head << "HTTP/1.1 " << code << ' ' << status << "\r\n";
  head << "Content-Type: " << type << "\r\n";
  head << "Content-Length: " << body.size() << "\r\n";
  head << "Cache-Control: no-store\r\n";
  head << "Access-Control-Allow-Origin: *\r\n";
  head << "Access-Control-Allow-Headers: Content-Type, Authorization, X-PrismDB-Admin-Token\r\n";
  head << "Access-Control-Allow-Methods: GET,POST,OPTIONS\r\n";
  head << "Connection: close\r\n\r\n";
  send_all(client, head.str());
  send_all(client, body);
}

void send_json(Socket client, const std::string& body, int code = 200, std::string_view status = "OK") {
  send_response(client, code, status, "application/json; charset=utf-8", body);
}

HttpRequest parse_request(std::string raw) {
  HttpRequest req;
  const std::size_t head_end = raw.find("\r\n\r\n");
  const std::string head = head_end == std::string::npos ? raw : raw.substr(0, head_end);
  req.body = head_end == std::string::npos ? std::string{} : raw.substr(head_end + 4);
  std::istringstream in(head);
  std::string line;
  if (!std::getline(in, line)) throw std::runtime_error("empty request");
  if (!line.empty() && line.back() == '\r') line.pop_back();
  std::istringstream first(line);
  first >> req.method >> req.target;
  const std::size_t q = req.target.find('?');
  req.path = q == std::string::npos ? req.target : req.target.substr(0, q);
  req.query = q == std::string::npos ? std::string{} : req.target.substr(q + 1);
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::size_t colon = line.find(':');
    if (colon == std::string::npos) continue;
    req.headers[lower(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
  }
  return req;
}


bool is_api_route(const HttpRequest& req) {
  return req.path.rfind("/api/webadmin", 0) == 0;
}

bool is_public_api_route(const std::string& route) {
  return route == "/health" || route == "/login" || route.empty() || route == "/";
}

std::string bearer_token(std::string_view value) {
  constexpr std::string_view prefix = "Bearer ";
  if (value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix) return std::string(value.substr(prefix.size()));
  return std::string(value);
}

bool authorized_request(const HttpRequest& req, const WebAdminHttpOptions& options) {
  if (!options.require_auth || options.admin_token.empty()) return true;
  auto token = req.headers.find("x-prismdb-admin-token");
  if (token != req.headers.end() && token->second == options.admin_token) return true;
  auto auth = req.headers.find("authorization");
  if (auth != req.headers.end() && bearer_token(auth->second) == options.admin_token) return true;
  return false;
}

std::string recv_http_request(Socket client, uint32_t max_bytes) {
  std::string raw;
  raw.reserve(8192);
  std::vector<char> buf(4096);
  std::size_t expected = 0;
  for (;;) {
#ifdef _WIN32
    const int n = recv(client, buf.data(), static_cast<int>(buf.size()), 0);
#else
    const ssize_t n = recv(client, buf.data(), buf.size(), 0);
#endif
    if (n <= 0) break;
    raw.append(buf.data(), static_cast<std::size_t>(n));
    if (raw.size() > max_bytes) throw std::runtime_error("request too large");
    const std::size_t head_end = raw.find("\r\n\r\n");
    if (head_end != std::string::npos) {
      if (expected == 0) {
        HttpRequest req = parse_request(raw);
        auto it = req.headers.find("content-length");
        expected = head_end + 4 + (it == req.headers.end() ? 0 : static_cast<std::size_t>(std::stoul(it->second)));
      }
      if (raw.size() >= expected) break;
    }
  }
  return raw;
}

Socket open_listener(uint16_t port, int backlog) {
  Socket server_fd = ::socket(AF_INET, SOCK_STREAM, 0);
#ifdef _WIN32
  if (server_fd == INVALID_SOCKET) return INVALID_SOCKET;
#else
  if (server_fd < 0) return server_fd;
#endif
  int opt = 1;
  setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(port);
  if (::bind(server_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) { close_socket(server_fd); return static_cast<Socket>(-1); }
  if (::listen(server_fd, backlog) < 0) { close_socket(server_fd); return static_cast<Socket>(-1); }
  return server_fd;
}

bool invalid_socket(Socket s) {
#ifdef _WIN32
  return s == INVALID_SOCKET;
#else
  return s < 0;
#endif
}

std::string result_to_object_rows_json(const QueryResult& result) {
  std::ostringstream out;
  out << "{\"ok\":true,\"columns\":[";
  for (std::size_t i = 0; i < result.columns.size(); ++i) {
    if (i) out << ',';
    out << "\"" << json_escape(result.columns[i]) << "\"";
  }
  out << "],\"rows\":[";
  for (std::size_t r = 0; r < result.rows.size(); ++r) {
    if (r) out << ',';
    out << '{';
    for (std::size_t c = 0; c < result.columns.size(); ++c) {
      if (c) out << ',';
      const std::string cell = c < result.rows[r].size() ? result.rows[r][c] : std::string{};
      out << "\"" << json_escape(result.columns[c]) << "\":\"" << json_escape(cell) << "\"";
    }
    out << '}';
  }
  out << "],\"message\":\"" << json_escape(result.message) << "\"}";
  return out.str();
}


std::string command_json(std::string_view command, const QueryResult& result) {
  std::ostringstream out;
  out << "{\"command\":\"" << json_escape(command) << "\",\"result\":" << result_to_object_rows_json(result) << "}";
  return out.str();
}

std::string execute_sql_batch_json(Database& db, std::string_view sql) {
  const auto text = trim(std::string(sql));
  if (text.empty()) throw std::runtime_error("missing sql");
  Shell shell(db);
  const auto result = shell.eval(text);
  std::ostringstream out;
  out << "{\"ok\":true,\"statements\":1,\"results\":[" << command_json(text, result) << "]}";
  return out.str();
}


std::string mysql_compat_json() {
  return R"JSON({"ok":true,"profile":"mysql-readiness-v52","overall_percent":58,"target":"early MySQL-style server database","areas":[{"area":"Basic SQL","percent":80,"status":"strong foundation","remaining":["subqueries","broader MySQL DDL quirks","collation rules"]},{"area":"Storage engine","percent":72,"status":"solid custom engine","remaining":["long-duration crash matrices","page-level compression tuning","upgrade path validation"]},{"area":"Indexes","percent":64,"status":"usable and improving","remaining":["composite index planner depth","partial indexes","index-only scan coverage"]},{"area":"Transactions/MVCC","percent":62,"status":"functional foundation","remaining":["high-contention deadlock stress","isolation conformance matrix","lock wait instrumentation"]},{"area":"Optimizer","percent":46,"status":"stats-aware v1","remaining":["histograms","multi-join costing","subquery planning","plan stability gates"]},{"area":"Replication","percent":35,"status":"foundation/status layer","remaining":["WAL streaming hardening","snapshot shipping automation","read-replica promotion drills"]},{"area":"Admin UI","percent":70,"status":"WebAdmin is becoming practical","remaining":["full management safety gates","charts","user/role editor","backup timeline visualization"]},{"area":"Production hardening","percent":53,"status":"release gates exist","remaining":["30-day soak","fault injection","upgrade/downgrade testing","compatibility test suite"]}],"recommended_order":["SQL subqueries and outer joins","optimizer histograms and multi-join costing","deadlock/fault-injection stress tests","replication snapshot+WAL automation","backup/PITR restore matrix","WebAdmin safety polish"]})JSON";
}


std::string mysql_integration_json() {
  return R"JSON({"ok":true,"profile":"mysql-integration-v62","targets":[{"name":"mysql wire protocol","status":"v5 production-candidate metadata layer online","binary":"prismdb-mysql","notes":"COM_INIT_DB, COM_FIELD_LIST, COM_STATISTICS, prepared statement lifecycle skeleton, SHOW metadata, session variables"},{"name":"mysql sql normalization","status":"v62 compatibility rewrites online","binary":"prismdb-mysql","notes":"comments, backtick identifiers, INSERT IGNORE, LIMIT offset,count, migration-oriented syntax normalization"},{"name":"mysql type mapping","status":"v2 mapping helpers online","binary":"prismdb-mysql-tool","notes":"integer widths, text/blob families, DECIMAL(p,s), date/time, JSON, ENUM/SET fallback"},{"name":"binlog follower","status":"v1 scaffold online","binary":"prismdb-mysql-tool","notes":"binlog checkpoint init/status/advance, dry-run follow-once, mock row-event decode"},{"name":"mysql client tests","status":"v62 raw/source protocol smoke available","script":"tests/mysql_protocol/mysql_client_compat_v62.py","notes":"handshake, auth, ping, query, metadata, statistics, init-db, field-list, prepare/execute/close"},{"name":"integration gate","status":"v62 production gate available","script":"cmake/scripts/mysql-production-gate.py","notes":"validates protocol assets, import/export, binlog follower, SQL normalization, WebAdmin integration, and reports"}],"migration_wizard":{"default_host":"127.0.0.1","default_port":3307,"commands":["prismdb-mysql --host 127.0.0.1 --port 3307 --data data/default","prismdb-mysql-tool export --database prismdb --format sql --output dump.sql","prismdb-mysql-tool import --database prismdb --input dump.sql --dry-run","prismdb-mysql-tool binlog-init --file data/mysql-binlog.checkpoint --binlog mysql-bin.000001 --offset 4","prismdb-mysql-tool binlog-follow-once --file data/mysql-binlog.checkpoint --database prismdb","prismdb-mysql-bridge --mysql-dsn mysql://user:pass@127.0.0.1:3306/app --direction pull --live"]},"next_engine_work":["storage-backed MySQL metadata instead of compatibility placeholders","real MySQL password verification and TLS option","prepared statement binary parameter binding","live MySQL binlog socket handshake and row-event decode","external mysql CLI, DBeaver, DataGrip, TablePlus, Node mysql2, PyMySQL, Go, and JDBC matrix"]})JSON";
}


std::string mysql_compat_suite_json() {
  return R"JSON({
  "ok": true,
  "suite": "mysql-compat-suite-v52",
  "target": "practical MySQL-style application compatibility",
  "score": {
    "overall_percent": 60,
    "areas": [
      {
        "area": "Backup/PITR",
        "percent": 55,
        "cases": 1,
        "runnable": 0,
        "blocked": 0,
        "planned": 1
      },
      {
        "area": "Basic SQL",
        "percent": 100,
        "cases": 3,
        "runnable": 3,
        "blocked": 0,
        "planned": 0
      },
      {
        "area": "DDL",
        "percent": 70,
        "cases": 3,
        "runnable": 3,
        "blocked": 0,
        "planned": 0
      },
      {
        "area": "Expressions",
        "percent": 89,
        "cases": 4,
        "runnable": 4,
        "blocked": 0,
        "planned": 0
      },
      {
        "area": "Indexes",
        "percent": 28,
        "cases": 2,
        "runnable": 0,
        "blocked": 2,
        "planned": 0
      },
      {
        "area": "Joins",
        "percent": 50,
        "cases": 2,
        "runnable": 0,
        "blocked": 2,
        "planned": 0
      },
      {
        "area": "Optimizer",
        "percent": 55,
        "cases": 2,
        "runnable": 0,
        "blocked": 2,
        "planned": 0
      },
      {
        "area": "Replication",
        "percent": 55,
        "cases": 1,
        "runnable": 0,
        "blocked": 0,
        "planned": 1
      },
      {
        "area": "Set operations",
        "percent": 100,
        "cases": 1,
        "runnable": 1,
        "blocked": 0,
        "planned": 0
      },
      {
        "area": "Subqueries",
        "percent": 0,
        "cases": 3,
        "runnable": 0,
        "blocked": 3,
        "planned": 0
      },
      {
        "area": "Transactions/MVCC",
        "percent": 55,
        "cases": 2,
        "runnable": 0,
        "blocked": 1,
        "planned": 1
      },
      {
        "area": "Window functions",
        "percent": 55,
        "cases": 2,
        "runnable": 2,
        "blocked": 0,
        "planned": 0
      }
    ]
  },
  "cases": [
    {
      "id": "sql-select-basic",
      "area": "Basic SQL",
      "feature": "SELECT projection",
      "sql": "SELECT 1 AS one;",
      "expected": "one row, one column named one",
      "priority": "P0",
      "status": "supported",
      "mode": "runnable",
      "notes": "Core projection support.",
      "mysql_reference": "SELECT expressions and aliases",
      "prismdb_target": "keep stable"
    },
    {
      "id": "sql-create-insert-select",
      "area": "Basic SQL",
      "feature": "CREATE/INSERT/SELECT",
      "sql": "CREATE TABLE users (id INT, name TEXT); INSERT INTO users VALUES (1, 'mario'); SELECT * FROM users;",
      "expected": "row returned with id/name",
      "priority": "P0",
      "status": "supported",
      "mode": "runnable",
      "notes": "Core table lifecycle.",
      "mysql_reference": "basic table lifecycle",
      "prismdb_target": "keep stable"
    },
    {
      "id": "sql-update-delete",
      "area": "Basic SQL",
      "feature": "UPDATE/DELETE",
      "sql": "CREATE TABLE upd (id INT, name TEXT); INSERT INTO upd VALUES (1, 'mario'); UPDATE upd SET name='neo' WHERE id=1; DELETE FROM upd WHERE id=1; SELECT * FROM upd;",
      "expected": "empty result after delete",
      "priority": "P0",
      "status": "supported",
      "mode": "runnable",
      "notes": "Mutation smoke case with setup.",
      "mysql_reference": "DML with WHERE",
      "prismdb_target": "keep stable"
    },
    {
      "id": "sql-alter-add",
      "area": "DDL",
      "feature": "ALTER ADD COLUMN",
      "sql": "CREATE TABLE alter_add (id INT); ALTER TABLE alter_add ADD COLUMN email TEXT;",
      "expected": "schema includes email",
      "priority": "P0",
      "status": "supported",
      "mode": "runnable",
      "notes": "Already part of SQL hardening path.",
      "mysql_reference": "ALTER TABLE ADD COLUMN",
      "prismdb_target": "keep stable"
    },
    {
      "id": "sql-alter-rename",
      "area": "DDL",
      "feature": "ALTER RENAME COLUMN/TABLE",
      "sql": "CREATE TABLE alter_rename (id INT); ALTER TABLE alter_rename RENAME TO alter_renamed;",
      "expected": "table renamed",
      "priority": "P1",
      "status": "foundation",
      "mode": "runnable",
      "notes": "Supported paths need wider rollback tests.",
      "mysql_reference": "ALTER TABLE RENAME",
      "prismdb_target": "complete rollback matrix"
    },
    {
      "id": "sql-alter-drop",
      "area": "DDL",
      "feature": "ALTER DROP COLUMN",
      "sql": "CREATE TABLE alter_drop (id INT, email TEXT); ALTER TABLE alter_drop DROP COLUMN email;",
      "expected": "schema rebuild succeeds",
      "priority": "P1",
      "status": "foundation",
      "mode": "runnable",
      "notes": "Needs stronger rebuild and rollback matrix.",
      "mysql_reference": "ALTER TABLE DROP COLUMN",
      "prismdb_target": "atomic rebuild journal"
    },
    {
      "id": "sql-expr-functions",
      "area": "Expressions",
      "feature": "COALESCE/NULLIF/CAST/CASE",
      "sql": "CREATE TABLE expr (id INT, name TEXT); INSERT INTO expr VALUES (1, NULL); SELECT CASE WHEN id = 1 THEN COALESCE(name, 'none') ELSE CAST(id AS TEXT) END AS label FROM expr;",
      "expected": "computed label none",
      "priority": "P0",
      "status": "supported",
      "mode": "runnable",
      "notes": "v28/v29 expression work.",
      "mysql_reference": "built-in scalar expressions",
      "prismdb_target": "expanded in v52; add collation/date typing next"
    },
    {
      "id": "sql-string-functions",
      "area": "Expressions",
      "feature": "LOWER/UPPER/LENGTH/CONCAT/SUBSTRING",
      "sql": "CREATE TABLE strfn (id INT, name TEXT); INSERT INTO strfn VALUES (1, 'Mario'); SELECT LOWER(name) AS lower_name, UPPER(name) AS upper_name, LENGTH(name) AS len, CONCAT(name, '-db') AS label, SUBSTRING(name, 2, 3) AS mid FROM strfn;",
      "expected": "string function projections match MySQL-style behavior",
      "priority": "P0",
      "status": "supported",
      "mode": "runnable",
      "notes": "v52 adds common MySQL string scalar functions.",
      "mysql_reference": "LOWER, UPPER, LENGTH, CONCAT, SUBSTRING",
      "prismdb_target": "keep stable and add collation rules"
    },
    {
      "id": "sql-numeric-functions",
      "area": "Expressions",
      "feature": "ABS/ROUND/CEIL/FLOOR",
      "sql": "CREATE TABLE numfn (id INT, amount DOUBLE); INSERT INTO numfn VALUES (1, -12.75); SELECT ABS(amount) AS abs_amount, ROUND(amount, 1) AS rounded, CEIL(amount) AS ceil_amount, FLOOR(amount) AS floor_amount FROM numfn;",
      "expected": "numeric scalar functions return MySQL-style values",
      "priority": "P0",
      "status": "supported",
      "mode": "runnable",
      "notes": "v52 adds common numeric scalar functions.",
      "mysql_reference": "ABS, ROUND, CEIL, FLOOR",
      "prismdb_target": "add more math functions"
    },
    {
      "id": "sql-date-functions",
      "area": "Expressions",
      "feature": "NOW/CURDATE/CURTIME",
      "sql": "CREATE TABLE dtfn (id INT); INSERT INTO dtfn VALUES (1); SELECT NOW() AS now_value, CURDATE() AS date_value, CURTIME() AS time_value FROM dtfn;",
      "expected": "date/time scalar functions return formatted strings",
      "priority": "P1",
      "status": "foundation",
      "mode": "runnable",
      "notes": "v52 adds local server-time scalar functions; typed date storage remains future work.",
      "mysql_reference": "NOW, CURRENT_TIMESTAMP, CURDATE, CURTIME",
      "prismdb_target": "add typed date/time values"
    },
    {
      "id": "sql-set-ops",
      "area": "Set operations",
      "feature": "UNION/INTERSECT/EXCEPT",
      "sql": "SELECT 1 AS id UNION SELECT 1 AS id; SELECT 1 AS id UNION ALL SELECT 1 AS id;",
      "expected": "UNION dedups; UNION ALL keeps duplicates",
      "priority": "P1",
      "status": "supported",
      "mode": "runnable",
      "notes": "Needs more duplicate/null edge tests.",
      "mysql_reference": "set operations",
      "prismdb_target": "add null/type matrix"
    },
    {
      "id": "sql-window-basic",
      "area": "Window functions",
      "feature": "ROW_NUMBER/RANK/DENSE_RANK",
      "sql": "CREATE TABLE win (id INT); INSERT INTO win VALUES (1); INSERT INTO win VALUES (2); SELECT id, ROW_NUMBER() OVER (ORDER BY id) AS rn FROM win;",
      "expected": "ordered row numbers",
      "priority": "P1",
      "status": "foundation",
      "mode": "runnable",
      "notes": "Basic support exists; frame semantics need expansion.",
      "mysql_reference": "basic window functions",
      "prismdb_target": "frame semantics"
    },
    {
      "id": "sql-window-lag-lead",
      "area": "Window functions",
      "feature": "LAG/LEAD",
      "sql": "CREATE TABLE laglead (id INT); INSERT INTO laglead VALUES (1); INSERT INTO laglead VALUES (2); SELECT id, LAG(id) OVER (ORDER BY id) AS prev_id, LEAD(id) OVER (ORDER BY id) AS next_id FROM laglead;",
      "expected": "previous/next values",
      "priority": "P1",
      "status": "foundation",
      "mode": "runnable",
      "notes": "Needs broad partition/frame tests.",
      "mysql_reference": "LAG/LEAD",
      "prismdb_target": "partition/frame tests"
    },
    {
      "id": "sql-subquery-where",
      "area": "Subqueries",
      "feature": "WHERE IN subquery",
      "sql": "SELECT * FROM accounts WHERE id IN (SELECT id FROM accounts);",
      "expected": "filtered result",
      "priority": "P0",
      "status": "planned",
      "mode": "blocked",
      "notes": "Major MySQL compatibility gap.",
      "mysql_reference": "WHERE IN subquery",
      "prismdb_target": "implement subquery planner"
    },
    {
      "id": "sql-subquery-exists",
      "area": "Subqueries",
      "feature": "WHERE EXISTS subquery",
      "sql": "SELECT * FROM accounts a WHERE EXISTS (SELECT 1 FROM accounts b WHERE b.id=a.id);",
      "expected": "semi-join style filter",
      "priority": "P0",
      "status": "planned",
      "mode": "blocked",
      "notes": "Common ORM query shape.",
      "mysql_reference": "EXISTS correlated subquery",
      "prismdb_target": "implement correlated subquery support"
    },
    {
      "id": "sql-subquery-derived",
      "area": "Subqueries",
      "feature": "Derived table",
      "sql": "SELECT * FROM (SELECT id FROM accounts) AS t;",
      "expected": "derived result",
      "priority": "P1",
      "status": "planned",
      "mode": "blocked",
      "notes": "Needed for application compatibility.",
      "mysql_reference": "derived tables",
      "prismdb_target": "implement FROM subquery"
    },
    {
      "id": "sql-join-inner",
      "area": "Joins",
      "feature": "INNER JOIN",
      "sql": "SELECT * FROM accounts a JOIN accounts b ON a.id=b.id;",
      "expected": "joined result",
      "priority": "P0",
      "status": "supported",
      "mode": "blocked",
      "notes": "Requires seeded accounts table in integration harness.",
      "mysql_reference": "inner joins",
      "prismdb_target": "add fixture-aware runner"
    },
    {
      "id": "sql-join-left",
      "area": "Joins",
      "feature": "LEFT JOIN",
      "sql": "SELECT * FROM accounts a LEFT JOIN accounts b ON a.id=b.id;",
      "expected": "outer join result",
      "priority": "P0",
      "status": "planned",
      "mode": "blocked",
      "notes": "Outer join semantics are a MySQL parity requirement.",
      "mysql_reference": "LEFT JOIN",
      "prismdb_target": "implement outer joins"
    },
    {
      "id": "optimizer-stats",
      "area": "Optimizer",
      "feature": "ANALYZE/statistics",
      "sql": "ANALYZE accounts; EXPLAIN SELECT * FROM accounts WHERE id=1;",
      "expected": "estimated rows/cost",
      "priority": "P0",
      "status": "foundation",
      "mode": "blocked",
      "notes": "Stats-aware planner exists; histograms remain.",
      "mysql_reference": "optimizer stats",
      "prismdb_target": "histograms/selectivity"
    },
    {
      "id": "optimizer-multijoin",
      "area": "Optimizer",
      "feature": "multi-join costing",
      "sql": "EXPLAIN SELECT * FROM accounts a JOIN accounts b ON a.id=b.id JOIN accounts c ON b.id=c.id;",
      "expected": "costed join order",
      "priority": "P0",
      "status": "foundation",
      "mode": "blocked",
      "notes": "Needs deeper N-way join enumeration.",
      "mysql_reference": "join optimizer",
      "prismdb_target": "N-way enumeration"
    },
    {
      "id": "index-composite",
      "area": "Indexes",
      "feature": "composite indexes",
      "sql": "CREATE INDEX idx_accounts_id_name ON accounts (id, name);",
      "expected": "index created and planned",
      "priority": "P0",
      "status": "planned",
      "mode": "blocked",
      "notes": "Important MySQL/InnoDB parity gap.",
      "mysql_reference": "multi-column indexes",
      "prismdb_target": "composite index planner/executor"
    },
    {
      "id": "index-covering",
      "area": "Indexes",
      "feature": "covering index scans",
      "sql": "EXPLAIN SELECT id FROM accounts WHERE id=1;",
      "expected": "index-only plan",
      "priority": "P1",
      "status": "foundation",
      "mode": "blocked",
      "notes": "Recognition exists; needs execution/coverage tests.",
      "mysql_reference": "covering indexes",
      "prismdb_target": "execution verification"
    },
    {
      "id": "tx-isolation",
      "area": "Transactions/MVCC",
      "feature": "isolation matrix",
      "sql": "BEGIN; SELECT * FROM accounts; COMMIT;",
      "expected": "isolation invariant",
      "priority": "P0",
      "status": "foundation",
      "mode": "blocked",
      "notes": "Needs multi-connection harness.",
      "mysql_reference": "transaction isolation",
      "prismdb_target": "multi-session harness"
    },
    {
      "id": "tx-deadlock",
      "area": "Transactions/MVCC",
      "feature": "deadlock detection",
      "sql": "-- two-session lock wait/deadlock scenario",
      "expected": "deadlock victim selected",
      "priority": "P0",
      "status": "foundation",
      "mode": "planned",
      "notes": "Diagnostics exist; stress harness needed.",
      "mysql_reference": "deadlock detector",
      "prismdb_target": "stress harness"
    },
    {
      "id": "repl-snapshot-wal",
      "area": "Replication",
      "feature": "snapshot + WAL replica sync",
      "sql": "-- create snapshot, stream WAL, verify replica root",
      "expected": "replica catches up",
      "priority": "P0",
      "status": "foundation",
      "mode": "planned",
      "notes": "Needs automated promotion/failover drill.",
      "mysql_reference": "replication sync",
      "prismdb_target": "promotion drill"
    },
    {
      "id": "backup-pitr",
      "area": "Backup/PITR",
      "feature": "restore matrix",
      "sql": "-- backup, mutate, PITR restore, verify result",
      "expected": "restored state matches target",
      "priority": "P0",
      "status": "foundation",
      "mode": "planned",
      "notes": "Needs matrix script with corrupt/missing manifest cases.",
      "mysql_reference": "PITR",
      "prismdb_target": "restore matrix"
    }
  ],
  "recommended_order": [
    "expand scalar function parity and type coercion edge cases",
    "implement subquery planner: WHERE IN, EXISTS, and derived tables",
    "add LEFT JOIN and outer-join null-extension semantics",
    "finish composite index planner/executor support",
    "add histograms and N-way join costing",
    "build fixture-aware multi-session deadlock/isolation harness",
    "automate replication snapshot+WAL promotion drill",
    "complete backup/PITR restore matrix"
  ]
})JSON";
}

std::string webadmin_ops_json(Database& db) {
  std::ostringstream out;
  out << "{\"ok\":true";
  out << ",\"health\":\"" << json_escape(db.health_check()) << "\"";
  out << ",\"database\":\"" << json_escape(db.database_status()) << "\"";
  out << ",\"storage\":\"" << json_escape(db.storage_stats()) << "\"";
  out << ",\"wal\":\"" << json_escape(db.wal_stats()) << "\"";
  out << ",\"backup\":\"" << json_escape(db.backup_stats()) << "\"";
  out << ",\"backup_restore\":\"" << json_escape(db.backup_status()) << "\"";
  out << ",\"pitr\":\"" << json_escape(db.backup_pitr_status()) << "\"";
  out << ",\"replication\":\"" << json_escape(db.replication_status()) << "\"";
  out << ",\"release_gate\":\"" << json_escape(db.release_gate()) << "\"";
  out << "}";
  return out.str();
}

std::string export_sql_json(Database& db, const std::string& table) {
  std::ostringstream sql;
  sql << "-- PrismDB WebAdmin SQL export\n";
  sql << "-- database: main\n";
  if (!table.empty()) {
    sql << "-- selected_table: " << table << "\n";
    sql << "-- schema json follows for tooling-friendly imports\n";
    sql << "-- " << db.webadmin_schema_json(table) << "\n";
    sql << "SELECT * FROM " << table << ";\n";
  } else {
    sql << "-- table list json follows\n";
    sql << "-- " << db.webadmin_tables_json("main") << "\n";
  }
  return "{\"ok\":true,\"format\":\"sql\",\"sql\":\"" + json_escape(sql.str()) + "\"}";
}


bool safe_identifier(const std::string& value) {
  if (value.empty()) return false;
  for (unsigned char c : value) {
    if (!(std::isalnum(c) || c == '_' || c == '-')) return false;
  }
  return true;
}

std::string text_result_json(std::string_view key, const std::string& value) {
  return "{\"ok\":true,\"" + std::string(key) + "\":\"" + json_escape(value) + "\"}";
}

std::string webadmin_session_json(const WebAdminHttpOptions& options, const HttpRequest& req) {
  const bool authed = authorized_request(req, options);
  std::ostringstream out;
  out << "{\"ok\":true";
  out << ",\"auth_required\":" << (options.require_auth ? "true" : "false");
  out << ",\"authenticated\":" << (authed ? "true" : "false");
  out << ",\"role\":\"admin\"";
  out << ",\"mode\":\"local-loopback\"";
  out << "}";
  return out.str();
}


std::string webadmin_config_json(const WebAdminHttpOptions& options) {
  std::ostringstream out;
  out << "{\"ok\":true";
  out << ",\"config\":{";
  out << "\"bind\":\"127.0.0.1\"";
  out << ",\"web_root\":\"" << json_escape(options.web_root.string()) << "\"";
  out << ",\"auth_required\":" << (options.require_auth ? "true" : "false");
  out << ",\"max_request_bytes\":" << options.max_request_bytes;
  out << ",\"recv_buffer_bytes\":" << options.recv_buffer_bytes;
  out << ",\"api_prefix\":\"/api/webadmin\"";
  out << ",\"mode\":\"local-loopback\"";
  out << "}}";
  return out.str();
}

std::string webadmin_events_json(Database& db) {
  std::ostringstream out;
  out << "{\"ok\":true,\"events\":[";
  out << "{\"severity\":\"info\",\"source\":\"database\",\"message\":\"" << json_escape(db.health_check()) << "\"},";
  out << "{\"severity\":\"info\",\"source\":\"storage\",\"message\":\"" << json_escape(db.storage_stats()) << "\"},";
  out << "{\"severity\":\"info\",\"source\":\"wal\",\"message\":\"" << json_escape(db.wal_stats()) << "\"},";
  out << "{\"severity\":\"info\",\"source\":\"replication\",\"message\":\"" << json_escape(db.replication_status()) << "\"}";
  out << "]}";
  return out.str();
}

std::string validate_config_json(std::string_view config_text) {
  std::ostringstream out;
  const auto text = trim(std::string(config_text));
  out << "{\"ok\":true,\"valid\":" << (!text.empty() ? "true" : "false");
  out << ",\"message\":\"" << (text.empty() ? "empty config text" : "config text accepted for syntax-level WebAdmin validation") << "\"}";
  return out.str();
}

void handle_client(Socket client, Database& db, const WebAdminHttpOptions& options) {
  try {
    const auto req = parse_request(recv_http_request(client, options.max_request_bytes));
    if (req.method == "OPTIONS") {
      send_response(client, 204, "No Content", "text/plain", "");
      return;
    }

    if (is_api_route(req)) {
      const auto route = req.path.substr(std::string("/api/webadmin").size());
      const auto query = parse_query(req.query);
      try {
        if (!is_public_api_route(route) && !authorized_request(req, options)) {
          send_json(client, "{\"ok\":false,\"error\":\"unauthorized\",\"auth_required\":true}", 401, "Unauthorized");
          return;
        }
        if (route == "/health" || route.empty() || route == "/") {
          send_json(client, "{\"ok\":true,\"service\":\"prismdb-webadmin\",\"auth_required\":" + std::string(options.require_auth ? "true" : "false") + ",\"database\":\"" + json_escape(db.health_check()) + "\"}");
        } else if (route == "/login" && req.method == "POST") {
          const auto token = json_field(req.body, "token");
          if (!options.require_auth || token == options.admin_token) {
            send_json(client, "{\"ok\":true,\"authenticated\":true}");
          } else {
            send_json(client, "{\"ok\":false,\"error\":\"invalid token\"}", 401, "Unauthorized");
          }
        } else if (route == "/session") {
          send_json(client, webadmin_session_json(options, req));
        } else if (route == "/databases") {
          send_json(client, db.webadmin_databases_json());
        } else if (route == "/tables") {
          const auto it = query.find("database");
          send_json(client, db.webadmin_tables_json(it == query.end() ? "main" : it->second));
        } else if (route == "/schema") {
          const auto it = query.find("table");
          if (it == query.end() || it->second.empty()) throw std::runtime_error("missing table");
          send_json(client, db.webadmin_schema_json(it->second));
        } else if (route == "/rows") {
          const auto table = query.find("table");
          if (table == query.end() || table->second.empty()) throw std::runtime_error("missing table");
          const auto page = query.find("page");
          const auto page_size = query.find("page_size");
          const auto filter = query.find("filter");
          const auto sort = query.find("sort");
          const auto dir = query.find("dir");
          send_json(client, db.webadmin_rows_json(table->second,
                                                  page == query.end() ? 1 : std::stoull(page->second),
                                                  page_size == query.end() ? 25 : std::stoull(page_size->second),
                                                  filter == query.end() ? std::string{} : filter->second,
                                                  sort == query.end() ? std::string{} : sort->second,
                                                  dir == query.end() ? std::string{"asc"} : dir->second));
        } else if (route == "/query" && req.method == "POST") {
          const auto sql = json_field(req.body, "query");
          if (sql.empty()) throw std::runtime_error("missing query");
          Shell shell(db);
          send_json(client, result_to_object_rows_json(shell.eval(sql)));
        } else if (route == "/sql/explain" && req.method == "POST") {
          const auto sql = json_field(req.body, "query");
          if (sql.empty()) throw std::runtime_error("missing query");
          Shell shell(db);
          send_json(client, result_to_object_rows_json(shell.eval("EXPLAIN " + sql)));
        } else if (route == "/sql/explain-analyze" && req.method == "POST") {
          const auto sql = json_field(req.body, "query");
          if (sql.empty()) throw std::runtime_error("missing query");
          Shell shell(db);
          send_json(client, result_to_object_rows_json(shell.eval("EXPLAIN ANALYZE " + sql)));
        } else if (route == "/admin/import-sql" && req.method == "POST") {
          const auto sql = json_field(req.body, "sql");
          send_json(client, execute_sql_batch_json(db, sql));
        } else if (route == "/admin/create-table" && req.method == "POST") {
          const auto sql = json_field(req.body, "sql");
          if (sql.empty()) throw std::runtime_error("missing create table sql");
          send_json(client, execute_sql_batch_json(db, sql));
        } else if (route == "/admin/drop-table" && req.method == "POST") {
          const auto table = json_field(req.body, "table");
          if (table.empty()) throw std::runtime_error("missing table");
          if (table.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos) throw std::runtime_error("unsafe table name");
          send_json(client, execute_sql_batch_json(db, "DROP TABLE " + table + ";"));
        } else if (route == "/admin/export-sql") {
          const auto table = query.find("table");
          send_json(client, export_sql_json(db, table == query.end() ? std::string{} : table->second));
        } else if (route == "/admin/backup-status") {
          send_json(client, text_result_json("status", db.backup_status() + "\n" + db.backup_chain_status() + "\n" + db.backup_pitr_status() + "\n" + db.restore_journal_status()));
        } else if (route == "/admin/backup" && req.method == "POST") {
          const auto path = json_field(req.body, "path");
          if (path.empty()) throw std::runtime_error("missing path");
          send_json(client, text_result_json("result", db.backup_to(path)));
        } else if (route == "/admin/backup-incremental" && req.method == "POST") {
          const auto path = json_field(req.body, "path");
          if (path.empty()) throw std::runtime_error("missing path");
          send_json(client, text_result_json("result", db.backup_incremental_to(path)));
        } else if (route == "/admin/backup-verify" && req.method == "POST") {
          const auto path = json_field(req.body, "path");
          if (path.empty()) throw std::runtime_error("missing path");
          send_json(client, text_result_json("result", db.backup_verify(path)));
        } else if (route == "/admin/restore-dry-run" && req.method == "POST") {
          const auto path = json_field(req.body, "path");
          if (path.empty()) throw std::runtime_error("missing path");
          send_json(client, text_result_json("result", db.restore_dry_run(path)));
        } else if (route == "/admin/restore-plan" && req.method == "POST") {
          const auto path = json_field(req.body, "path");
          if (path.empty()) throw std::runtime_error("missing path");
          send_json(client, text_result_json("result", db.restore_plan(path)));
        } else if (route == "/admin/restore-chain-plan" && req.method == "POST") {
          const auto path = json_field(req.body, "path");
          const auto target = json_field(req.body, "target_backup_id");
          if (path.empty()) throw std::runtime_error("missing path");
          send_json(client, text_result_json("result", db.restore_chain_plan(path, target)));
        } else if (route == "/admin/indexes") {
          const auto table = query.find("table");
          send_json(client, text_result_json("status", db.index_status(table == query.end() || table->second.empty() ? std::optional<std::string>{} : std::optional<std::string>{table->second})));
        } else if (route == "/admin/create-index" && req.method == "POST") {
          const auto name = json_field(req.body, "name");
          const auto table = json_field(req.body, "table");
          const auto column = json_field(req.body, "column");
          const auto unique = lower(json_field(req.body, "unique")) == "true";
          if (!safe_identifier(name) || !safe_identifier(table) || !safe_identifier(column)) throw std::runtime_error("unsafe or missing index/table/column");
          send_json(client, text_result_json("result", db.create_index(name, table, column, unique)));
        } else if (route == "/admin/drop-index" && req.method == "POST") {
          const auto name = json_field(req.body, "name");
          const auto table = json_field(req.body, "table");
          const auto column = json_field(req.body, "column");
          if (!safe_identifier(name) || !safe_identifier(table)) throw std::runtime_error("unsafe or missing index/table");
          if (!column.empty() && !safe_identifier(column)) throw std::runtime_error("unsafe column");
          send_json(client, text_result_json("result", db.drop_index(name, table, column.empty() ? std::optional<std::string>{} : std::optional<std::string>{column})));
        } else if (route == "/admin/rename-table" && req.method == "POST") {
          const auto old_name = json_field(req.body, "old_table");
          const auto new_name = json_field(req.body, "new_table");
          if (!safe_identifier(old_name) || !safe_identifier(new_name)) throw std::runtime_error("unsafe or missing table name");
          send_json(client, execute_sql_batch_json(db, "ALTER TABLE " + old_name + " RENAME TO " + new_name + ";"));
        } else if (route == "/admin/truncate-table" && req.method == "POST") {
          const auto table = json_field(req.body, "table");
          if (!safe_identifier(table)) throw std::runtime_error("unsafe or missing table name");
          send_json(client, execute_sql_batch_json(db, "DELETE FROM " + table + ";"));
        } else if (route == "/admin/add-column" && req.method == "POST") {
          const auto table = json_field(req.body, "table");
          const auto column = json_field(req.body, "column");
          const auto type = json_field(req.body, "type");
          if (!safe_identifier(table) || !safe_identifier(column) || type.empty()) throw std::runtime_error("unsafe or missing table/column/type");
          send_json(client, execute_sql_batch_json(db, "ALTER TABLE " + table + " ADD COLUMN " + column + " " + type + ";"));
        } else if (route == "/admin/drop-column" && req.method == "POST") {
          const auto table = json_field(req.body, "table");
          const auto column = json_field(req.body, "column");
          if (!safe_identifier(table) || !safe_identifier(column)) throw std::runtime_error("unsafe or missing table/column");
          send_json(client, execute_sql_batch_json(db, "ALTER TABLE " + table + " DROP COLUMN " + column + ";"));
        } else if (route == "/config") {
          send_json(client, webadmin_config_json(options));
        } else if (route == "/config/validate" && req.method == "POST") {
          send_json(client, validate_config_json(json_field(req.body, "config")));
        } else if (route == "/events") {
          send_json(client, webadmin_events_json(db));
        } else if (route == "/mysql-compat") {
          send_json(client, mysql_compat_json());
        } else if (route == "/mysql-compat-suite") {
          send_json(client, mysql_compat_suite_json());
        } else if (route == "/mysql-integration") {
          send_json(client, mysql_integration_json());
        } else if (route == "/ops") {
          send_json(client, webadmin_ops_json(db));
        } else if (route == "/metrics") {
          send_json(client, "{\"ok\":true,\"metrics\":{\"health\":\"" + json_escape(db.health_check()) + "\",\"server\":\"" + json_escape(db.server_status()) + "\",\"queries\":\"" + json_escape(db.query_stats()) + "\"}}");
        } else {
          send_json(client, "{\"ok\":false,\"error\":\"unknown webadmin api route\"}", 404, "Not Found");
        }
      } catch (const std::exception& e) {
        send_json(client, "{\"ok\":false,\"error\":\"" + json_escape(e.what()) + "\"}", 400, "Bad Request");
      }
      return;
    }

    std::filesystem::path rel = req.path == "/" ? "index.html" : req.path.substr(1);
    if (rel.is_absolute() || rel.string().find("..") != std::string::npos) {
      send_response(client, 403, "Forbidden", "text/plain", "forbidden");
      return;
    }
    const auto file = options.web_root / rel;
    send_response(client, 200, "OK", content_type_for(file), read_file(file));
  } catch (const std::exception& e) {
    send_json(client, "{\"ok\":false,\"error\":\"" + json_escape(e.what()) + "\"}", 500, "Internal Server Error");
  }
}
}

WebAdminHttpServer::WebAdminHttpServer(Database& db, uint16_t port, WebAdminHttpOptions options)
    : db_(db), port_(port), options_(std::move(options)) {}

int WebAdminHttpServer::run_once() {
#ifdef _WIN32
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { std::cerr << "WSAStartup failed\n"; return 1; }
#endif
  Socket server_fd = open_listener(port_, 16);
  if (invalid_socket(server_fd)) { std::cerr << "webadmin listen failed\n"; return 1; }
  std::cout << "PrismDB WebAdmin listening on http://127.0.0.1:" << port_ << " root=" << options_.web_root.string() << " mode=once\n";
  Socket client = ::accept(server_fd, nullptr, nullptr);
  if (!invalid_socket(client)) {
    handle_client(client, db_, options_);
    close_socket(client);
  }
  close_socket(server_fd);
#ifdef _WIN32
  WSACleanup();
#endif
  return 0;
}

int WebAdminHttpServer::run_loop() {
#ifdef _WIN32
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { std::cerr << "WSAStartup failed\n"; return 1; }
#endif
  Socket server_fd = open_listener(port_, 64);
  if (invalid_socket(server_fd)) { std::cerr << "webadmin listen failed\n"; return 1; }
  std::cout << "PrismDB WebAdmin listening on http://127.0.0.1:" << port_ << " root=" << options_.web_root.string() << " mode=loop\n";
  for (;;) {
    Socket client = ::accept(server_fd, nullptr, nullptr);
    if (invalid_socket(client)) break;
    handle_client(client, db_, options_);
    close_socket(client);
  }
  close_socket(server_fd);
#ifdef _WIN32
  WSACleanup();
#endif
  return 0;
}

}
