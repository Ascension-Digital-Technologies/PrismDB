#pragma once
#include "query/executor.hpp"
#include "query/planner.hpp"

namespace prism::query_exec_internal {
bool condition_matches(const TableSchema& sch, const Row& r, const Condition& c);
bool indexable_condition(const Condition& c);
bool row_matches(const TableSchema& sch, const Row& r, const SelectStmt& s);
void apply_order(const TableSchema& sch, std::vector<Row>& rows, const SelectStmt& s);
void apply_window(std::vector<Row>& rows, const SelectStmt& s);
void append_v098_plan_fields(QueryResult& out, const Plan& p);
bool is_window_projection(const std::string& expr);
std::vector<std::string> compute_window_values(const TableSchema& sch, const std::vector<Row>& rows, const SelectStmt& s, const std::string& expr);
Value eval_projection_value(const TableSchema& sch,const Row& r,const std::string& expr);
}
