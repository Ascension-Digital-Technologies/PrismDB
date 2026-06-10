#include "query/binder.hpp"
#include "runtime/error.hpp"
namespace prism {
BoundSelect Binder::bind_select(const Catalog& catalog, const SelectStmt& stmt) {
  const auto& schema = catalog.table(stmt.table);
  BoundSelect bound;
  bound.table_id = schema.id;
  bound.schema_version = schema.version;
  bound.table_name = schema.name;
  for(const auto& column : stmt.projection) {
    if(!schema.column_index(column)) throw Error("unknown select column: " + column);
  }
  if(stmt.where) {
    auto idx = schema.column_index(stmt.where->column);
    if(!idx) throw Error("unknown where column: " + stmt.where->column);
    BoundCondition bc;
    bc.column_id = schema.columns[*idx].id;
    bc.column_name = schema.columns[*idx].name;
    bc.op = stmt.where->op;
    bc.value = stmt.where->value;
    bound.where = std::move(bc);
  }
  if(stmt.order_by) {
    auto idx = schema.column_index(stmt.order_by->column);
    if(!idx) throw Error("unknown order column: " + stmt.order_by->column);
    BoundOrderBy bo;
    bo.column_id = schema.columns[*idx].id;
    bo.column_name = schema.columns[*idx].name;
    bo.descending = stmt.order_by->descending;
    bound.order_by = std::move(bo);
  }
  return bound;
}
}
