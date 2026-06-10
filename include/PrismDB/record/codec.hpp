#pragma once
#include "record/value.hpp"
#include "schema/schema.hpp"
#include <cstdint>
#include <vector>
namespace prism { class Codec {
public:
  static std::vector<uint8_t> encode(const TableSchema& s,const Row& r);
  static Row decode(const TableSchema& s,const std::vector<uint8_t>& b);
  static Value decode_column(const TableSchema& s,const std::vector<uint8_t>& b,size_t column_index);
}; }
