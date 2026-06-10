#pragma once
#include "query/token.hpp"
#include <vector>
namespace prism { class Lexer{ public: explicit Lexer(std::string s); std::vector<Token> lex(); private: char peek(size_t a=0) const; char advance(); void skip_ws(); std::string source_; size_t pos_=0,line_=1,col_=1;}; }
