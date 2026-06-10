#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace prismdb::mysql {

struct CapabilityFlags {
  static constexpr std::uint32_t connect_with_db = 0x00000008u;
  static constexpr std::uint32_t protocol_41 = 0x00000200u;
  static constexpr std::uint32_t transactions = 0x00002000u;
  static constexpr std::uint32_t secure_connection = 0x00008000u;
  static constexpr std::uint32_t multi_results = 0x00020000u;
  static constexpr std::uint32_t plugin_auth = 0x00080000u;
  static constexpr std::uint32_t deprecate_eof = 0x01000000u;
};

struct Packet {
  std::uint8_t sequence{0};
  std::vector<std::uint8_t> payload;
};

struct QueryResult {
  bool ok{true};
  std::string error;
  std::vector<std::string> columns;
  std::vector<std::vector<std::string>> rows;
  std::uint64_t affected_rows{0};
};

std::vector<std::uint8_t> make_packet(std::uint8_t sequence, const std::vector<std::uint8_t>& payload);
std::vector<std::uint8_t> make_handshake_packet(std::uint32_t connection_id);
std::vector<std::uint8_t> make_ok_packet(std::uint8_t sequence, std::uint64_t affected_rows = 0, const std::string& info = {});
std::vector<std::uint8_t> make_error_packet(std::uint8_t sequence, std::uint16_t code, const std::string& message);
std::vector<std::uint8_t> make_sqlstate_error_packet(std::uint8_t sequence, std::uint16_t code, const std::string& sqlstate, const std::string& message);
std::vector<std::uint8_t> make_text_resultset(std::uint8_t sequence, const QueryResult& result);
std::vector<std::uint8_t> make_text_resultset_fast(std::uint8_t sequence, const QueryResult& result, const std::string& database = "prismdb", const std::string& table = "");
std::string resultset_encoder_status();
std::vector<std::uint8_t> make_stmt_prepare_ok(std::uint8_t sequence, std::uint32_t statement_id, std::uint16_t columns, std::uint16_t params);

} // namespace prismdb::mysql
