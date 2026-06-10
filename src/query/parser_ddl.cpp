#include "query/parser.hpp"
#include "runtime/error.hpp"
namespace prism {
Column Parser::column_definition(bool allow_column_keyword){
  if(allow_column_keyword) match(TokenKind::Column);
  if(peek().kind==TokenKind::Semicolon || peek().kind==TokenKind::End) throw Error("expected column name");
  Column column;
  column.name=peek().text;
  ++pos_;
  if(peek().kind==TokenKind::Semicolon || peek().kind==TokenKind::End) throw Error("expected column type");
  column.type=parse_type(peek().text);
  ++pos_;
  while(peek().kind!=TokenKind::Semicolon && peek().kind!=TokenKind::End){
    if(match(TokenKind::Index)) column.indexed=true;
    else if(match(TokenKind::Unique)){ column.unique=true; column.indexed=true; }
    else if(match(TokenKind::Primary)){ column.primary=true; column.unique=true; column.indexed=true; column.nullable=false; }
    else if(match(TokenKind::Encrypted)) column.encrypted=true;
    else if(peek().text=="default"){ ++pos_; column.default_value=literal(); }
    else if(peek().text=="not" && peek(1).text=="null"){ pos_ += 2; column.nullable=false; }
    else if(peek().text=="null"){ ++pos_; column.nullable=true; }
    else throw Error("unsupported column option: "+peek().text);
  }
  return column;
}

StatementPtr Parser::table_stmt(){
  expect(TokenKind::Table,"expected table");
  auto s=std::make_unique<CreateTableStmt>();
  s->schema.name=expect(TokenKind::Identifier,"expected table name").text;
  s->schema.columns.reserve(8);
  auto read_op=[&](){
    if(match(TokenKind::GreaterEqual)) return std::string(">=");
    if(match(TokenKind::LessEqual)) return std::string("<=");
    if(match(TokenKind::BangEqual)) return std::string("!=");
    if(match(TokenKind::Equal) || match(TokenKind::EqualEqual)) return std::string("==");
    if(match(TokenKind::Greater)) return std::string(">");
    if(match(TokenKind::Less)) return std::string("<");
    throw Error("expected check operator");
  };
  auto read_default=[&](){
    if(peek().kind==TokenKind::Identifier && (peek().text=="now" || peek().text=="uuid") && peek(1).kind==TokenKind::LParen){
      const auto fn=peek().text; ++pos_; expect(TokenKind::LParen,"expected ("); expect(TokenKind::RParen,"expected )");
      return Value{fn+"()"};
    }
    return literal();
  };
  auto read_check=[&](){
    if(peek().text!="check") throw Error("expected check");
    ++pos_; expect(TokenKind::LParen,"expected ( after check");
    CheckConstraint ck; ck.column=expect(TokenKind::Identifier,"expected check column").text;
    ck.op=read_op(); ck.value=literal();
    expect(TokenKind::RParen,"expected ) after check");
    s->schema.checks.push_back(std::move(ck));
  };
  auto read_col=[&](){
    Column c; c.name=expect(TokenKind::Identifier,"expected column").text; c.type=parse_type(expect(TokenKind::Identifier,"expected type").text);
    while(peek().kind!=TokenKind::Semicolon && peek().kind!=TokenKind::Comma && peek().kind!=TokenKind::RParen && peek().kind!=TokenKind::RBrace){
      if(match(TokenKind::Primary))c.primary=c.unique=c.indexed=true;
      else if(match(TokenKind::Unique))c.unique=true;
      else if(match(TokenKind::Index))c.indexed=true;
      else if(match(TokenKind::Encrypted))c.encrypted=true;
      else if(peek().text=="not" && peek(1).text=="null"){ pos_ += 2; c.nullable=false; }
      else if(peek().text=="null"){ ++pos_; c.nullable=true; }
      else if(peek().text=="default"){ ++pos_; c.default_value=read_default(); }
      else throw Error("expected column constraint, comma, ), or ;");
    }
    return c;
  };
  if(match(TokenKind::LParen)){
    while(!match(TokenKind::RParen)){
      if(peek().text=="check") read_check(); else s->schema.columns.push_back(read_col());
      if(match(TokenKind::Comma)) continue;
      expect(TokenKind::RParen,"expected )"); break;
    }
    expect(TokenKind::Semicolon,"expected ;"); return s;
  }
  expect(TokenKind::LBrace,"expected {");
  while(!match(TokenKind::RBrace)){
    if(peek().text=="check"){ read_check(); expect(TokenKind::Semicolon,"expected ;"); }
    else { s->schema.columns.push_back(read_col()); expect(TokenKind::Semicolon,"expected ;"); }
  }
  match(TokenKind::Semicolon); return s;
}
}
