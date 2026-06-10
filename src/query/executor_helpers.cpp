#include "query/executor_helpers.hpp"
#include "runtime/error.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <cmath>
#include <chrono>
#include <iomanip>

namespace prism::query_exec_internal {
static bool like_match(const std::string& text, const std::string& pattern){
  size_t ti=0, pi=0, star=std::string::npos, match=0;
  while(ti<text.size()){
    if(pi<pattern.size() && (pattern[pi]=='_' || pattern[pi]==text[ti])){ ++ti; ++pi; }
    else if(pi<pattern.size() && pattern[pi]=='%'){ star=pi++; match=ti; }
    else if(star!=std::string::npos){ pi=star+1; ti=++match; }
    else return false;
  }
  while(pi<pattern.size() && pattern[pi]=='%') ++pi;
  return pi==pattern.size();
}

bool condition_matches(const TableSchema& sch, const Row& r, const Condition& c){
  auto wi=sch.column_index(c.column);
  if(!wi)throw Error("unknown where column: "+c.column);
  if(c.op=="isnull") return std::holds_alternative<std::monostate>(r.values[*wi]);
  if(c.op=="notnull") return !std::holds_alternative<std::monostate>(r.values[*wi]);
  if(c.op=="like") return like_match(value_to_string(r.values[*wi]), value_to_string(c.value));
  if(c.op=="in") {
    for(const auto& v : c.values) if(compare_values(r.values[*wi],"==",v)) return true;
    return false;
  }
  if(c.op=="between") {
    if(c.values.size()!=2) throw Error("between predicate expects two values");
    return compare_values(r.values[*wi],">=",c.values[0]) && compare_values(r.values[*wi],"<=",c.values[1]);
  }
  return compare_values(r.values[*wi],c.op,c.value);
}

static bool condition_group_matches(const TableSchema& sch, const Row& r, const std::vector<Condition>& group){
  for(const auto& c : group) if(!condition_matches(sch, r, c)) return false;
  return true;
}

bool indexable_condition(const Condition& c){ return c.op!="in" && c.op!="between" && c.op!="like" && c.op!="isnull" && c.op!="notnull"; }

bool row_matches(const TableSchema& sch,const Row& r,const SelectStmt& s){
  if(!s.or_where.empty()) {
    for(const auto& group : s.or_where) if(condition_group_matches(sch, r, group)) return true;
    return false;
  }
  if(s.where && !condition_matches(sch, r, *s.where)) return false;
  for(const auto& c : s.extra_where) if(!condition_matches(sch, r, c)) return false;
  return true;
}

void apply_order(const TableSchema& sch, std::vector<Row>& rows, const SelectStmt& s) {
  if (!s.order_by) return;
  std::vector<OrderBy> order;
  order.push_back(*s.order_by);
  order.insert(order.end(), s.extra_order_by.begin(), s.extra_order_by.end());
  struct BoundOrder { std::size_t column = 0; bool descending = false; };
  std::vector<BoundOrder> bound;
  bound.reserve(order.size());
  for (const auto& item : order) {
    auto idx = sch.column_index(item.column);
    if (!idx) throw Error("unknown order column: " + item.column);
    bound.push_back({*idx, item.descending});
  }
  std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
    for (const auto& item : bound) {
      if (compare_values(a.values[item.column], "==", b.values[item.column])) continue;
      const bool less = compare_values(a.values[item.column], "<", b.values[item.column]);
      return item.descending ? !less : less;
    }
    return false;
  });
}

void apply_window(std::vector<Row>& rows, const SelectStmt& s) {
  if (s.offset) {
    if (s.offset >= rows.size()) rows.clear();
    else rows.erase(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(s.offset));
  }
  if (s.limit && rows.size() > *s.limit) rows.resize(static_cast<std::size_t>(*s.limit));
}


static std::string trim_copy(std::string v){
  auto not_space=[](unsigned char c){ return !std::isspace(c); };
  while(!v.empty() && !not_space(static_cast<unsigned char>(v.front()))) v.erase(v.begin());
  while(!v.empty() && !not_space(static_cast<unsigned char>(v.back()))) v.pop_back();
  return v;
}
static std::string lower_copy(std::string v){ for(char& c:v) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return v; }
static bool starts_with(const std::string& s,const std::string& p){ return s.rfind(p,0)==0; }
static bool outer_call(const std::string& expr,const std::string& name,std::string& inner){
  auto e=trim_copy(expr); auto l=lower_copy(e);
  if(!starts_with(l,name) || e.empty() || e.back()!=')') return false;
  size_t p=name.size();
  while(p<l.size() && std::isspace(static_cast<unsigned char>(l[p]))) ++p;
  if(p>=l.size() || l[p]!='(') return false;
  inner=e.substr(p+1, e.size()-p-2);
  return true;
}
static std::vector<std::string> split_args(const std::string& inner){
  std::vector<std::string> out; std::string cur; int depth=0; bool quote=false; char quote_ch=0;
  for(char c: inner){
    if(quote){ cur.push_back(c); if(c==quote_ch) quote=false; continue; }
    if(c=='\'' || c=='\"'){ quote=true; quote_ch=c; cur.push_back(c); continue; }
    if(c=='('){ ++depth; cur.push_back(c); continue; }
    if(c==')'){ --depth; cur.push_back(c); continue; }
    if(c==',' && depth==0){ out.push_back(trim_copy(cur)); cur.clear(); continue; }
    cur.push_back(c);
  }
  if(!cur.empty() || !inner.empty()) out.push_back(trim_copy(cur));
  return out;
}
static Value cast_value(const Value& v,const std::string& type){
  const auto t=lower_copy(trim_copy(type));
  if(t=="char" || starts_with(t,"char(") || t=="string" || t=="text" || t=="varchar" || starts_with(t,"varchar(")) return Value{value_to_string(v)};
  if(t=="signed" || t=="unsigned" || t=="int" || t=="integer" || t=="bigint") return Value{static_cast<int64_t>(std::stoll(value_to_string(v)))};
  if(t=="real" || t=="float" || t=="double" || t=="decimal" || t=="numeric") return Value{std::stod(value_to_string(v))};
  if(t=="bool" || t=="boolean") { auto s=lower_copy(value_to_string(v)); return Value{s=="true" || s=="1" || s=="yes"}; }
  if(t=="date" || t=="datetime" || t=="timestamp" || t=="time") return Value{value_to_string(v)};
  throw Error("unsupported cast type: "+type);
}

static bool value_is_null(const Value& v){ return std::holds_alternative<std::monostate>(v); }
static double value_as_double(const Value& v){
  if(auto i=std::get_if<int64_t>(&v)) return static_cast<double>(*i);
  if(auto d=std::get_if<double>(&v)) return *d;
  if(auto b=std::get_if<bool>(&v)) return *b ? 1.0 : 0.0;
  return std::stod(value_to_string(v));
}
static int64_t value_as_i64(const Value& v){
  if(auto i=std::get_if<int64_t>(&v)) return *i;
  if(auto d=std::get_if<double>(&v)) return static_cast<int64_t>(*d);
  if(auto b=std::get_if<bool>(&v)) return *b ? 1 : 0;
  return std::stoll(value_to_string(v));
}
static std::string value_as_text(const Value& v){ return value_is_null(v) ? std::string{} : value_to_string(v); }
static Value mysql_now_value(){
  const auto now=std::chrono::system_clock::now();
  const auto tt=std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &tt);
#else
  localtime_r(&tt, &tm);
#endif
  std::ostringstream os; os << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
  return Value{os.str()};
}
Value eval_projection_value(const TableSchema& sch,const Row& r,const std::string& expr);
static std::vector<std::string> split_words_quoted(const std::string& expr){
  std::vector<std::string> out; std::string cur; bool quote=false; char quote_ch=0; int depth=0;
  for(char c: expr){
    if(quote){ cur.push_back(c); if(c==quote_ch) quote=false; continue; }
    if(c=='\'' || c=='\"'){ quote=true; quote_ch=c; cur.push_back(c); continue; }
    if(c=='('){ ++depth; cur.push_back(c); continue; }
    if(c==')'){ --depth; cur.push_back(c); continue; }
    if(std::isspace(static_cast<unsigned char>(c)) && depth==0){ if(!cur.empty()){ out.push_back(cur); cur.clear(); } continue; }
    cur.push_back(c);
  }
  if(!cur.empty()) out.push_back(cur);
  return out;
}
static bool eval_case_predicate(const TableSchema& sch,const Row& r,const std::vector<std::string>& words,size_t begin,size_t end){
  if(end<=begin) throw Error("case when expects a predicate");
  if(end-begin==1){
    auto v=eval_projection_value(sch,r,words[begin]);
    if(auto b=std::get_if<bool>(&v)) return *b;
    if(auto i=std::get_if<int64_t>(&v)) return *i!=0;
    if(auto d=std::get_if<double>(&v)) return *d!=0.0;
    if(auto str=std::get_if<std::string>(&v)) return !str->empty();
    return false;
  }
  if(end-begin==3){
    auto left=eval_projection_value(sch,r,words[begin]);
    auto op=words[begin+1];
    if(op=="=") op="==";
    auto right=eval_projection_value(sch,r,words[begin+2]);
    return compare_values(left,op,right);
  }
  if(end-begin==4 && lower_copy(words[begin+1])=="is" && lower_copy(words[begin+2])=="not" && lower_copy(words[begin+3])=="null"){
    return !std::holds_alternative<std::monostate>(eval_projection_value(sch,r,words[begin]));
  }
  if(end-begin==3 && lower_copy(words[begin+1])=="is" && lower_copy(words[begin+2])=="null"){
    return std::holds_alternative<std::monostate>(eval_projection_value(sch,r,words[begin]));
  }
  throw Error("unsupported case predicate");
}
static Value eval_case_expression(const TableSchema& sch,const Row& r,const std::string& expr){
  auto words=split_words_quoted(expr);
  if(words.size()<5 || lower_copy(words.front())!="case" || lower_copy(words.back())!="end") throw Error("malformed case expression");
  size_t i=1;
  while(i<words.size()-1){
    if(lower_copy(words[i])=="when"){
      ++i; size_t pred_begin=i;
      while(i<words.size() && lower_copy(words[i])!="then") ++i;
      if(i>=words.size()) throw Error("case when missing then");
      size_t pred_end=i++;
      if(i>=words.size()) throw Error("case then missing result");
      std::string then_expr=words[i++];
      if(eval_case_predicate(sch,r,words,pred_begin,pred_end)) return eval_projection_value(sch,r,then_expr);
      continue;
    }
    if(lower_copy(words[i])=="else"){
      ++i; if(i>=words.size()) throw Error("case else missing result");
      return eval_projection_value(sch,r,words[i]);
    }
    throw Error("expected when/else in case expression");
  }
  return Value{std::monostate{}};
}

Value eval_projection_value(const TableSchema& sch,const Row& r,const std::string& expr){
  const auto e=trim_copy(expr); const auto l=lower_copy(e);
  if(starts_with(l,"case ")) return eval_case_expression(sch,r,e);
  if(e.size()>=2 && ((e.front()=='\'' && e.back()=='\'') || (e.front()=='\"' && e.back()=='\"'))) return Value{e.substr(1,e.size()-2)};
  if(l=="null") return Value{std::monostate{}};
  if(l=="true") return Value{true};
  if(l=="false") return Value{false};
  if(!e.empty() && (std::isdigit(static_cast<unsigned char>(e.front())) || e.front()=='-')){
    char* end=nullptr; if(e.find('.')!=std::string::npos){ double d=std::strtod(e.c_str(), &end); if(end && *end=='\0') return Value{d}; }
    long long i=std::strtoll(e.c_str(), &end, 10); if(end && *end=='\0') return Value{static_cast<int64_t>(i)};
  }
  std::string inner;
  if(outer_call(e,"coalesce",inner) || outer_call(e,"ifnull",inner)){
    auto args=split_args(inner); if(args.empty()) throw Error("coalesce expects arguments");
    for(const auto& a:args){ auto v=eval_projection_value(sch,r,a); if(!std::holds_alternative<std::monostate>(v)) return v; }
    return Value{std::monostate{}};
  }
  if(outer_call(e,"nullif",inner)){
    auto args=split_args(inner); if(args.size()!=2) throw Error("nullif expects two arguments");
    auto a=eval_projection_value(sch,r,args[0]); auto b=eval_projection_value(sch,r,args[1]);
    return compare_values(a,"==",b) ? Value{std::monostate{}} : a;
  }
  if(outer_call(e,"cast",inner)){
    auto li=lower_copy(inner); auto pos=li.find(" as "); if(pos==std::string::npos) throw Error("cast expects cast(expr as type)");
    return cast_value(eval_projection_value(sch,r,inner.substr(0,pos)), inner.substr(pos+4));
  }
  if(outer_call(e,"lower",inner) || outer_call(e,"lcase",inner)){
    auto args=split_args(inner); if(args.size()!=1) throw Error("lower expects one argument");
    auto text=value_as_text(eval_projection_value(sch,r,args[0]));
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
    return Value{text};
  }
  if(outer_call(e,"upper",inner) || outer_call(e,"ucase",inner)){
    auto args=split_args(inner); if(args.size()!=1) throw Error("upper expects one argument");
    auto text=value_as_text(eval_projection_value(sch,r,args[0]));
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c){ return static_cast<char>(std::toupper(c)); });
    return Value{text};
  }
  if(outer_call(e,"length",inner) || outer_call(e,"char_length",inner) || outer_call(e,"character_length",inner)){
    auto args=split_args(inner); if(args.size()!=1) throw Error("length expects one argument");
    return Value{static_cast<int64_t>(value_as_text(eval_projection_value(sch,r,args[0])).size())};
  }
  if(outer_call(e,"concat",inner)){
    auto args=split_args(inner); std::string out;
    for(const auto& a:args){ auto v=eval_projection_value(sch,r,a); if(value_is_null(v)) return Value{std::monostate{}}; out += value_as_text(v); }
    return Value{out};
  }
  if(outer_call(e,"concat_ws",inner)){
    auto args=split_args(inner); if(args.empty()) throw Error("concat_ws expects separator and values");
    auto sep=value_as_text(eval_projection_value(sch,r,args[0])); std::string out; bool first=true;
    for(size_t i=1;i<args.size();++i){ auto v=eval_projection_value(sch,r,args[i]); if(value_is_null(v)) continue; if(!first) out += sep; out += value_as_text(v); first=false; }
    return Value{out};
  }
  if(outer_call(e,"substr",inner) || outer_call(e,"substring",inner)){
    auto args=split_args(inner); if(args.size()<2 || args.size()>3) throw Error("substring expects text,start[,length]");
    auto text=value_as_text(eval_projection_value(sch,r,args[0]));
    auto start=value_as_i64(eval_projection_value(sch,r,args[1]));
    if(start==0) start=1;
    std::size_t pos = start > 0 ? static_cast<std::size_t>(start-1) : (static_cast<std::size_t>(std::max<int64_t>(0, static_cast<int64_t>(text.size()) + start)));
    if(pos>text.size()) return Value{std::string{}};
    if(args.size()==3){ auto len=std::max<int64_t>(0,value_as_i64(eval_projection_value(sch,r,args[2]))); return Value{text.substr(pos, static_cast<std::size_t>(len))}; }
    return Value{text.substr(pos)};
  }
  if(outer_call(e,"abs",inner)){ auto args=split_args(inner); if(args.size()!=1) throw Error("abs expects one argument"); auto v=eval_projection_value(sch,r,args[0]); if(std::holds_alternative<double>(v)) return Value{std::fabs(value_as_double(v))}; return Value{static_cast<int64_t>(std::llabs(value_as_i64(v)))}; }
  if(outer_call(e,"round",inner)){ auto args=split_args(inner); if(args.empty() || args.size()>2) throw Error("round expects value[,decimals]"); double val=value_as_double(eval_projection_value(sch,r,args[0])); int64_t places=args.size()==2?value_as_i64(eval_projection_value(sch,r,args[1])):0; double scale=std::pow(10.0, static_cast<double>(places)); return Value{std::round(val*scale)/scale}; }
  if(outer_call(e,"ceil",inner) || outer_call(e,"ceiling",inner)){ auto args=split_args(inner); if(args.size()!=1) throw Error("ceil expects one argument"); return Value{std::ceil(value_as_double(eval_projection_value(sch,r,args[0])))}; }
  if(outer_call(e,"floor",inner)){ auto args=split_args(inner); if(args.size()!=1) throw Error("floor expects one argument"); return Value{std::floor(value_as_double(eval_projection_value(sch,r,args[0])))}; }
  if(l=="now()" || l=="current_timestamp()" || l=="current_timestamp") return mysql_now_value();
  if(l=="curdate()" || l=="current_date()" || l=="current_date") { auto s=value_to_string(mysql_now_value()); return Value{s.substr(0,10)}; }
  if(l=="curtime()" || l=="current_time()" || l=="current_time") { auto s=value_to_string(mysql_now_value()); return Value{s.substr(11)}; }
  auto idx=sch.column_index(e); if(idx) return r.values[*idx];
  throw Error("unknown select expression: "+expr);
}

void append_v098_plan_fields(QueryResult& out, const Plan& p) {
  out.rows.push_back({"limit_applied",p.limit_applied?"true":"false"});
  out.rows.push_back({"limit_rows",std::to_string(p.limit_rows)});
  out.rows.push_back({"topn_sort",p.topn_sort?"true":"false"});
  out.rows.push_back({"covering_index",p.covering_index?"true":"false"});
  out.rows.push_back({"predicate_pushdown",p.predicate_pushdown?"true":"false"});
  out.rows.push_back({"covering_reason",p.covering_reason});
  out.rows.push_back({"pushdown_reason",p.pushdown_reason});
  out.rows.push_back({"stats_aware",p.stats_aware?"true":"false"});
  out.rows.push_back({"execution_hint",p.execution_hint});
}

bool is_window_projection(const std::string& expr) {
  const auto l=lower_copy(trim_copy(expr));
  return starts_with(l,"row_number") || starts_with(l,"rank") || starts_with(l,"dense_rank") || starts_with(l,"lag") || starts_with(l,"lead");
}

static std::string first_identifier_after(const std::string& expr, const std::string& marker) {
  const auto l = lower_copy(expr);
  auto p = l.find(marker);
  if (p == std::string::npos) return {};
  p += marker.size();
  while (p < expr.size() && std::isspace(static_cast<unsigned char>(expr[p]))) ++p;
  std::string out;
  while (p < expr.size()) {
    const char c = expr[p];
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') out.push_back(c);
    else break;
    ++p;
  }
  return out;
}

static std::string window_function_name(const std::string& expr) {
  const auto l = lower_copy(trim_copy(expr));
  if (starts_with(l, "row_number")) return "row_number";
  if (starts_with(l, "dense_rank")) return "dense_rank";
  if (starts_with(l, "rank")) return "rank";
  if (starts_with(l, "lag")) return "lag";
  if (starts_with(l, "lead")) return "lead";
  return {};
}

static std::string window_value_argument(const std::string& expr) {
  const auto lp = expr.find('(');
  if (lp == std::string::npos) return {};
  int depth = 0;
  for (std::size_t i = lp; i < expr.size(); ++i) {
    if (expr[i] == '(') ++depth;
    else if (expr[i] == ')') {
      --depth;
      if (depth == 0) return trim_copy(expr.substr(lp + 1, i - lp - 1));
    }
  }
  return {};
}

static bool same_window_partition(const TableSchema& sch, const std::vector<Row>& rows, const std::string& partition_col, std::size_t a, std::size_t b) {
  if (partition_col.empty()) return true;
  auto idx = sch.column_index(partition_col);
  if (!idx) throw Error("unknown window partition column: " + partition_col);
  return compare_values(rows[a].values[*idx], "==", rows[b].values[*idx]);
}

static bool same_window_peer(const TableSchema& sch, const std::vector<Row>& rows, const std::string& order_col, std::size_t a, std::size_t b) {
  if (order_col.empty()) return false;
  auto idx = sch.column_index(order_col);
  if (!idx) throw Error("unknown window order column: " + order_col);
  return compare_values(rows[a].values[*idx], "==", rows[b].values[*idx]);
}

std::vector<std::string> compute_window_values(const TableSchema& sch, const std::vector<Row>& rows, const SelectStmt& s, const std::string& expr) {
  const auto fn = window_function_name(expr);
  std::string partition_col = first_identifier_after(expr, "partition by");
  std::string order_col = first_identifier_after(expr, "order by");
  if (order_col.empty() && s.order_by) order_col = s.order_by->column;
  std::vector<std::string> out(rows.size());
  if (fn == "row_number") {
    std::size_t current = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      if (i == 0 || !same_window_partition(sch, rows, partition_col, i - 1, i)) current = 1;
      else ++current;
      out[i] = std::to_string(current);
    }
    return out;
  }
  if (fn == "rank" || fn == "dense_rank") {
    std::size_t rank = 1;
    std::size_t dense = 1;
    std::size_t partition_row = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const bool new_partition = i == 0 || !same_window_partition(sch, rows, partition_col, i - 1, i);
      if (new_partition) { rank = 1; dense = 1; partition_row = 1; }
      else {
        ++partition_row;
        if (!same_window_peer(sch, rows, order_col, i - 1, i)) {
          rank = partition_row;
          ++dense;
        }
      }
      out[i] = std::to_string(fn == "dense_rank" ? dense : rank);
    }
    return out;
  }
  if (fn == "lag" || fn == "lead") {
    const auto arg = window_value_argument(expr);
    if (arg.empty()) throw Error(fn + " expects a value expression");
    for (std::size_t i = 0; i < rows.size(); ++i) {
      if (fn == "lag") {
        if (i == 0 || !same_window_partition(sch, rows, partition_col, i - 1, i)) out[i] = "null";
        else out[i] = value_to_string(eval_projection_value(sch, rows[i - 1], arg));
      } else {
        if (i + 1 >= rows.size() || !same_window_partition(sch, rows, partition_col, i, i + 1)) out[i] = "null";
        else out[i] = value_to_string(eval_projection_value(sch, rows[i + 1], arg));
      }
    }
    return out;
  }
  return out;
}
} // namespace prism::query_exec_internal
