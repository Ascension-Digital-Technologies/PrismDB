#pragma once
#include "query/ast.hpp"
namespace prism { class Database; struct QueryResult{std::vector<std::string> columns; std::vector<std::vector<std::string>> rows; std::string message;}; class Executor{ public: explicit Executor(Database& db):db_(db){} QueryResult execute(const Statement& s); private: Database& db_;}; }
