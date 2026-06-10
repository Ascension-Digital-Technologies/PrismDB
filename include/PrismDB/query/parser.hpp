#pragma once
#include "query/ast.hpp"
#include "query/token.hpp"
#include <vector>
namespace prism {
class Parser{
public:
  explicit Parser(std::vector<Token> t);
  std::vector<StatementPtr> parse_all();
private:
  const Token& peek(size_t a=0) const;
  bool match(TokenKind k);
  const Token& expect(TokenKind k,const std::string& m);
  StatementPtr statement();
  StatementPtr table_stmt();
  StatementPtr insert_stmt();
  StatementPtr select_stmt();
  StatementPtr join_stmt();
  StatementPtr aggregate_stmt();
  std::unique_ptr<AggregateStmt> aggregate_core();
  StatementPtr explain_stmt();
  StatementPtr analyze_stmt();
  StatementPtr update_stmt();
  StatementPtr delete_stmt();
  StatementPtr compact_stmt();
  std::unique_ptr<SelectStmt> select_core();
  std::unique_ptr<JoinStmt> join_core();
  Condition condition();
  Value literal();
  Column column_definition(bool allow_column_keyword = true);
  std::string literal_string();
  std::string key_literal();
  std::vector<Token> tokens_;
  size_t pos_=0;
};
}
