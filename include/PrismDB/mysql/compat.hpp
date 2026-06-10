#pragma once

#include <string>
#include <vector>

namespace prismdb::mysql {

struct TypeMapping {
  std::string mysql_type;
  std::string prism_type;
  std::string note;
};

struct SqlNormalizationReport {
  std::string original;
  std::string normalized;
  std::vector<std::string> rewrites;
};

std::string normalize_mysql_sql(std::string sql);
SqlNormalizationReport analyze_mysql_sql(std::string sql);
TypeMapping normalize_mysql_type(std::string mysql_type);
std::vector<TypeMapping> mysql_type_mappings();
std::string render_type_mapping_table();

} // namespace prismdb::mysql
