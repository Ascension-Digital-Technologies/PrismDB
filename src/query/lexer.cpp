#include "query/lexer.hpp"
#include "runtime/error.hpp"
#include <array>
#include <cctype>
#include <string_view>

namespace prism {
namespace {
struct Keyword { std::string_view text; TokenKind kind; };
constexpr std::array<Keyword, 86> KEYWORDS{{
  {"table",TokenKind::Table},{"insert",TokenKind::Insert},{"select",TokenKind::Select},{"explain",TokenKind::Explain},{"analyze",TokenKind::Analyze},
  {"update",TokenKind::Update},{"delete",TokenKind::Delete},{"begin",TokenKind::Begin},{"commit",TokenKind::Commit},
  {"rollback",TokenKind::Rollback},{"recover",TokenKind::Recover},{"compact",TokenKind::Compact},{"tile",TokenKind::Tile},
  {"write",TokenKind::Write},{"vector",TokenKind::Vector},{"status",TokenKind::Status},{"set",TokenKind::Set},{"durability",TokenKind::Durability},{"strict",TokenKind::Strict},{"balanced",TokenKind::Balanced},{"throughput",TokenKind::Throughput},{"prepare",TokenKind::Prepare},{"as",TokenKind::As},{"execute",TokenKind::Execute},{"server",TokenKind::Server},{"mode",TokenKind::Mode},{"security",TokenKind::Security},{"auth",TokenKind::Auth},{"user",TokenKind::User},{"password",TokenKind::Password},{"login",TokenKind::Login},{"logout",TokenKind::Logout},{"create",TokenKind::Create},{"role",TokenKind::Role},{"grant",TokenKind::Grant},{"revoke",TokenKind::Revoke},{"column",TokenKind::Column},{"alter",TokenKind::Alter},{"permissions",TokenKind::Permissions},{"cache",TokenKind::Cache},{"get",TokenKind::Get},{"incr",TokenKind::Incr},{"hash",TokenKind::Hash},{"ttl",TokenKind::Ttl},{"worker",TokenKind::Worker},{"background",TokenKind::Background},{"to",TokenKind::To},{"where",TokenKind::Where},{"order",TokenKind::Order},{"from",TokenKind::From},{"into",TokenKind::Into},{"values",TokenKind::Values},
  {"by",TokenKind::By},{"asc",TokenKind::Asc},{"desc",TokenKind::Desc},{"primary",TokenKind::Primary},
  {"unique",TokenKind::Unique},{"index",TokenKind::Index},{"encrypted",TokenKind::Encrypted},{"true",TokenKind::True},
  {"false",TokenKind::False},{"del",TokenKind::Identifier},{"exists",TokenKind::Identifier},{"persist",TokenKind::Identifier},{"list",TokenKind::Identifier},{"push",TokenKind::Identifier},{"pop",TokenKind::Identifier},{"setadd",TokenKind::Identifier},{"sethas",TokenKind::Identifier},{"zadd",TokenKind::Identifier},{"zrange",TokenKind::Identifier},{"stream",TokenKind::Identifier},{"add",TokenKind::Identifier},{"read",TokenKind::Identifier},{"snapshot",TokenKind::Identifier},{"key",TokenKind::Identifier},{"rotate",TokenKind::Identifier},{"verify",TokenKind::Identifier},{"checkpoint",TokenKind::Identifier},{"isolation",TokenKind::Identifier},{"serializable",TokenKind::Identifier},{"mask",TokenKind::Identifier},{"policy",TokenKind::Identifier},{"and",TokenKind::Identifier},{"or",TokenKind::Identifier},{"not",TokenKind::Identifier}
}};

TokenKind keyword_kind(std::string_view text) {
  // A tiny linear table is faster than allocating a std::string just to query a map.
  for (const auto& kw : KEYWORDS) if (kw.text == text) return kw.kind;
  return TokenKind::Identifier;
}
}

Lexer::Lexer(std::string s):source_(std::move(s)){}
char Lexer::peek(size_t a)const{auto p=pos_+a;return p<source_.size()?source_[p]:'\0';}
char Lexer::advance(){char c=peek(); if(!c)return c; ++pos_; if(c=='\n'){++line_;col_=1;}else ++col_; return c;}
void Lexer::skip_ws(){for(;;){while(std::isspace((unsigned char)peek()))advance(); if(peek()=='/'&&peek(1)=='/'){while(peek()&&peek()!='\n')advance(); continue;} break;}}

std::vector<Token> Lexer::lex(){
  std::vector<Token> t;
  t.reserve(std::max<std::size_t>(16, source_.size() / 4));
  auto add=[&](TokenKind k,std::string_view x,size_t l,size_t c){t.push_back({k,std::string(x),l,c});};
  while(true){
    skip_ws(); size_t l=line_,c=col_; char ch=peek(); if(!ch)break;
    if(std::isalpha((unsigned char)ch)||ch=='_'){
      const auto start = pos_;
      while(std::isalnum((unsigned char)peek())||peek()=='_')advance();
      std::string_view view(source_.data()+start, pos_-start);
      add(keyword_kind(view), view, l, c);
      continue;
    }
    if(std::isdigit((unsigned char)ch)||(ch=='-'&&std::isdigit((unsigned char)peek(1)))){
      const auto start = pos_;
      if(peek()=='-')advance();
      while(std::isdigit((unsigned char)peek()))advance();
      if(peek()=='.'){advance(); while(std::isdigit((unsigned char)peek()))advance();}
      add(TokenKind::Number, std::string_view(source_.data()+start, pos_-start), l, c);
      continue;
    }
    if(ch=='"' || ch=='\''){
      const char quote=advance(); std::string s; s.reserve(32);
      while(peek()&&peek()!=quote){
        if(peek()=='\\'){advance(); char e=advance(); s.push_back(e=='n'?'\n':e=='t'?'\t':e);} else s.push_back(advance());
      }
      if(peek()!=quote) throw Error("unterminated string");
      advance(); add(TokenKind::String,s,l,c); continue;
    }
    if(ch=='{'){advance();add(TokenKind::LBrace,"{",l,c);continue;} if(ch=='}'){advance();add(TokenKind::RBrace,"}",l,c);continue;} if(ch=='('){advance();add(TokenKind::LParen,"(",l,c);continue;} if(ch==')'){advance();add(TokenKind::RParen,")",l,c);continue;} if(ch==','){advance();add(TokenKind::Comma,",",l,c);continue;} if(ch=='.'){advance();add(TokenKind::Dot,".",l,c);continue;} if(ch=='?'){advance();add(TokenKind::Question,"?",l,c);continue;} if(ch=='*'){advance();add(TokenKind::Star,"*",l,c);continue;} if(ch==':'){advance();add(TokenKind::Colon,":",l,c);continue;} if(ch==';'){advance();add(TokenKind::Semicolon,";",l,c);continue;} if(ch=='='&&peek(1)!='='){advance();add(TokenKind::Equal,"=",l,c);continue;}
    if(ch=='='&&peek(1)=='='){advance();advance();add(TokenKind::EqualEqual,"==",l,c);continue;} if(ch=='!'&&peek(1)=='='){advance();advance();add(TokenKind::BangEqual,"!=",l,c);continue;} if(ch=='<'&&peek(1)=='>'){advance();advance();add(TokenKind::BangEqual,"!=",l,c);continue;} if(ch=='>'&&peek(1)=='='){advance();advance();add(TokenKind::GreaterEqual,">=",l,c);continue;} if(ch=='<'&&peek(1)=='='){advance();advance();add(TokenKind::LessEqual,"<=",l,c);continue;} if(ch=='>'){advance();add(TokenKind::Greater,">",l,c);continue;} if(ch=='<'){advance();add(TokenKind::Less,"<",l,c);continue;}
    throw Error("unexpected character");
  }
  add(TokenKind::End,"",line_,col_); return t;
}
}
