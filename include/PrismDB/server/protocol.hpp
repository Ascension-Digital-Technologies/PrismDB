#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace prism {

enum class FrameType : uint16_t {
  Query = 1,
  Auth = 2,
  Prepare = 3,
  Execute = 4,
  Cancel = 5,
  Hello = 6,
  Result = 10,
  ResultChunk = 11,
  ResultEnd = 12,
  Error = 13,
  Ping = 20,
  Pong = 21,
  Ready = 22
};

struct ProtocolFrame {
  FrameType type = FrameType::Query;
  uint32_t flags = 0;
  uint64_t request_id = 0;
  std::string payload;

  // Legacy compatibility helpers for older server code/tests.
  uint8_t kind() const { return static_cast<uint8_t>(type); }
};

struct ProtocolLimits {
  static constexpr uint32_t magic = 0x41535444u; // ASTD
  static constexpr uint16_t version = 2;
  static constexpr uint32_t max_payload_bytes = 64u * 1024u * 1024u;
  static constexpr uint32_t flag_more = 1u << 0;
  static constexpr uint32_t flag_final = 1u << 1;
  static constexpr uint32_t flag_binary = 1u << 2;
  static constexpr uint32_t flag_json = 1u << 3;
  static constexpr uint32_t flag_compressed = 1u << 4;
  static constexpr uint32_t known_flags = flag_more | flag_final | flag_binary | flag_json | flag_compressed;
};

struct ProtocolValidation {
  bool ok = true;
  std::string error;
};

class BinaryProtocol {
public:
  static std::vector<uint8_t> encode(const ProtocolFrame& frame);
  static bool try_decode(std::vector<uint8_t>& buffer, ProtocolFrame& out);
  static ProtocolValidation validate_frame(const ProtocolFrame& frame);
  static std::string type_name(FrameType type);
  static std::string capabilities();
  static uint32_t checksum(std::string_view payload);
};
}
