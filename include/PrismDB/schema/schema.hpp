#pragma once
#include "schema/ids.hpp"
#include "record/value.hpp"
#include <optional>
#include <utility>
#include <string>
#include <vector>
namespace prism {
enum class ValueType { Int, Float, Bool, String, Decimal };
struct ForeignKey {
  std::string column;
  std::string ref_table;
  std::string ref_column;
  std::string on_delete = "restrict";
};
struct CheckConstraint {
  std::string column;
  std::string op;
  Value value;
};
struct Column {
  ColumnId id = InvalidColumnId;
  std::string name;
  ValueType type=ValueType::String;
  bool primary=false, unique=false, indexed=false, encrypted=false, nullable=true;
  std::optional<Value> default_value;
  Column() = default;
  Column(std::string n, ValueType t, bool p=false, bool u=false, bool i=false, bool e=false)
      : id(InvalidColumnId), name(std::move(n)), type(t), primary(p), unique(u), indexed(i), encrypted(e), nullable(true) {}
};
struct TableSchema {
  TableId id = InvalidTableId;
  SchemaVersion version = 1;
  std::string name;
  std::vector<Column> columns;
  std::vector<ForeignKey> foreign_keys;
  std::vector<CheckConstraint> checks;
  std::optional<size_t> column_index(const std::string& n) const {
    for(size_t i=0;i<columns.size();++i) if(columns[i].name==n) return i;
    return std::nullopt;
  }
  std::optional<ColumnId> column_id(const std::string& n) const {
    auto idx = column_index(n);
    if(!idx) return std::nullopt;
    return columns[*idx].id;
  }
  const Column* column_by_id(ColumnId id) const {
    for(const auto& c : columns) if(c.id == id) return &c;
    return nullptr;
  }
  size_t column_index_or_throw(const std::string& n) const;
};
std::string type_name(ValueType t); ValueType parse_type(const std::string& n);
void assign_schema_ids(TableSchema& schema, TableId table_id, SchemaVersion version = 1);
}
