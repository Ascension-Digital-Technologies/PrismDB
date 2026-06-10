#include "record/codec.hpp"
#include "runtime/error.hpp"
#include <cstring>
#include <sstream>
#include <limits>
#include <cmath>
namespace prism {
std::string value_to_string(const Value& v){ return std::visit([](auto&& x)->std::string{ using T=std::decay_t<decltype(x)>; if constexpr(std::is_same_v<T,std::monostate>)return "null"; else if constexpr(std::is_same_v<T,bool>)return x?"true":"false"; else if constexpr(std::is_same_v<T,std::string>)return x; else { std::ostringstream ss; ss<<x; return ss.str();}},v);}
static double num(const Value& v){ if(auto p=std::get_if<int64_t>(&v))return (double)*p; if(auto p=std::get_if<double>(&v))return *p; throw Error("numeric comparison requires numeric values"); }
bool compare_values(const Value& l,const std::string& op,const Value& r){ if(std::holds_alternative<std::string>(l)||std::holds_alternative<std::string>(r)||std::holds_alternative<bool>(l)||std::holds_alternative<bool>(r)){ auto a=value_to_string(l), b=value_to_string(r); if(op=="==")return a==b; if(op=="!=")return a!=b; if(op==">")return a>b; if(op=="<")return a<b; if(op==">=")return a>=b; if(op=="<=")return a<=b; } double a=num(l), b=num(r); if(op=="==")return a==b; if(op=="!=")return a!=b; if(op==">")return a>b; if(op=="<")return a<b; if(op==">=")return a>=b; if(op=="<=")return a<=b; throw Error("unknown operator");}
template<class T> static void push(std::vector<uint8_t>& o,const T& v){ auto p=(const uint8_t*)&v; o.insert(o.end(),p,p+sizeof(T)); }
template<class T> static T read(const std::vector<uint8_t>& b,size_t& off){ if(off+sizeof(T)>b.size())throw Error("corrupt row"); T v{}; std::memcpy(&v,b.data()+off,sizeof(T)); off+=sizeof(T); return v; }
std::vector<uint8_t> Codec::encode(const TableSchema& s,const Row& r){ if(r.values.size()!=s.columns.size())throw Error("row does not match schema"); std::vector<uint8_t> o; for(size_t i=0;i<s.columns.size();++i){ auto& c=s.columns[i]; auto& v=r.values[i]; switch(c.type){ case ValueType::Int: if(std::holds_alternative<std::monostate>(v)){ push(o,std::numeric_limits<int64_t>::min()); break; } if(!std::holds_alternative<int64_t>(v))throw Error("expected int: "+c.name); push(o,std::get<int64_t>(v)); break; case ValueType::Float: case ValueType::Decimal: { if(std::holds_alternative<std::monostate>(v)){ push(o,std::numeric_limits<double>::quiet_NaN()); break; } double d=std::holds_alternative<int64_t>(v)?(double)std::get<int64_t>(v):std::get<double>(v); push(o,d); break; } case ValueType::Bool: { uint8_t b=std::holds_alternative<std::monostate>(v)?255:(std::get<bool>(v)?1:0); push(o,b); break; } case ValueType::String: { if(std::holds_alternative<std::monostate>(v)){ uint32_t n=std::numeric_limits<uint32_t>::max(); push(o,n); break; } auto& str=std::get<std::string>(v); uint32_t n=(uint32_t)str.size(); push(o,n); o.insert(o.end(),str.begin(),str.end()); break; }}} return o; }
static Value default_value_for_type(ValueType type){
  switch(type){
    case ValueType::Int: return Value{int64_t{0}};
    case ValueType::Float:
    case ValueType::Decimal: return Value{0.0};
    case ValueType::Bool: return Value{false};
    case ValueType::String: return Value{std::string{}};
  }
  return Value{std::monostate{}};
}

static Value read_value_for_type(ValueType type,const std::vector<uint8_t>& b,size_t& off){
  switch(type){
    case ValueType::Int: { auto v=read<int64_t>(b,off); if(v==std::numeric_limits<int64_t>::min()) return Value{std::monostate{}}; return Value{v}; }
    case ValueType::Float:
    case ValueType::Decimal: { auto v=read<double>(b,off); if(std::isnan(v)) return Value{std::monostate{}}; return Value{v}; }
    case ValueType::Bool: { auto v=read<uint8_t>(b,off); if(v==255) return Value{std::monostate{}}; return Value{v!=0}; }
    case ValueType::String:{ auto n=read<uint32_t>(b,off); if(n==std::numeric_limits<uint32_t>::max()) return Value{std::monostate{}}; if(off+n>b.size())throw Error("corrupt string"); std::string str((const char*)b.data()+off,n); off+=n; return Value{std::move(str)}; }
  }
  throw Error("unknown value type");
}

Row Codec::decode(const TableSchema& s,const std::vector<uint8_t>& b){
  Row r; r.values.reserve(s.columns.size()); size_t off=0;
  for(auto& c:s.columns) { if(off>=b.size()) r.values.push_back(c.default_value ? *c.default_value : default_value_for_type(c.type)); else r.values.push_back(read_value_for_type(c.type,b,off)); }
  return r;
}

Value Codec::decode_column(const TableSchema& s,const std::vector<uint8_t>& b,size_t column_index){
  if(column_index>=s.columns.size()) throw Error("projection column out of range");
  size_t off=0;
  for(size_t i=0;i<s.columns.size();++i){
    auto value=read_value_for_type(s.columns[i].type,b,off);
    if(i==column_index) return value;
  }
  throw Error("projection column not found");
}
}
