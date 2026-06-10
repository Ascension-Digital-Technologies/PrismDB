#include "query/parser.hpp"
#include "runtime/error.hpp"
namespace prism {
Value Parser::literal(){ if(match(TokenKind::Question))return std::monostate{}; if(peek().text=="null"){ ++pos_; return std::monostate{}; } if(match(TokenKind::String))return tokens_[pos_-1].text; if(match(TokenKind::True))return true; if(match(TokenKind::False))return false; if(match(TokenKind::Number)){auto s=tokens_[pos_-1].text; if(s.find('.')!=std::string::npos)return std::stod(s); return (int64_t)std::stoll(s);} throw Error("expected literal");}
std::string Parser::literal_string(){ if(match(TokenKind::String))return tokens_[pos_-1].text; throw Error("expected string literal");}
std::string Parser::key_literal(){ if(match(TokenKind::String))return tokens_[pos_-1].text; if(match(TokenKind::Identifier))return tokens_[pos_-1].text; throw Error("expected key");}
StatementPtr Parser::insert_stmt(){expect(TokenKind::Insert,"expected insert"); auto s=std::make_unique<InsertStmt>(); s->fields.reserve(8); if(match(TokenKind::Into)){ s->table=expect(TokenKind::Identifier,"expected table name").text; std::vector<std::string> cols; if(match(TokenKind::LParen)){ do { cols.push_back(expect(TokenKind::Identifier,"expected column name").text); } while(match(TokenKind::Comma)); expect(TokenKind::RParen,"expected )"); } expect(TokenKind::Values,"expected values"); expect(TokenKind::LParen,"expected ("); std::vector<Value> vals; do { vals.push_back(literal()); } while(match(TokenKind::Comma)); expect(TokenKind::RParen,"expected )"); if(cols.empty()) throw Error("SQL insert requires a column list"); if(cols.size()!=vals.size()) throw Error("insert column/value count mismatch"); for(size_t i=0;i<cols.size();++i) s->fields.push_back({cols[i], vals[i]}); expect(TokenKind::Semicolon,"expected ;"); return s; } s->table=expect(TokenKind::Identifier,"expected table name").text; expect(TokenKind::LBrace,"expected {"); while(!match(TokenKind::RBrace)){auto name=expect(TokenKind::Identifier,"expected field").text; expect(TokenKind::Colon,"expected :"); auto v=literal(); expect(TokenKind::Semicolon,"expected ;"); s->fields.push_back({name,v});} match(TokenKind::Semicolon); return s;}
Condition Parser::condition(){
  Condition c; c.column=expect(TokenKind::Identifier,"expected where column").text; if(match(TokenKind::Dot)) c.column=expect(TokenKind::Identifier,"expected qualified where column").text;
  if(peek().text=="in"){
    ++pos_; c.op="in"; expect(TokenKind::LParen,"expected ( after in");
    do { c.values.push_back(literal()); } while(match(TokenKind::Comma));
    expect(TokenKind::RParen,"expected ) after in list");
    return c;
  }
  if(peek().text=="between"){
    ++pos_; c.op="between"; c.values.push_back(literal());
    if(peek().text!="and") throw Error("expected and in between predicate");
    ++pos_; c.values.push_back(literal()); return c;
  }
  if(peek().text=="like"){ ++pos_; c.op="like"; c.value=literal(); return c; }
  if(peek().text=="is"){
    ++pos_; bool negate=false;
    if(peek().text=="not"){ ++pos_; negate=true; }
    if(peek().text!="null") throw Error("expected null after is");
    ++pos_; c.op=negate?"notnull":"isnull"; return c;
  }
  auto op=peek();
  switch(op.kind){case TokenKind::Equal: c.op="=="; ++pos_; break; case TokenKind::EqualEqual:case TokenKind::BangEqual:case TokenKind::Greater:case TokenKind::Less:case TokenKind::GreaterEqual:case TokenKind::LessEqual:c.op=op.text;++pos_;break;default:throw Error("expected where operator");}
  if(match(TokenKind::Question)){ c.placeholder=true; c.placeholder_index=0; c.value=std::monostate{}; return c; }
  c.value=literal(); return c;
}
StatementPtr Parser::join_stmt(){ return join_core(); }
std::unique_ptr<JoinStmt> Parser::join_core(){ if(peek().text!="join") throw Error("expected join"); ++pos_; auto s=std::make_unique<JoinStmt>(); s->left_table=expect(TokenKind::Identifier,"expected left table").text; s->right_table=expect(TokenKind::Identifier,"expected right table").text; if(peek().text!="on") throw Error("expected on"); ++pos_; s->left_column=expect(TokenKind::Identifier,"expected left join column").text; if(match(TokenKind::Equal)){} else expect(TokenKind::EqualEqual,"expected = or == in join condition"); s->right_column=expect(TokenKind::Identifier,"expected right join column").text; expect(TokenKind::Semicolon,"expected ;"); return s; }
StatementPtr Parser::aggregate_stmt(){ return aggregate_core(); }
std::unique_ptr<AggregateStmt> Parser::aggregate_core(){
  if(peek().text!="aggregate") throw Error("expected aggregate");
  ++pos_;
  auto s=std::make_unique<AggregateStmt>();
  s->table=expect(TokenKind::Identifier,"expected aggregate table").text;
  if(peek().kind==TokenKind::Semicolon) throw Error("expected aggregate function");
  s->function=peek().text; ++pos_;
  if(s->function!="count" && peek().kind!=TokenKind::Semicolon && peek().text!="group") { s->column=expect(TokenKind::Identifier,"expected aggregate column").text; }
  if(peek().text=="group"){
    ++pos_;
    if(!match(TokenKind::By)) throw Error("expected by after group");
    s->group_by=expect(TokenKind::Identifier,"expected group by column").text;
  }
  expect(TokenKind::Semicolon,"expected ;");
  return s;
}
std::unique_ptr<SelectStmt> Parser::select_core(){ if(peek().kind==TokenKind::Select) expect(TokenKind::Select,"expected select"); auto s=std::make_unique<SelectStmt>(); if(peek().text=="distinct"){ ++pos_; s->distinct=true; } if(match(TokenKind::Star)){ expect(TokenKind::From,"expected from after *"); s->table=expect(TokenKind::Identifier,"expected table name").text; } else { s->table=expect(TokenKind::Identifier,"expected table name").text; if(match(TokenKind::From)) s->table=expect(TokenKind::Identifier,"expected table name").text; } if(match(TokenKind::Where)){
    std::vector<Condition> group; group.push_back(condition());
    while(peek().text=="and"){++pos_; group.push_back(condition());}
    if(peek().text=="or"){
      s->or_where.push_back(group);
      while(peek().text=="or"){
        ++pos_; std::vector<Condition> next; next.push_back(condition());
        while(peek().text=="and"){++pos_; next.push_back(condition());}
        s->or_where.push_back(std::move(next));
      }
    } else {
      s->where=group.front();
      for(size_t i=1;i<group.size();++i) s->extra_where.push_back(group[i]);
    }
  } if(match(TokenKind::Order)){expect(TokenKind::By,"expected by after order"); OrderBy order; order.column=expect(TokenKind::Identifier,"expected order column").text; if(match(TokenKind::Desc))order.descending=true; else match(TokenKind::Asc); s->order_by=order; while(match(TokenKind::Comma)){ OrderBy extra; extra.column=expect(TokenKind::Identifier,"expected order column").text; if(match(TokenKind::Desc))extra.descending=true; else match(TokenKind::Asc); s->extra_order_by.push_back(extra); }} if(peek().text=="limit"){++pos_; auto tok=expect(TokenKind::Number,"expected numeric limit"); if(tok.text.find('.')!=std::string::npos || tok.text.empty() || tok.text[0]=='-') throw Error("limit must be a non-negative integer"); s->limit=static_cast<uint64_t>(std::stoull(tok.text)); if(peek().text=="offset"){ ++pos_; auto off=expect(TokenKind::Number,"expected numeric offset"); if(off.text.find('.')!=std::string::npos || off.text.empty() || off.text[0]=='-') throw Error("offset must be a non-negative integer"); s->offset=static_cast<uint64_t>(std::stoull(off.text)); }} expect(TokenKind::Semicolon,"expected ;"); return s;}
StatementPtr Parser::select_stmt(){
  expect(TokenKind::Select,"expected select");

  // Native PrismDB shorthand: select table [where ...] [order by ...] [limit ...];
  // Keep this check before SQL projection parsing so `select users where id == 1;`
  // is not interpreted as a SQL projection missing a FROM clause.
  if (peek().kind == TokenKind::Identifier &&
      (peek(1).kind == TokenKind::Semicolon || peek(1).text == "where" ||
       peek(1).kind == TokenKind::Order || peek(1).text == "limit")) {
    --pos_;
    return select_core();
  }

  // SQL aggregate compatibility: SELECT count(*) [AS alias] FROM table [WHERE ...] [GROUP BY col] [HAVING count(*) > n];
  if(peek().kind==TokenKind::Identifier && (peek().text=="count" || peek().text=="sum" || peek().text=="avg" || peek().text=="min" || peek().text=="max") && peek(1).kind==TokenKind::LParen){
    auto agg=std::make_unique<AggregateStmt>();
    agg->function=expect(TokenKind::Identifier,"expected aggregate function").text;
    expect(TokenKind::LParen,"expected (");
    if(match(TokenKind::Star)){}
    else agg->column=expect(TokenKind::Identifier,"expected aggregate column or *").text;
    expect(TokenKind::RParen,"expected )");
    if(match(TokenKind::As)) expect(TokenKind::Identifier,"expected aggregate alias");
    expect(TokenKind::From,"expected from after aggregate");
    agg->table=expect(TokenKind::Identifier,"expected aggregate table").text;
    if(match(TokenKind::Where)) agg->where=condition();
    if(peek().text=="group"){
      ++pos_;
      expect(TokenKind::By,"expected by after group");
      agg->group_by=expect(TokenKind::Identifier,"expected group by column").text;
    }
    if(peek().text=="having"){
      ++pos_;
      if(peek().kind==TokenKind::Identifier && (peek().text=="count" || peek().text=="sum" || peek().text=="avg" || peek().text=="min" || peek().text=="max")){
        ++pos_;
        if(match(TokenKind::LParen)){ if(peek().kind==TokenKind::Star || peek().kind==TokenKind::Identifier) ++pos_; expect(TokenKind::RParen,"expected ) after having aggregate"); }
      }
      if(match(TokenKind::GreaterEqual)) agg->having_op=">=";
      else if(match(TokenKind::LessEqual)) agg->having_op="<=";
      else if(match(TokenKind::Greater)) agg->having_op=">";
      else if(match(TokenKind::Less)) agg->having_op="<";
      else if(match(TokenKind::Equal) || match(TokenKind::EqualEqual)) agg->having_op="==";
      else if(match(TokenKind::BangEqual)) agg->having_op="!=";
      else throw Error("expected comparison operator in having");
      agg->having_value=literal();
    }
    expect(TokenKind::Semicolon,"expected ;");
    return agg;
  }

  // SQL compatibility: SELECT [* | col[, col...] | scalar expressions] FROM table ...;
  auto projection_token_text=[&](const Token& tok)->std::string{
    if(tok.kind==TokenKind::String) return std::string("'")+tok.text+"'";
    return tok.text;
  };
  auto parse_projection_expr=[&](){
    std::string expr;
    int depth=0;
    while(peek().kind!=TokenKind::End && peek().kind!=TokenKind::Semicolon){
      if(depth==0 && (peek().kind==TokenKind::Comma || peek().kind==TokenKind::From || peek().kind==TokenKind::As)) break;
      if(peek().kind==TokenKind::LParen) ++depth;
      else if(peek().kind==TokenKind::RParen) --depth;
      if(!expr.empty()) expr.push_back(' ');
      expr += projection_token_text(peek());
      ++pos_;
    }
    if(expr.empty()) throw Error("expected select projection");
    return expr;
  };
  std::vector<std::string> projection;
  std::vector<std::string> projection_aliases;
  bool star_projection=false;
  bool distinct=false;
  if(peek().text=="distinct"){ ++pos_; distinct=true; }
  if(match(TokenKind::Star)) star_projection=true;
  else {
    projection.push_back(parse_projection_expr());
    if(match(TokenKind::As)) projection_aliases.push_back(expect(TokenKind::Identifier,"expected projection alias").text); else projection_aliases.push_back(projection.back());
    while(match(TokenKind::Comma)){
      projection.push_back(parse_projection_expr());
      if(match(TokenKind::As)) projection_aliases.push_back(expect(TokenKind::Identifier,"expected projection alias").text); else projection_aliases.push_back(projection.back());
    }
  }

  auto parse_sql_select_tail=[&](bool rhs)->std::unique_ptr<SelectStmt>{
    bool rhs_star=false; bool rhs_distinct=false; std::vector<std::string> rhs_projection; std::vector<std::string> rhs_aliases;
    if(rhs){
      if(peek().text=="distinct"){ ++pos_; rhs_distinct=true; }
      if(match(TokenKind::Star)) rhs_star=true;
      else {
        rhs_projection.push_back(parse_projection_expr());
        if(match(TokenKind::As)) rhs_aliases.push_back(expect(TokenKind::Identifier,"expected projection alias").text); else rhs_aliases.push_back(rhs_projection.back());
        while(match(TokenKind::Comma)){
          rhs_projection.push_back(parse_projection_expr());
          if(match(TokenKind::As)) rhs_aliases.push_back(expect(TokenKind::Identifier,"expected projection alias").text); else rhs_aliases.push_back(rhs_projection.back());
        }
      }
    } else {
      rhs_star=star_projection; rhs_distinct=distinct; rhs_projection=projection; rhs_aliases=projection_aliases;
    }
    expect(TokenKind::From,"expected from after select list");
    auto s=std::make_unique<SelectStmt>();
    s->table=expect(TokenKind::Identifier,"expected table name").text;
    s->distinct=rhs_distinct;
    if(!rhs_star){ s->projection=std::move(rhs_projection); s->projection_aliases=std::move(rhs_aliases); }
    if(match(TokenKind::Where)){
      std::vector<Condition> group; group.push_back(condition());
      while(peek().text=="and"){ ++pos_; group.push_back(condition()); }
      if(peek().text=="or"){
        s->or_where.push_back(group);
        while(peek().text=="or"){ ++pos_; std::vector<Condition> next; next.push_back(condition()); while(peek().text=="and"){ ++pos_; next.push_back(condition()); } s->or_where.push_back(std::move(next)); }
      } else { s->where=group.front(); for(size_t i=1;i<group.size();++i) s->extra_where.push_back(group[i]); }
    }
    if(match(TokenKind::Order)){
      expect(TokenKind::By,"expected by after order");
      OrderBy order; order.column=expect(TokenKind::Identifier,"expected order column").text;
      if(match(TokenKind::Desc)) order.descending=true; else match(TokenKind::Asc);
      s->order_by=order;
    }
    if(peek().text=="limit"){ ++pos_; auto tok=expect(TokenKind::Number,"expected numeric limit"); if(tok.text.find('.')!=std::string::npos || tok.text.empty() || tok.text[0]=='-') throw Error("limit must be a non-negative integer"); s->limit=static_cast<uint64_t>(std::stoull(tok.text)); }
    return s;
  };

  if(match(TokenKind::From)){
    const auto first_table=expect(TokenKind::Identifier,"expected table name").text;
    if(match(TokenKind::As)) expect(TokenKind::Identifier,"expected table alias"); else if(peek().kind==TokenKind::Identifier && peek().text!="join" && peek().text!="inner" && peek().text!="left" && peek().text!="where" && peek().text!="order" && peek().text!="limit" && peek().text!="union" && peek().text!="intersect" && peek().text!="except") ++pos_;
    if(peek().text=="join" || ((peek().text=="inner" || peek().text=="left") && peek(1).text=="join")){
      if(!star_projection || !projection.empty()) throw Error("SQL join currently supports SELECT * only");
      std::string join_type="inner";
      if(peek().text=="inner" || peek().text=="left"){ join_type=peek().text; ++pos_; }
      ++pos_;
      auto join=std::make_unique<JoinStmt>();
      join->join_type=join_type;
      join->left_table=first_table;
      join->right_table=expect(TokenKind::Identifier,"expected right table").text;
      if(match(TokenKind::As)) expect(TokenKind::Identifier,"expected right table alias"); else if(peek().kind==TokenKind::Identifier && peek().text!="on") ++pos_;
      if(peek().text!="on") throw Error("expected on in SQL join");
      ++pos_;
      join->left_column=expect(TokenKind::Identifier,"expected left join column").text; if(match(TokenKind::Dot)) join->left_column=expect(TokenKind::Identifier,"expected left qualified join column").text;
      if(match(TokenKind::Equal)){} else expect(TokenKind::EqualEqual,"expected = or == in join condition");
      join->right_column=expect(TokenKind::Identifier,"expected right join column").text; if(match(TokenKind::Dot)) join->right_column=expect(TokenKind::Identifier,"expected right qualified join column").text;
      expect(TokenKind::Semicolon,"expected ;");
      return join;
    }
    auto s=std::make_unique<SelectStmt>();
    s->table=first_table;
    s->distinct=distinct;
    if(!star_projection) { s->projection=std::move(projection); s->projection_aliases=std::move(projection_aliases); }
    if(match(TokenKind::Where)){
      std::vector<Condition> group; group.push_back(condition());
      while(peek().text=="and"){ ++pos_; group.push_back(condition()); }
      if(peek().text=="or"){
        s->or_where.push_back(group);
        while(peek().text=="or"){
          ++pos_; std::vector<Condition> next; next.push_back(condition());
          while(peek().text=="and"){ ++pos_; next.push_back(condition()); }
          s->or_where.push_back(std::move(next));
        }
      } else {
        s->where=group.front();
        for(size_t i=1;i<group.size();++i) s->extra_where.push_back(group[i]);
      }
    }
    if(match(TokenKind::Order)){
      expect(TokenKind::By,"expected by after order");
      OrderBy order; order.column=expect(TokenKind::Identifier,"expected order column").text;
      if(match(TokenKind::Desc)) order.descending=true; else match(TokenKind::Asc);
      s->order_by=order;
      while(match(TokenKind::Comma)){
        OrderBy extra; extra.column=expect(TokenKind::Identifier,"expected order column").text;
        if(match(TokenKind::Desc)) extra.descending=true; else match(TokenKind::Asc);
        s->extra_order_by.push_back(extra);
      }
    }
    if(peek().text=="limit"){
      ++pos_; auto tok=expect(TokenKind::Number,"expected numeric limit");
      if(tok.text.find('.')!=std::string::npos || tok.text.empty() || tok.text[0]=='-') throw Error("limit must be a non-negative integer");
      s->limit=static_cast<uint64_t>(std::stoull(tok.text));
      if(peek().text=="offset"){
        ++pos_; auto off=expect(TokenKind::Number,"expected numeric offset");
        if(off.text.find('.')!=std::string::npos || off.text.empty() || off.text[0]=='-') throw Error("offset must be a non-negative integer");
        s->offset=static_cast<uint64_t>(std::stoull(off.text));
      }
    }
    if(peek().text=="union" || peek().text=="intersect" || peek().text=="except"){
      auto set=std::make_unique<SetOperationStmt>();
      set->left=std::move(s);
      set->op=peek().text; ++pos_;
      if(set->op=="union" && peek().text=="all"){ set->all=true; ++pos_; }
      expect(TokenKind::Select,"expected select after set operator");
      set->right=parse_sql_select_tail(true);
      expect(TokenKind::Semicolon,"expected ;");
      return set;
    }
    expect(TokenKind::Semicolon,"expected ;");
    return s;
  }

  // Existing native form: select table ...;
  --pos_;
  return select_core();
}
StatementPtr Parser::explain_stmt(){
  expect(TokenKind::Explain,"expected explain");
  bool analyze=false; if(match(TokenKind::Analyze)) analyze=true;

  if(peek().text=="replication" || peek().text=="replica") {
    ++pos_;
    if(peek().text=="status") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReplicationStatusStmt>(); }
    if(peek().text=="follow") { ++pos_; auto st=std::make_unique<ReplicationFollowStmt>(); st->target=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="promote") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReplicationPromoteStmt>(); }
    throw Error("expected replication status/follow/promote");
  }

  if(peek().text=="join"){ auto s=std::make_unique<ExplainJoinStmt>(); s->analyze=analyze; s->join=join_core(); return s; }
  if(peek().text=="aggregate"){ auto s=std::make_unique<ExplainAggregateStmt>(); s->analyze=analyze; s->aggregate=aggregate_core(); return s; }
  if(peek().kind==TokenKind::Select && peek(1).kind==TokenKind::Identifier && (peek(1).text=="count" || peek(1).text=="sum" || peek(1).text=="avg" || peek(1).text=="min" || peek(1).text=="max") && peek(2).kind==TokenKind::LParen){
    ++pos_;
    auto out=std::make_unique<ExplainAggregateStmt>();
    out->analyze=analyze;
    auto agg=std::make_unique<AggregateStmt>();
    agg->function=expect(TokenKind::Identifier,"expected aggregate function").text;
    expect(TokenKind::LParen,"expected (");
    if(match(TokenKind::Star)){} else agg->column=expect(TokenKind::Identifier,"expected aggregate column or *").text;
    expect(TokenKind::RParen,"expected )");
    if(match(TokenKind::As)) expect(TokenKind::Identifier,"expected aggregate alias");
    expect(TokenKind::From,"expected from after aggregate");
    agg->table=expect(TokenKind::Identifier,"expected aggregate table").text;
    if(peek().text=="group"){ ++pos_; expect(TokenKind::By,"expected by after group"); agg->group_by=expect(TokenKind::Identifier,"expected group by column").text; }
    expect(TokenKind::Semicolon,"expected ;");
    out->aggregate=std::move(agg);
    return out;
  }
  if(analyze){ auto s=std::make_unique<ExplainAnalyzeStmt>(); s->select=select_core(); return s; }
  auto s=std::make_unique<ExplainStmt>(); s->select=select_core(); return s;
}
StatementPtr Parser::analyze_stmt(){
  expect(TokenKind::Analyze,"expected analyze");
  auto s=std::make_unique<AnalyzeStmt>();
  if(peek().kind==TokenKind::Identifier) s->table=expect(TokenKind::Identifier,"expected table name").text;
  expect(TokenKind::Semicolon,"expected ;");
  return s;
}
StatementPtr Parser::update_stmt(){
  expect(TokenKind::Update,"expected update"); auto s=std::make_unique<UpdateStmt>(); s->table=expect(TokenKind::Identifier,"expected table name").text;
  s->assignments.reserve(4);
  if(match(TokenKind::Set)){
    while(true){ Assignment a; a.column=expect(TokenKind::Identifier,"expected update column").text; expect(TokenKind::Equal,"expected ="); a.value=literal(); s->assignments.push_back(std::move(a)); if(!match(TokenKind::Comma)) break; }
    if(match(TokenKind::Where)) s->where=condition();
    expect(TokenKind::Semicolon,"expected ;"); return s;
  }
  if(match(TokenKind::Where)) s->where=condition();
  expect(TokenKind::LBrace,"expected {");
  while(!match(TokenKind::RBrace)){
    Assignment a; a.column=expect(TokenKind::Identifier,"expected update column").text; expect(TokenKind::Colon,"expected :"); a.value=literal(); expect(TokenKind::Semicolon,"expected ;"); s->assignments.push_back(std::move(a));
  }
  match(TokenKind::Semicolon); return s;
}
StatementPtr Parser::delete_stmt(){
  expect(TokenKind::Delete,"expected delete"); auto s=std::make_unique<DeleteStmt>(); if(match(TokenKind::From)) s->table=expect(TokenKind::Identifier,"expected table name").text; else s->table=expect(TokenKind::Identifier,"expected table name").text;
  if(match(TokenKind::Where)) s->where=condition();
  expect(TokenKind::Semicolon,"expected ;"); return s;
}

StatementPtr Parser::compact_stmt(){
  expect(TokenKind::Compact,"expected compact");
  if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CompactStatusStmt>(); }
  if(peek().text=="journal"){
    ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CompactJournalStatusStmt>(); }
    throw Error("expected compact journal status");
  }
  if(peek().text=="rollback"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CompactRollbackStmt>(); }
  if(peek().text=="plan"){
    ++pos_;
    auto s=std::make_unique<CompactPlanStmt>();
    if(peek().text=="database") ++pos_;
    else { if(peek().text=="table") ++pos_; if(peek().kind==TokenKind::Identifier) s->table=expect(TokenKind::Identifier,"expected table name").text; }
    expect(TokenKind::Semicolon,"expected ;");
    return s;
  }
  if(peek().text=="preflight"){
    ++pos_;
    auto s=std::make_unique<CompactPreflightStmt>();
    if(peek().text=="database") ++pos_;
    else { if(peek().text=="table") ++pos_; if(peek().kind==TokenKind::Identifier) s->table=expect(TokenKind::Identifier,"expected table name").text; }
    expect(TokenKind::Semicolon,"expected ;");
    return s;
  }
  auto s=std::make_unique<CompactStmt>();
  if(peek().text=="database") ++pos_;
  else { if(peek().text=="table") ++pos_; if(peek().kind==TokenKind::Identifier) s->table=expect(TokenKind::Identifier,"expected table name").text; }
  if(match(TokenKind::Background)) s->background=true;
  expect(TokenKind::Semicolon,"expected ;");
  return s;
}
}
