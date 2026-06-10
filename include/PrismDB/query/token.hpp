#pragma once
#include <string>
namespace prism {
enum class TokenKind{
  End,Identifier,Number,String,
  Table,Insert,Select,Explain,Analyze,Update,Delete,Begin,Commit,Rollback,Recover,Compact,Tile,Vector,Write,Status,Set,Durability,Strict,Balanced,Throughput,Prepare,As,Execute,Server,Mode,Security,Auth,User,Password,Login,Logout,Create,Role,Grant,Revoke,Column,Alter,Permissions,Cache,Get,Incr,Hash,Ttl,Worker,Background,To,Where,Order,By,Asc,Desc,From,Into,Values,Star,Comma,LParen,RParen,Dot,Question,
  Primary,Unique,Index,Encrypted,True,False,
  LBrace,RBrace,Colon,Semicolon,Equal,EqualEqual,BangEqual,Greater,Less,GreaterEqual,LessEqual
};
struct Token{TokenKind kind; std::string text; size_t line=1,column=1;};
}
