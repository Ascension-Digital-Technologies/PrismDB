#include "admin/transfer.hpp"
#include "runtime/error.hpp"
#include <fstream>
#include <sstream>

namespace prism {
namespace {
std::string csv_escape(const std::string& value) {
  if(value.find_first_of(",\"\n") == std::string::npos) return value;
  std::string out = "\"";
  for(char c : value) { if(c == '\"') out += "\"\""; else out += c; }
  out += "\"";
  return out;
}
std::vector<std::string> split_csv_simple(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  bool quote = false;
  for(size_t i=0;i<line.size();++i) {
    char c=line[i];
    if(c=='\"') { if(quote && i+1<line.size() && line[i+1]=='\"') { cur+='\"'; ++i; } else quote=!quote; }
    else if(c==',' && !quote) { out.push_back(cur); cur.clear(); }
    else cur += c;
  }
  out.push_back(cur);
  return out;
}
Value parse_for_column(const Column& c, const std::string& text) {
  switch(c.type) {
    case ValueType::Int: return static_cast<int64_t>(std::stoll(text));
    case ValueType::Float: case ValueType::Decimal: return std::stod(text);
    case ValueType::Bool: return text == "true" || text == "1";
    default: return text;
  }
}
}
std::string TransferManager::export_csv(const TableSchema& schema, const std::vector<Row>& rows, const std::filesystem::path& path) {
  std::filesystem::create_directories(path.parent_path().empty() ? std::filesystem::path(".") : path.parent_path());
  std::ofstream out(path);
  for(size_t i=0;i<schema.columns.size();++i){ if(i) out << ','; out << csv_escape(schema.columns[i].name); } out << '\n';
  for(const auto& r : rows) { for(size_t i=0;i<r.values.size();++i){ if(i) out << ','; out << csv_escape(value_to_string(r.values[i])); } out << '\n'; }
  return "exported csv rows=" + std::to_string(rows.size()) + " path=" + path.string();
}
std::string TransferManager::export_jsonl(const TableSchema& schema, const std::vector<Row>& rows, const std::filesystem::path& path) {
  std::filesystem::create_directories(path.parent_path().empty() ? std::filesystem::path(".") : path.parent_path());
  std::ofstream out(path);
  for(const auto& r : rows) { out << '{'; for(size_t i=0;i<schema.columns.size();++i){ if(i) out << ','; out << '\"' << schema.columns[i].name << "\":\"" << value_to_string(r.values[i]) << '\"'; } out << "}\n"; }
  return "exported jsonl rows=" + std::to_string(rows.size()) + " path=" + path.string();
}
std::vector<Row> TransferManager::import_csv(const TableSchema& schema, const std::filesystem::path& path) {
  std::ifstream in(path);
  if(!in.good()) throw Error("cannot open csv import: " + path.string());
  std::string line;
  std::getline(in, line); // header
  std::vector<Row> rows;
  while(std::getline(in, line)) {
    if(line.empty()) continue;
    auto parts = split_csv_simple(line);
    if(parts.size() != schema.columns.size()) throw Error("csv import column count mismatch");
    Row r; r.values.reserve(parts.size());
    for(size_t i=0;i<parts.size();++i) r.values.push_back(parse_for_column(schema.columns[i], parts[i]));
    rows.push_back(std::move(r));
  }
  return rows;
}
std::vector<Row> TransferManager::import_jsonl(const TableSchema& schema, const std::filesystem::path& path) {
  // Lightweight v0.42 importer expects the format emitted by export_jsonl.
  std::ifstream in(path);
  if(!in.good()) throw Error("cannot open jsonl import: " + path.string());
  std::string line;
  std::vector<Row> rows;
  while(std::getline(in, line)) {
    if(line.empty()) continue;
    Row r; r.values.reserve(schema.columns.size());
    for(const auto& c : schema.columns) {
      const auto key = std::string("\"") + c.name + "\":\"";
      const auto start = line.find(key);
      if(start == std::string::npos) throw Error("jsonl missing field: " + c.name);
      const auto value_start = start + key.size();
      const auto end = line.find('\"', value_start);
      r.values.push_back(parse_for_column(c, line.substr(value_start, end - value_start)));
    }
    rows.push_back(std::move(r));
  }
  return rows;
}
}
