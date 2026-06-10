#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace prism {
uint64_t fnv1a64(std::span<const uint8_t> data);
uint64_t fnv1a64(const std::string& text);
std::string hex64(uint64_t value);
std::vector<uint8_t> bytes_of(const std::string& text);
}
