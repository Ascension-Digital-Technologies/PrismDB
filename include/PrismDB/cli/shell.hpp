#pragma once
#include "core/database.hpp"
#include "query/executor.hpp"
namespace prism { class Shell{ public: explicit Shell(Database& db); int run(); QueryResult eval(const std::string& source); private: void print(const QueryResult& r) const; Database& db_;}; }
