#pragma once
#include "query/executor.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace prism {

enum class ResultPayloadKind : uint8_t {
  Full = 1,
  Schema = 2,
  Rows = 3,
  End = 4
};

class ResultCodec {
public:
  static constexpr uint32_t magic = 0x41524f57u; // AROW
  static constexpr uint16_t version = 1;

  static std::string encode_full(const QueryResult& result);
  static std::string encode_schema(const QueryResult& result);
  static std::string encode_rows(const QueryResult& result, std::size_t begin, std::size_t end);
  static std::string encode_end(std::string_view message = "ok");
  static std::string encode_json(const QueryResult& result);
  static QueryResult decode_payload(std::string_view payload, ResultPayloadKind* kind = nullptr);
};

}
