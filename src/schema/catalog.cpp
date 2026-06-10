#include "schema/catalog.hpp"
#include "runtime/error.hpp"
#include <fstream>
#include <sstream>
namespace prism {
std::string type_name(ValueType t){ switch(t){case ValueType::Int:return "int";case ValueType::Float:return "float";case ValueType::Bool:return "bool";case ValueType::String:return "string";case ValueType::Decimal:return "decimal";} return "string"; }
ValueType parse_type(const std::string& n){ if(n=="int")return ValueType::Int; if(n=="float")return ValueType::Float; if(n=="bool")return ValueType::Bool; if(n=="string")return ValueType::String; if(n=="decimal")return ValueType::Decimal; throw Error("unknown type: "+n); }
Value parse_default_literal(ValueType type, const std::string& raw){
  switch(type){
    case ValueType::Int: return Value{static_cast<int64_t>(std::stoll(raw))};
    case ValueType::Float:
    case ValueType::Decimal: return Value{std::stod(raw)};
    case ValueType::Bool: return Value{raw=="true" || raw=="1"};
    case ValueType::String: return Value{raw};
  }
  return Value{std::monostate{}};
}
static std::string serialize_default_literal(const Value& v){ return value_to_string(v); }
size_t TableSchema::column_index_or_throw(const std::string& n) const { auto idx = column_index(n); if(!idx) throw Error("unknown column: "+n); return *idx; }
void assign_schema_ids(TableSchema& schema, TableId table_id, SchemaVersion version) {
  schema.id = table_id;
  schema.version = version == 0 ? 1 : version;
  for(size_t i=0;i<schema.columns.size();++i) schema.columns[i].id = static_cast<ColumnId>(i);
}
Catalog::Catalog(std::filesystem::path root):root_(std::move(root)){}
TableId Catalog::next_table_id() const { TableId max_id = 0; for(const auto& [_, s] : tables_) if(s.id > max_id) max_id = s.id; return max_id + 1; }
void Catalog::rebuild_id_index(){ id_to_name_.clear(); TableId fallback = 1; for(auto& [name, schema] : tables_) { if(schema.id == InvalidTableId) assign_schema_ids(schema, fallback++); else assign_schema_ids(schema, schema.id, schema.version); id_to_name_[schema.id] = name; } }
void Catalog::load(){ tables_.clear(); id_to_name_.clear(); auto p=root_/"catalog.ast"; if(!std::filesystem::exists(p))return; std::ifstream in(p); if(!in)throw Error("could not read catalog"); std::string line; TableSchema cur; bool active=false; while(std::getline(in,line)){ if(line.empty())continue; std::istringstream ss(line); std::string tag; ss>>tag; if(tag=="table"){ if(active)tables_[cur.name]=cur; cur=TableSchema{}; ss>>cur.name; active=true; } else if(tag=="table_meta"){ ss>>cur.id>>cur.version; } else if(tag=="column"){ Column c; std::string ty; ss>>c.name>>ty>>c.primary>>c.unique>>c.indexed>>c.encrypted; c.type=parse_type(ty); std::string opt; while(ss>>opt){ if(opt=="default"){ std::string raw; ss>>raw; if(!raw.empty()) c.default_value=parse_default_literal(c.type, raw); } else if(opt=="notnull") c.nullable=false; else if(opt=="nullable") c.nullable=true; } c.id=static_cast<ColumnId>(cur.columns.size()); cur.columns.push_back(c); } else if(tag=="foreign_key"){ ForeignKey fk; ss>>fk.column>>fk.ref_table>>fk.ref_column; std::string action; if(ss>>action) fk.on_delete=action; if(!fk.column.empty()&&!fk.ref_table.empty()&&!fk.ref_column.empty()) cur.foreign_keys.push_back(std::move(fk)); } else if(tag=="check"){ CheckConstraint ck; std::string raw; ss>>ck.column>>ck.op>>raw; if(!ck.column.empty()&&!ck.op.empty()&&!raw.empty()){ auto idx=cur.column_index(ck.column); ck.value=parse_default_literal(idx?cur.columns[*idx].type:ValueType::String, raw); cur.checks.push_back(std::move(ck)); } } else if(tag=="end"&&active){ if(cur.id==InvalidTableId) assign_schema_ids(cur, next_table_id()); else assign_schema_ids(cur, cur.id, cur.version); tables_[cur.name]=cur; cur=TableSchema{}; active=false; }} if(active){ if(cur.id==InvalidTableId) assign_schema_ids(cur, next_table_id()); else assign_schema_ids(cur, cur.id, cur.version); tables_[cur.name]=cur; } rebuild_id_index(); }
void Catalog::save() const{ std::filesystem::create_directories(root_); std::ofstream out(root_/"catalog.ast",std::ios::trunc); if(!out)throw Error("could not write catalog"); for(auto& [n,s]:tables_){ out<<"table "<<n<<'\n'; out<<"table_meta "<<s.id<<' '<<s.version<<'\n'; for(auto& c:s.columns){ out<<"column "<<c.name<<' '<<type_name(c.type)<<' '<<c.primary<<' '<<c.unique<<' '<<c.indexed<<' '<<c.encrypted; if(!c.nullable) out<<" notnull"; if(c.default_value) out<<" default "<<serialize_default_literal(*c.default_value); out<<'\n'; } for(const auto& fk:s.foreign_keys){ out<<"foreign_key "<<fk.column<<' '<<fk.ref_table<<' '<<fk.ref_column<<' '<<fk.on_delete<<'\n'; } for(const auto& ck:s.checks){ out<<"check "<<ck.column<<' '<<ck.op<<' '<<serialize_default_literal(ck.value)<<'\n'; } out<<"end\n"; }}
bool Catalog::has_table(const std::string& n) const{return tables_.contains(n);} 
void Catalog::create_table(TableSchema s){ if(s.name.empty()||s.columns.empty())throw Error("invalid table schema"); if(tables_.contains(s.name))throw Error("table already exists: "+s.name); assign_schema_ids(s, next_table_id(), 1); tables_[s.name]=std::move(s); rebuild_id_index(); save(); }

void Catalog::mark_indexed(const std::string& table, const std::string& column){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  auto idx=it->second.column_index(column);
  if(!idx)throw Error("unknown column: "+table+"."+column);
  auto& c=it->second.columns[*idx];
  if(c.primary||c.unique||c.indexed){ save(); return; }
  c.indexed=true;
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
}

void Catalog::mark_unique(const std::string& table, const std::string& column){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  auto idx=it->second.column_index(column);
  if(!idx)throw Error("unknown column: "+table+"."+column);
  auto& c=it->second.columns[*idx];
  if(c.primary||c.unique){ save(); return; }
  c.unique=true;
  c.indexed=true;
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
}

void Catalog::drop_index(const std::string& table, const std::string& column){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  auto idx=it->second.column_index(column);
  if(!idx)throw Error("unknown column: "+table+"."+column);
  auto& c=it->second.columns[*idx];
  if(c.primary) throw Error("cannot drop primary key index: "+table+"."+column);
  if(!c.indexed && !c.unique) throw Error("column is not indexed: "+table+"."+column);
  c.unique=false;
  c.indexed=false;
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
}

void Catalog::add_column(const std::string& table, Column column){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  if(column.name.empty())throw Error("column name required");
  if(it->second.column_index(column.name)) throw Error("column already exists: "+table+"."+column.name);
  column.id = InvalidColumnId;
  it->second.columns.push_back(std::move(column));
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
}

void Catalog::rename_column(const std::string& table, const std::string& old_name, const std::string& new_name){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  if(old_name.empty() || new_name.empty()) throw Error("column rename requires old and new names");
  auto old_idx=it->second.column_index(old_name);
  if(!old_idx) throw Error("unknown column: "+table+"."+old_name);
  if(it->second.column_index(new_name)) throw Error("column already exists: "+table+"."+new_name);
  it->second.columns[*old_idx].name = new_name;
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
}

Column Catalog::drop_column(const std::string& table, const std::string& column){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  if(column.empty()) throw Error("column drop requires a column name");
  auto idx=it->second.column_index(column);
  if(!idx) throw Error("unknown column: "+table+"."+column);
  if(it->second.columns.size() <= 1) throw Error("cannot drop the last column from table: "+table);
  if(it->second.columns[*idx].primary) throw Error("cannot drop primary key column: "+table+"."+column);
  if(*idx + 1 != it->second.columns.size()) throw Error("drop column currently supports tail columns only: "+table+"."+column);
  for(const auto& fk:it->second.foreign_keys) if(fk.column==column) throw Error("cannot drop foreign key column: "+table+"."+column);
  for(const auto& [other_name, other_schema]:tables_) { for(const auto& fk:other_schema.foreign_keys) if(fk.ref_table==table && fk.ref_column==column) throw Error("cannot drop referenced column: "+table+"."+column); }
  Column removed = it->second.columns[*idx];
  it->second.columns.erase(it->second.columns.begin() + static_cast<std::ptrdiff_t>(*idx));
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
  return removed;
}

Column Catalog::modify_column(const std::string& table, const Column& column){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  if(column.name.empty()) throw Error("column modify requires a column name");
  auto idx=it->second.column_index(column.name);
  if(!idx) throw Error("unknown column: "+table+"."+column.name);
  Column previous=it->second.columns[*idx];
  Column next=column;
  next.id=previous.id;
  it->second.columns[*idx]=std::move(next);
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
  return previous;
}

Column Catalog::change_column(const std::string& table, const std::string& old_name, const Column& column){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  if(old_name.empty() || column.name.empty()) throw Error("column change requires old and new names");
  auto idx=it->second.column_index(old_name);
  if(!idx) throw Error("unknown column: "+table+"."+old_name);
  if(column.name != old_name && it->second.column_index(column.name)) throw Error("column already exists: "+table+"."+column.name);
  Column previous=it->second.columns[*idx];
  Column next=column;
  next.id=previous.id;
  it->second.columns[*idx]=std::move(next);
  for(auto& fk:it->second.foreign_keys) if(fk.column==old_name) fk.column=column.name;
  for(auto& [other_name, other_schema]:tables_) {
    for(auto& fk:other_schema.foreign_keys) if(fk.ref_table==table && fk.ref_column==old_name) fk.ref_column=column.name;
  }
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
  return previous;
}

void Catalog::add_foreign_key(const std::string& table, const std::string& column, const std::string& ref_table, const std::string& ref_column, const std::string& on_delete){
  auto it=tables_.find(table);
  if(it==tables_.end())throw Error("unknown table: "+table);
  if(!it->second.column_index(column)) throw Error("unknown column: "+table+"."+column);
  auto ref=tables_.find(ref_table);
  if(ref==tables_.end())throw Error("unknown referenced table: "+ref_table);
  if(!ref->second.column_index(ref_column)) throw Error("unknown referenced column: "+ref_table+"."+ref_column);
  for(const auto& fk:it->second.foreign_keys) if(fk.column==column && fk.ref_table==ref_table && fk.ref_column==ref_column && fk.on_delete==on_delete){ save(); return; }
  it->second.foreign_keys.push_back(ForeignKey{column, ref_table, ref_column, on_delete});
  ++it->second.version;
  assign_schema_ids(it->second, it->second.id, it->second.version);
  rebuild_id_index();
  save();
}

ForeignKey Catalog::drop_foreign_key(const std::string& table, const std::string& column, const std::optional<std::string>& ref_table, const std::optional<std::string>& ref_column){
  auto it=tables_.find(table);
  if(it==tables_.end()) throw Error("unknown table: "+table);
  if(!it->second.column_index(column)) throw Error("unknown column: "+table+"."+column);
  auto& fks = it->second.foreign_keys;
  for(auto fk_it=fks.begin(); fk_it!=fks.end(); ++fk_it){
    if(fk_it->column!=column) continue;
    if(ref_table && fk_it->ref_table!=*ref_table) continue;
    if(ref_column && fk_it->ref_column!=*ref_column) continue;
    ForeignKey removed=*fk_it;
    fks.erase(fk_it);
    ++it->second.version;
    assign_schema_ids(it->second, it->second.id, it->second.version);
    rebuild_id_index();
    save();
    return removed;
  }
  throw Error("foreign key not found: "+table+"."+column);
}

const TableSchema& Catalog::table(const std::string& n) const{ auto it=tables_.find(n); if(it==tables_.end())throw Error("unknown table: "+n); return it->second; }
const TableSchema& Catalog::table(TableId id) const{ auto it=id_to_name_.find(id); if(it==id_to_name_.end())throw Error("unknown table id: "+std::to_string(id)); return table(it->second); }
std::optional<TableId> Catalog::table_id(const std::string& n) const{ auto it=tables_.find(n); if(it==tables_.end()) return std::nullopt; return it->second.id; }
std::string Catalog::id_status() const { std::ostringstream ss; ss << "catalog_ids tables=" << tables_.size(); for(const auto& [name, s] : tables_) ss << "\n" << name << " table_id=" << s.id << " schema_version=" << s.version << " columns=" << s.columns.size(); return ss.str(); }
}
