#pragma once
#include "schema/schema.hpp"
#include "record/value.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace prism {
class TransferManager {
public:
  static std::string export_csv(const TableSchema& schema, const std::vector<Row>& rows, const std::filesystem::path& path);
  static std::string export_jsonl(const TableSchema& schema, const std::vector<Row>& rows, const std::filesystem::path& path);
  static std::vector<Row> import_csv(const TableSchema& schema, const std::filesystem::path& path);
  static std::vector<Row> import_jsonl(const TableSchema& schema, const std::filesystem::path& path);
};
}
