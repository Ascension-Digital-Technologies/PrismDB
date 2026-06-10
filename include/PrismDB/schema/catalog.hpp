#pragma once
#include "schema/schema.hpp"
#include <filesystem>
#include <map>
#include <optional>
#include <unordered_map>
namespace prism {
class Catalog {
public:
  explicit Catalog(std::filesystem::path root);
  void load();
  void save() const;
  void create_table(TableSchema s);
  void mark_indexed(const std::string& table, const std::string& column);
  void mark_unique(const std::string& table, const std::string& column);
  void drop_index(const std::string& table, const std::string& column);
  void add_column(const std::string& table, Column column);
  void rename_column(const std::string& table, const std::string& old_name, const std::string& new_name);
  Column drop_column(const std::string& table, const std::string& column);
  Column modify_column(const std::string& table, const Column& column);
  Column change_column(const std::string& table, const std::string& old_name, const Column& column);
  void add_foreign_key(const std::string& table, const std::string& column, const std::string& ref_table, const std::string& ref_column, const std::string& on_delete = "restrict");
  ForeignKey drop_foreign_key(const std::string& table, const std::string& column, const std::optional<std::string>& ref_table = std::nullopt, const std::optional<std::string>& ref_column = std::nullopt);
  const TableSchema& table(const std::string& n) const;
  const TableSchema& table(TableId id) const;
  bool has_table(const std::string& n) const;
  std::optional<TableId> table_id(const std::string& n) const;
  const std::map<std::string, TableSchema>& tables() const { return tables_; }
  std::string id_status() const;
private:
  void rebuild_id_index();
  TableId next_table_id() const;
  std::filesystem::path root_;
  std::map<std::string, TableSchema> tables_;
  std::unordered_map<TableId, std::string> id_to_name_;
};
}
