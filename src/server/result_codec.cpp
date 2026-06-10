#include "server/result_codec.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace prism {
namespace {
void put_u8(std::string& out, uint8_t v) { out.push_back(static_cast<char>(v)); }
void put_u16(std::string& out, uint16_t v) {
  out.push_back(static_cast<char>((v >> 8) & 0xff));
  out.push_back(static_cast<char>(v & 0xff));
}
void put_u32(std::string& out, uint32_t v) {
  out.push_back(static_cast<char>((v >> 24) & 0xff));
  out.push_back(static_cast<char>((v >> 16) & 0xff));
  out.push_back(static_cast<char>((v >> 8) & 0xff));
  out.push_back(static_cast<char>(v & 0xff));
}
uint8_t get_u8(std::string_view in, std::size_t& off) {
  if (off + 1 > in.size()) throw std::runtime_error("truncated result payload");
  return static_cast<uint8_t>(in[off++]);
}
uint16_t get_u16(std::string_view in, std::size_t& off) {
  if (off + 2 > in.size()) throw std::runtime_error("truncated result payload");
  uint16_t v = (uint16_t(static_cast<unsigned char>(in[off])) << 8) | uint16_t(static_cast<unsigned char>(in[off + 1]));
  off += 2;
  return v;
}
uint32_t get_u32(std::string_view in, std::size_t& off) {
  if (off + 4 > in.size()) throw std::runtime_error("truncated result payload");
  uint32_t v = (uint32_t(static_cast<unsigned char>(in[off])) << 24) |
               (uint32_t(static_cast<unsigned char>(in[off + 1])) << 16) |
               (uint32_t(static_cast<unsigned char>(in[off + 2])) << 8) |
               uint32_t(static_cast<unsigned char>(in[off + 3]));
  off += 4;
  return v;
}
void put_string(std::string& out, std::string_view s) {
  if (s.size() > 0xffffffffu) throw std::runtime_error("result string too large");
  put_u32(out, static_cast<uint32_t>(s.size()));
  out.append(s.data(), s.size());
}
std::string read_string(std::string_view in, std::size_t& off) {
  const uint32_t len = get_u32(in, off);
  if (off + len > in.size()) throw std::runtime_error("truncated result string");
  std::string s(in.substr(off, len));
  off += len;
  return s;
}
void write_header(std::string& out, ResultPayloadKind kind) {
  put_u32(out, ResultCodec::magic);
  put_u16(out, ResultCodec::version);
  put_u8(out, static_cast<uint8_t>(kind));
  put_u8(out, 0); // reserved for alignment/future flags
}
void write_columns(std::string& out, const std::vector<std::string>& columns) {
  put_u32(out, static_cast<uint32_t>(columns.size()));
  for (const auto& col : columns) put_string(out, col);
}
void write_rows(std::string& out, const std::vector<std::vector<std::string>>& rows, std::size_t begin, std::size_t end) {
  end = std::min(end, rows.size());
  if (begin > end) begin = end;
  put_u32(out, static_cast<uint32_t>(end - begin));
  for (std::size_t i = begin; i < end; ++i) {
    put_u32(out, static_cast<uint32_t>(rows[i].size()));
    for (const auto& cell : rows[i]) put_string(out, cell);
  }
}
void write_message(std::string& out, std::string_view message) { put_string(out, message); }
}

std::string ResultCodec::encode_full(const QueryResult& result) {
  std::string out;
  out.reserve(32 + result.columns.size() * 16 + result.rows.size() * 32 + result.message.size());
  write_header(out, ResultPayloadKind::Full);
  write_columns(out, result.columns);
  write_rows(out, result.rows, 0, result.rows.size());
  write_message(out, result.message);
  return out;
}

std::string ResultCodec::encode_schema(const QueryResult& result) {
  std::string out;
  out.reserve(32 + result.columns.size() * 16 + result.message.size());
  write_header(out, ResultPayloadKind::Schema);
  write_columns(out, result.columns);
  write_message(out, result.message);
  return out;
}

std::string ResultCodec::encode_rows(const QueryResult& result, std::size_t begin, std::size_t end) {
  std::string out;
  out.reserve(32 + (end > begin ? (end - begin) * 32 : 0));
  write_header(out, ResultPayloadKind::Rows);
  write_rows(out, result.rows, begin, end);
  return out;
}

std::string ResultCodec::encode_end(std::string_view message) {
  std::string out;
  out.reserve(16 + message.size());
  write_header(out, ResultPayloadKind::End);
  write_message(out, message);
  return out;
}


std::string ResultCodec::encode_json(const QueryResult& result) {
  auto esc = [](std::string_view text) {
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
  };
  std::string out;
  out.reserve(64 + result.message.size() + result.rows.size() * 32);
  out += "{\"version\":\"v0.99\",\"columns\":[";
  for (std::size_t i = 0; i < result.columns.size(); ++i) {
    if (i) out += ',';
    out += '"'; out += esc(result.columns[i]); out += '"';
  }
  out += "],\"rows\":[";
  for (std::size_t r = 0; r < result.rows.size(); ++r) {
    if (r) out += ',';
    out += '[';
    for (std::size_t c = 0; c < result.rows[r].size(); ++c) {
      if (c) out += ',';
      out += '"'; out += esc(result.rows[r][c]); out += '"';
    }
    out += ']';
  }
  out += "],\"message\":\"";
  out += esc(result.message);
  out += "\"}";
  return out;
}

QueryResult ResultCodec::decode_payload(std::string_view payload, ResultPayloadKind* kind) {
  std::size_t off = 0;
  const uint32_t got_magic = get_u32(payload, off);
  const uint16_t got_version = get_u16(payload, off);
  const auto got_kind = static_cast<ResultPayloadKind>(get_u8(payload, off));
  (void)get_u8(payload, off); // reserved
  if (got_magic != magic || got_version != version) throw std::runtime_error("invalid result payload header");
  if (kind) *kind = got_kind;

  QueryResult r;
  switch (got_kind) {
    case ResultPayloadKind::Full:
    case ResultPayloadKind::Schema: {
      const uint32_t cols = get_u32(payload, off);
      r.columns.reserve(cols);
      for (uint32_t i = 0; i < cols; ++i) r.columns.push_back(read_string(payload, off));
      if (got_kind == ResultPayloadKind::Full) {
        const uint32_t row_count = get_u32(payload, off);
        r.rows.reserve(row_count);
        for (uint32_t i = 0; i < row_count; ++i) {
          const uint32_t cells = get_u32(payload, off);
          std::vector<std::string> row;
          row.reserve(cells);
          for (uint32_t c = 0; c < cells; ++c) row.push_back(read_string(payload, off));
          r.rows.push_back(std::move(row));
        }
      }
      r.message = read_string(payload, off);
      break;
    }
    case ResultPayloadKind::Rows: {
      const uint32_t row_count = get_u32(payload, off);
      r.rows.reserve(row_count);
      for (uint32_t i = 0; i < row_count; ++i) {
        const uint32_t cells = get_u32(payload, off);
        std::vector<std::string> row;
        row.reserve(cells);
        for (uint32_t c = 0; c < cells; ++c) row.push_back(read_string(payload, off));
        r.rows.push_back(std::move(row));
      }
      break;
    }
    case ResultPayloadKind::End:
      r.message = read_string(payload, off);
      break;
    default:
      throw std::runtime_error("unknown result payload kind");
  }
  return r;
}

}
