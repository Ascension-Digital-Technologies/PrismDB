#pragma once
#include "index/store.hpp"
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace prism::index_store_internal {
inline constexpr const char* MAGIC = "PRISMIX1\n";
inline constexpr const char* BLOCK_MAGIC = "PRISMIB2\n";
inline constexpr size_t MAGIC_LEN = 9;
inline constexpr uint64_t DEFAULT_BLOCK_SIZE = 256;
inline constexpr const char* PAGE_MAGIC = "PRISMPG2\n";
inline constexpr uint64_t DEFAULT_PAGE_SIZE = 4096;
struct BlockScanResult { std::vector<uint64_t> rows; bool used_block_file = false; };
std::string sanitize(const std::string& input);
void write_u32(std::ofstream& out, uint32_t v);
void write_u64(std::ofstream& out, uint64_t v);
uint32_t read_u32(std::ifstream& in);
uint64_t read_u64(std::ifstream& in);
uint64_t entry_checksum(const std::string& key, uint64_t row_id);
std::filesystem::path block_path_for(const std::filesystem::path& path);
std::filesystem::path page_path_for(const std::filesystem::path& path);
bool block_file_current(const std::filesystem::path& path);
bool page_file_current(const std::filesystem::path& path);
std::vector<IndexEntry> read_entries(const std::filesystem::path& path);
void sort_entries(std::vector<IndexEntry>& entries);
bool key_matches_range(const std::string& key, const std::string& op, const std::string& wanted);
void write_block_file(const std::filesystem::path& block_path, std::vector<IndexEntry> entries);
void write_page_file(const std::filesystem::path& page_path, std::vector<IndexEntry> entries);
void rebuild_index_sidecars_from_log(const std::filesystem::path& path);
BlockScanResult scan_blocks(const std::filesystem::path& block_path, const std::string& op, const std::string& wanted, bool descending = false);
std::vector<uint64_t> scan_blocks_ordered(const std::filesystem::path& block_path, bool descending);
void invalidate_index_block_cache(const std::filesystem::path& block_path);
std::string index_block_cache_status_text();
}
