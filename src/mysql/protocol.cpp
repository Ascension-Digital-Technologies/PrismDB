#include "mysql/protocol.hpp"

#include <algorithm>
#include <cstring>

namespace prismdb::mysql {
namespace {
void push_lenenc(std::vector<std::uint8_t>& out, std::uint64_t value) {
  if (value < 251) {
    out.push_back(static_cast<std::uint8_t>(value));
  } else if (value <= 0xffffu) {
    out.push_back(0xfc);
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
  } else {
    out.push_back(0xfe);
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
  }
}

void push_string(std::vector<std::uint8_t>& out, const std::string& value) {
  out.insert(out.end(), value.begin(), value.end());
}

void push_lenenc_string(std::vector<std::uint8_t>& out, const std::string& value) {
  push_lenenc(out, value.size());
  push_string(out, value);
}
} // namespace

std::vector<std::uint8_t> make_packet(std::uint8_t sequence, const std::vector<std::uint8_t>& payload) {
  std::vector<std::uint8_t> out;
  const std::uint32_t size = static_cast<std::uint32_t>(payload.size());
  out.push_back(static_cast<std::uint8_t>(size));
  out.push_back(static_cast<std::uint8_t>(size >> 8));
  out.push_back(static_cast<std::uint8_t>(size >> 16));
  out.push_back(sequence);
  out.insert(out.end(), payload.begin(), payload.end());
  return out;
}

std::vector<std::uint8_t> make_handshake_packet(std::uint32_t connection_id) {
  std::vector<std::uint8_t> p;
  const std::string version = "8.0.36-prismdb-compat";
  const std::string salt1 = "prismdb1";
  const std::string salt2 = "prismdb-auth-salt";
  const std::uint32_t caps = CapabilityFlags::connect_with_db | CapabilityFlags::protocol_41 | CapabilityFlags::transactions | CapabilityFlags::secure_connection | CapabilityFlags::multi_results | CapabilityFlags::plugin_auth | CapabilityFlags::deprecate_eof;

  p.push_back(0x0a);
  push_string(p, version);
  p.push_back(0x00);
  for (int i = 0; i < 4; ++i) p.push_back(static_cast<std::uint8_t>(connection_id >> (8 * i)));
  push_string(p, salt1);
  p.push_back(0x00);
  p.push_back(static_cast<std::uint8_t>(caps));
  p.push_back(static_cast<std::uint8_t>(caps >> 8));
  p.push_back(0x21); // utf8_general_ci
  p.push_back(0x02); // autocommit
  p.push_back(0x00);
  p.push_back(static_cast<std::uint8_t>(caps >> 16));
  p.push_back(static_cast<std::uint8_t>(caps >> 24));
  p.push_back(21);
  p.insert(p.end(), 10, 0x00);
  push_string(p, salt2);
  p.push_back(0x00);
  push_string(p, "mysql_native_password");
  p.push_back(0x00);
  return make_packet(0, p);
}

std::vector<std::uint8_t> make_ok_packet(std::uint8_t sequence, std::uint64_t affected_rows, const std::string& info) {
  std::vector<std::uint8_t> p;
  p.push_back(0x00);
  push_lenenc(p, affected_rows);
  push_lenenc(p, 0);
  p.push_back(0x02); p.push_back(0x00);
  p.push_back(0x00); p.push_back(0x00);
  push_string(p, info);
  return make_packet(sequence, p);
}

std::vector<std::uint8_t> make_sqlstate_error_packet(std::uint8_t sequence, std::uint16_t code, const std::string& sqlstate, const std::string& message) {
  std::vector<std::uint8_t> p;
  p.push_back(0xff);
  p.push_back(static_cast<std::uint8_t>(code));
  p.push_back(static_cast<std::uint8_t>(code >> 8));
  std::string state = sqlstate.empty() ? "HY000" : sqlstate.substr(0, 5);
  while (state.size() < 5) state.push_back('0');
  push_string(p, "#" + state);
  push_string(p, message);
  return make_packet(sequence, p);
}

std::vector<std::uint8_t> make_error_packet(std::uint8_t sequence, std::uint16_t code, const std::string& message) {
  return make_sqlstate_error_packet(sequence, code, "HY000", message);
}

std::vector<std::uint8_t> make_text_resultset(std::uint8_t sequence, const QueryResult& result) {
  if (!result.ok) return make_error_packet(sequence, 1105, result.error.empty() ? "PrismDB MySQL compatibility error" : result.error);
  std::vector<std::uint8_t> out;
  std::vector<std::uint8_t> p;
  push_lenenc(p, result.columns.size());
  auto pkt = make_packet(sequence++, p);
  out.insert(out.end(), pkt.begin(), pkt.end());

  for (const auto& col : result.columns) {
    p.clear();
    push_lenenc_string(p, "def");
    push_lenenc_string(p, "prismdb");
    push_lenenc_string(p, "");
    push_lenenc_string(p, "");
    push_lenenc_string(p, col);
    push_lenenc_string(p, col);
    p.push_back(0x0c);
    p.push_back(0x21); p.push_back(0x00);
    p.push_back(0xff); p.push_back(0xff); p.push_back(0xff); p.push_back(0x00);
    p.push_back(0xfd); // VAR_STRING
    p.push_back(0x00); p.push_back(0x00);
    p.push_back(0x00);
    p.push_back(0x00); p.push_back(0x00);
    pkt = make_packet(sequence++, p);
    out.insert(out.end(), pkt.begin(), pkt.end());
  }

  pkt = make_ok_packet(sequence++);
  out.insert(out.end(), pkt.begin(), pkt.end());

  for (const auto& row : result.rows) {
    p.clear();
    for (const auto& cell : row) push_lenenc_string(p, cell);
    pkt = make_packet(sequence++, p);
    out.insert(out.end(), pkt.begin(), pkt.end());
  }

  pkt = make_ok_packet(sequence++);
  out.insert(out.end(), pkt.begin(), pkt.end());
  return out;
}

std::vector<std::uint8_t> make_stmt_prepare_ok(std::uint8_t sequence, std::uint32_t statement_id, std::uint16_t columns, std::uint16_t params) {
  std::vector<std::uint8_t> p;
  p.push_back(0x00);
  for (int i = 0; i < 4; ++i) p.push_back(static_cast<std::uint8_t>(statement_id >> (8 * i)));
  p.push_back(static_cast<std::uint8_t>(columns));
  p.push_back(static_cast<std::uint8_t>(columns >> 8));
  p.push_back(static_cast<std::uint8_t>(params));
  p.push_back(static_cast<std::uint8_t>(params >> 8));
  p.push_back(0x00);
  p.push_back(0x00);
  p.push_back(0x00);
  return make_packet(sequence, p);
}

} // namespace prismdb::mysql

namespace prismdb::mysql {

std::vector<std::uint8_t> make_text_resultset_fast(std::uint8_t sequence, const QueryResult& result, const std::string& database, const std::string& table) {
  if (!result.ok) return make_sqlstate_error_packet(sequence, 1105, "HY000", result.error.empty() ? "PrismDB MySQL compatibility error" : result.error);
  std::vector<std::uint8_t> out;
  std::size_t estimate = 32 + (result.columns.size() * 96);
  for (const auto& row : result.rows) {
    estimate += 8;
    for (const auto& cell : row) estimate += cell.size() + 9;
  }
  out.reserve(estimate);

  std::vector<std::uint8_t> p;
  p.reserve(128);
  push_lenenc(p, result.columns.size());
  auto pkt = make_packet(sequence++, p);
  out.insert(out.end(), pkt.begin(), pkt.end());

  for (const auto& col : result.columns) {
    p.clear();
    push_lenenc_string(p, "def");
    push_lenenc_string(p, database.empty() ? "prismdb" : database);
    push_lenenc_string(p, table);
    push_lenenc_string(p, table);
    push_lenenc_string(p, col);
    push_lenenc_string(p, col);
    p.push_back(0x0c);
    p.push_back(0x21); p.push_back(0x00);
    p.push_back(0xff); p.push_back(0xff); p.push_back(0xff); p.push_back(0x00);
    p.push_back(0xfd);
    p.push_back(0x00); p.push_back(0x00);
    p.push_back(0x00);
    p.push_back(0x00); p.push_back(0x00);
    pkt = make_packet(sequence++, p);
    out.insert(out.end(), pkt.begin(), pkt.end());
  }

  pkt = make_ok_packet(sequence++);
  out.insert(out.end(), pkt.begin(), pkt.end());

  for (const auto& row : result.rows) {
    p.clear();
    p.reserve(row.size() * 16);
    for (const auto& cell : row) push_lenenc_string(p, cell);
    pkt = make_packet(sequence++, p);
    out.insert(out.end(), pkt.begin(), pkt.end());
  }

  pkt = make_ok_packet(sequence++);
  out.insert(out.end(), pkt.begin(), pkt.end());
  return out;
}

std::string resultset_encoder_status() {
  return "mysql_resultset_encoder=v65\nfast_text_resultset=enabled\nreserve_sizing=enabled\ndatabase_table_metadata=enabled\nzero_json_intermediate=planned";
}

} // namespace prismdb::mysql
