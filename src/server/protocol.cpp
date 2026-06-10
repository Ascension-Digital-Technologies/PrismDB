#include "server/protocol.hpp"
#include <cstring>
#include <stdexcept>

namespace prism {
namespace {
constexpr std::size_t header_size = 28;

void put_u16(std::vector<uint8_t>& out, std::size_t off, uint16_t v) {
  out[off] = static_cast<uint8_t>((v >> 8) & 0xff);
  out[off + 1] = static_cast<uint8_t>(v & 0xff);
}
void put_u32(std::vector<uint8_t>& out, std::size_t off, uint32_t v) {
  out[off] = static_cast<uint8_t>((v >> 24) & 0xff);
  out[off + 1] = static_cast<uint8_t>((v >> 16) & 0xff);
  out[off + 2] = static_cast<uint8_t>((v >> 8) & 0xff);
  out[off + 3] = static_cast<uint8_t>(v & 0xff);
}
void put_u64(std::vector<uint8_t>& out, std::size_t off, uint64_t v) {
  for (int i = 7; i >= 0; --i) out[off + static_cast<std::size_t>(7 - i)] = static_cast<uint8_t>((v >> (i * 8)) & 0xff);
}
uint16_t get_u16(const std::vector<uint8_t>& in, std::size_t off) {
  return static_cast<uint16_t>((uint16_t(in[off]) << 8) | uint16_t(in[off + 1]));
}
uint32_t get_u32(const std::vector<uint8_t>& in, std::size_t off) {
  return (uint32_t(in[off]) << 24) | (uint32_t(in[off + 1]) << 16) | (uint32_t(in[off + 2]) << 8) | uint32_t(in[off + 3]);
}
uint64_t get_u64(const std::vector<uint8_t>& in, std::size_t off) {
  uint64_t v = 0;
  for (std::size_t i = 0; i < 8; ++i) v = (v << 8) | uint64_t(in[off + i]);
  return v;
}
bool valid_type(uint16_t raw) {
  switch (static_cast<FrameType>(raw)) {
    case FrameType::Query:
    case FrameType::Auth:
    case FrameType::Prepare:
    case FrameType::Execute:
    case FrameType::Cancel:
    case FrameType::Hello:
    case FrameType::Result:
    case FrameType::ResultChunk:
    case FrameType::ResultEnd:
    case FrameType::Error:
    case FrameType::Ping:
    case FrameType::Pong:
    case FrameType::Ready:
      return true;
  }
  return false;
}
}

uint32_t BinaryProtocol::checksum(std::string_view payload) {
  uint32_t h = 2166136261u;
  for (unsigned char c : payload) {
    h ^= c;
    h *= 16777619u;
  }
  return h;
}

std::vector<uint8_t> BinaryProtocol::encode(const ProtocolFrame& frame) {
  const auto validation = validate_frame(frame);
  if (!validation.ok) throw std::runtime_error(validation.error);
  const uint32_t len = static_cast<uint32_t>(frame.payload.size());
  std::vector<uint8_t> out(header_size + frame.payload.size());
  put_u32(out, 0, ProtocolLimits::magic);
  put_u16(out, 4, ProtocolLimits::version);
  put_u16(out, 6, static_cast<uint16_t>(frame.type));
  put_u32(out, 8, frame.flags);
  put_u64(out, 12, frame.request_id);
  put_u32(out, 20, len);
  put_u32(out, 24, checksum(frame.payload));
  if (!frame.payload.empty()) std::memcpy(out.data() + header_size, frame.payload.data(), frame.payload.size());
  return out;
}

bool BinaryProtocol::try_decode(std::vector<uint8_t>& buffer, ProtocolFrame& out) {
  if (buffer.size() < header_size) return false;

  const uint32_t magic = get_u32(buffer, 0);
  const uint16_t version = get_u16(buffer, 4);
  const uint16_t raw_type = get_u16(buffer, 6);
  const uint32_t flags = get_u32(buffer, 8);
  const uint64_t request_id = get_u64(buffer, 12);
  const uint32_t payload_len = get_u32(buffer, 20);
  const uint32_t expected_checksum = get_u32(buffer, 24);

  if (magic != ProtocolLimits::magic || version != ProtocolLimits::version || !valid_type(raw_type) || payload_len > ProtocolLimits::max_payload_bytes) {
    buffer.clear();
    out = {FrameType::Error, 0, request_id, "invalid protocol frame header"};
    return true;
  }
  if (buffer.size() < header_size + payload_len) return false;

  std::string payload;
  payload.assign(reinterpret_cast<const char*>(buffer.data() + header_size), payload_len);
  buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(header_size + payload_len));

  if (checksum(payload) != expected_checksum) {
    out = {FrameType::Error, 0, request_id, "protocol payload checksum mismatch"};
    return true;
  }
  out = {static_cast<FrameType>(raw_type), flags, request_id, std::move(payload)};
  return true;
}


ProtocolValidation BinaryProtocol::validate_frame(const ProtocolFrame& frame) {
  if (frame.payload.size() > ProtocolLimits::max_payload_bytes) return {false, "protocol payload too large"};
  if ((frame.flags & ~ProtocolLimits::known_flags) != 0) return {false, "protocol frame contains unknown flags"};
  if ((frame.flags & ProtocolLimits::flag_binary) && (frame.flags & ProtocolLimits::flag_json)) return {false, "protocol frame cannot request binary and json payloads together"};
  if ((frame.flags & ProtocolLimits::flag_compressed) != 0) return {false, "protocol compression flag is reserved but not enabled in v0.99"};
  switch (frame.type) {
    case FrameType::Query:
    case FrameType::Auth:
    case FrameType::Prepare:
    case FrameType::Execute:
      if (frame.payload.empty()) return {false, "request payload cannot be empty"};
      break;
    case FrameType::Cancel:
    case FrameType::Hello:
    case FrameType::Ping:
      break;
    case FrameType::Result:
    case FrameType::ResultChunk:
    case FrameType::ResultEnd:
    case FrameType::Error:
    case FrameType::Pong:
    case FrameType::Ready:
      break;
  }
  return {true, {}};
}

std::string BinaryProtocol::type_name(FrameType type) {
  switch (type) {
    case FrameType::Query: return "query";
    case FrameType::Auth: return "auth";
    case FrameType::Prepare: return "prepare";
    case FrameType::Execute: return "execute";
    case FrameType::Cancel: return "cancel";
    case FrameType::Hello: return "hello";
    case FrameType::Result: return "result";
    case FrameType::ResultChunk: return "result_chunk";
    case FrameType::ResultEnd: return "result_end";
    case FrameType::Error: return "error";
    case FrameType::Ping: return "ping";
    case FrameType::Pong: return "pong";
    case FrameType::Ready: return "ready";
  }
  return "unknown";
}

std::string BinaryProtocol::capabilities() {
  return "protocol=v2 server=v0.99 frames=query,auth,prepare,execute,cancel,hello,ping results=binary,json chunking=true checksum=fnv1a max_payload=67108864 compression=reserved";
}
}
