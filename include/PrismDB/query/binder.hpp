#pragma once
#include "query/ast.hpp"
#include "schema/catalog.hpp"
#include <optional>
#include <string>
namespace prism {
struct BoundCondition {
  ColumnId column_id = InvalidColumnId;
  std::string column_name;
  std::string op;
  Value value;
};
struct BoundOrderBy {
  ColumnId column_id = InvalidColumnId;
  std::string column_name;
  bool descending = false;
};
struct BoundSelect {
  TableId table_id = InvalidTableId;
  SchemaVersion schema_version = 0;
  std::string table_name;
  std::optional<BoundCondition> where;
  std::optional<BoundOrderBy> order_by;
};
class Binder {
public:
  static BoundSelect bind_select(const Catalog& catalog, const SelectStmt& stmt);
};
}
