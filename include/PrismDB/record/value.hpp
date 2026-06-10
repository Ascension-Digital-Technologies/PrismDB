#pragma once
#include <cstdint>
#include <string>
#include <variant>
#include <vector>
namespace prism { using Value=std::variant<std::monostate,int64_t,double,bool,std::string>; struct Row{std::vector<Value> values;}; std::string value_to_string(const Value& v); bool compare_values(const Value& l,const std::string& op,const Value& r); }
