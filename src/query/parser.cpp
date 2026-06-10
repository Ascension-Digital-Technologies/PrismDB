#include "query/parser.hpp"
#include "runtime/error.hpp"
namespace prism {
Parser::Parser(std::vector<Token> t):tokens_(std::move(t)){}
const Token& Parser::peek(size_t a)const{return tokens_.at(std::min(pos_+a,tokens_.size()-1));}
bool Parser::match(TokenKind k){if(peek().kind==k){++pos_;return true;}return false;}
const Token& Parser::expect(TokenKind k,const std::string& m){if(peek().kind!=k)throw Error(m+" at line "+std::to_string(peek().line)); return tokens_[pos_++];}
std::vector<StatementPtr> Parser::parse_all(){std::vector<StatementPtr> out; out.reserve(std::max<std::size_t>(1, tokens_.size()/8)); while(peek().kind!=TokenKind::End)out.push_back(statement()); return out;}
}
