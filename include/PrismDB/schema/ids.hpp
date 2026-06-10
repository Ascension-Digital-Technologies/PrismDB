#pragma once
#include <cstdint>
namespace prism {
using TableId = std::uint32_t;
using ColumnId = std::uint16_t;
using IndexId = std::uint32_t;
using SchemaVersion = std::uint32_t;
using UserId = std::uint32_t;
using RoleId = std::uint32_t;
inline constexpr TableId InvalidTableId = 0;
inline constexpr ColumnId InvalidColumnId = 0xffff;
inline constexpr IndexId InvalidIndexId = 0;
}
