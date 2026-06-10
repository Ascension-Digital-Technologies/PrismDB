#include "cli/shell.hpp"
#include "core/database.hpp"
#include "runtime/error.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

static void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}

static void require_contains(const std::string& text, const std::string& needle, const char* message) {
  if (text.find(needle) == std::string::npos) throw std::runtime_error(message);
}

int main() {
  auto root = std::filesystem::temp_directory_path() / "prismdb_sql_compat_test";
  std::filesystem::remove_all(root);

  prism::Database db(root);
  db.open();
  prism::Shell sh(db);

  sh.eval("auth create user admin password \"change-me-strong\" role admin;");
  sh.eval("auth login admin password \"change-me-strong\";");

  sh.eval("create table users { id int primary; name string index; email string unique; balance decimal; };");
  sh.eval("insert into users (id, name, email, balance) values (1, \"Mario\", \"mario@example.com\", 250.50);");
  sh.eval("insert into users (id, name, email, balance) values (2, \"Alice\", \"alice@example.com\", 50.00);");
  sh.eval("insert into users (id, name, email, balance) values (3, \"Zara\", \"zara@example.com\", 75.00);");

  auto select_one = sh.eval("select * from users where id == 1;");
  require(select_one.rows.size() == 1, "sql select should return one row");
  require(select_one.rows[0][1] == "Mario", "sql select should fetch Mario");

  auto ordered = sh.eval("select * from users order by name desc limit 1;");
  require(ordered.rows.size() == 1, "sql order/limit should return one row");
  require(ordered.rows[0][1] == "Zara", "sql order/limit should return the top row");

  auto eq_single = sh.eval("select * from users where id = 1;");
  require(eq_single.rows.size() == 1, "sql single equals where should work");

  auto and_filter = sh.eval("select * from users where id = 1 and name = \"Mario\";");
  require(and_filter.rows.size() == 1, "sql AND where should keep matching row");
  auto and_filter_none = sh.eval("select * from users where id = 1 and name = \"Alice\";");
  require(and_filter_none.rows.empty(), "sql AND where should reject non-matching row");


  auto or_filter = sh.eval("select * from users where id = 1 or id = 3 order by id asc;");
  require(or_filter.rows.size() == 2, "sql OR where should return two matching rows");
  require(or_filter.rows[0][0] == "1" && or_filter.rows[1][0] == "3", "sql OR where should preserve matching ids");
  auto in_filter = sh.eval("select * from users where id in (1, 3) order by id asc;");
  require(in_filter.rows.size() == 2, "sql IN where should return two matching rows");
  auto between_filter = sh.eval("select * from users where id between 1 and 2 order by id asc;");
  require(between_filter.rows.size() == 2, "sql BETWEEN where should return range matches");


  auto like_filter = sh.eval("select * from users where name like 'Ma%';");
  require(like_filter.rows.size() == 1 && like_filter.rows[0][1] == "Mario", "sql LIKE prefix should work");
  auto like_single = sh.eval("select * from users where name like 'M_rio';");
  require(like_single.rows.size() == 1, "sql LIKE underscore should work");
  auto distinct_names = sh.eval("select distinct name from users order by name asc;");
  require(distinct_names.rows.size() == 3, "sql DISTINCT projection should keep unique names");
  auto offset_rows = sh.eval("select * from users order by id asc limit 1 offset 1;");
  require(offset_rows.rows.size() == 1 && offset_rows.rows[0][0] == "2", "sql LIMIT OFFSET should skip the first row");
  auto is_not_null = sh.eval("select * from users where name is not null;");
  require(is_not_null.rows.size() == 3, "sql IS NOT NULL should match populated rows");
  auto is_null = sh.eval("select * from users where name is null;");
  require(is_null.rows.empty(), "sql IS NULL should return no populated rows");

  auto projection = sh.eval("select id, name from users where id = 1;");
  require(projection.columns.size() == 2, "sql projection should return two columns");
  require(projection.columns[0] == "id" && projection.columns[1] == "name", "sql projection should preserve column names");
  require(projection.rows.size() == 1 && projection.rows[0].size() == 2, "sql projection should return two values");
  require(projection.rows[0][1] == "Mario", "sql projection should fetch name");

  auto explain = sh.eval("explain analyze select * from users where id == 1;");
  require(explain.rows.size() >= 8, "sql explain analyze should produce plan rows");
  require(!explain.rows.empty(), "sql explain analyze should produce some output");

  sh.eval("prepare rich_user as select * from users where id == 1;");
  auto prepared = sh.eval("execute rich_user;");
  require(prepared.rows.size() == 1, "sql prepare/execute should return one row");
  require(prepared.rows[0][1] == "Mario", "prepared SQL select should fetch Mario");

  sh.eval("prepare user_by_id as select * from users where id = ?;");
  auto prepared_param = sh.eval("execute user_by_id(1);");
  require(prepared_param.rows.size() == 1, "parameterized prepared SQL select should return one row");
  require(prepared_param.rows[0][1] == "Mario", "parameterized prepared SQL select should fetch Mario");

  sh.eval("prepare insert_user as insert into users (id, name, email, balance) values (?, ?, ?, ?);");
  auto prep_insert = sh.eval("execute insert_user(4, 'Bob', 'bob@example.com', 12.50);");
  require_contains(prep_insert.message, "prepared insert affected 1", "prepared insert should affect one row");
  auto bob = sh.eval("select * from users where id = 4;");
  require(bob.rows.size() == 1 && bob.rows[0][1] == "Bob", "prepared insert should create Bob");

  sh.eval("prepare update_user_balance as update users set balance = ? where id = ?;");
  auto prep_update = sh.eval("execute update_user_balance(444.00, 4);");
  require_contains(prep_update.message, "prepared update affected 1", "prepared update should affect one row");
  auto bob_updated = sh.eval("select * from users where id = 4;");
  require(bob_updated.rows.size() == 1 && bob_updated.rows[0][3].find("444") != std::string::npos, "prepared update should change Bob balance");

  sh.eval("prepare delete_user as delete from users where id = ?;");
  auto prep_delete = sh.eval("execute delete_user(4);");
  require_contains(prep_delete.message, "prepared delete affected 1", "prepared delete should affect one row");
  auto bob_deleted = sh.eval("select * from users where id = 4;");
  require(bob_deleted.rows.empty(), "prepared delete should remove Bob");


  sh.eval("create table products (pid int primary, title string index, price decimal);");
  sh.eval("insert into products (pid, title, price) values (10, 'Keyboard', 99.99);");
  sh.eval("insert into products (pid, title, price) values (11, 'Mouse', 25.50);");
  auto single_quote = sh.eval("select * from products where title = 'Keyboard';");
  require(single_quote.rows.size() == 1, "sql single-quoted strings should work");
  auto not_equal = sh.eval("select * from products where pid <> 11;");
  require(not_equal.rows.size() == 1 && not_equal.rows[0][0] == "10", "sql <> not-equal should work");
  auto aliased = sh.eval("select title as product_name, price as amount from products as p order by price desc limit 1;");
  require(aliased.rows.size() == 1 && aliased.rows[0][0] == "Keyboard", "sql projection aliases should parse and preserve projected value");

  sh.eval("create table orders { oid int primary; user_id int index; amount decimal; category string index; };");
  sh.eval("insert into orders (oid, user_id, amount, category) values (100, 1, 25.00, \"wallet\");");
  sh.eval("insert into orders (oid, user_id, amount, category) values (101, 1, 40.00, \"wallet\");");
  sh.eval("insert into orders (oid, user_id, amount, category) values (102, 2, 10.00, \"card\");");

  auto joined = sh.eval("select * from users join orders on id = user_id;");
  require(joined.rows.size() == 3, "sql join should produce three rows");
  require_contains(joined.message, "joined_rows=3", "sql join should report joined rows");
  auto joined_alias = sh.eval("select * from users as u join orders as o on u.id = o.user_id;");
  require(joined_alias.rows.size() == 3, "sql join aliases and qualified columns should work");

  auto grouped = sh.eval("select count(*) from orders group by user_id;");
  require(grouped.rows.size() == 2, "sql group by count should produce two groups");
  require(grouped.rows[0][1] == "2", "user 1 should have two orders");
  require(grouped.rows[1][1] == "1", "user 2 should have one order");
  auto grouped_where = sh.eval("select count(*) as total from orders where category = 'wallet' group by user_id;");
  require(grouped_where.rows.size() == 1, "sql aggregate WHERE should filter input before group by");
  require(grouped_where.rows[0][0] == "1" && grouped_where.rows[0][1] == "2", "wallet group should belong to user 1 with two rows");
  auto grouped_having = sh.eval("select count(*) from orders group by user_id having count(*) > 1;");
  require(grouped_having.rows.size() == 1, "sql HAVING should filter aggregate groups");
  require(grouped_having.rows[0][0] == "1" && grouped_having.rows[0][1] == "2", "having should keep only user 1");

  auto explain_grouped = sh.eval("explain analyze select count(*) from orders group by user_id;");
  require(!explain_grouped.rows.empty(), "sql explain analyze aggregate should produce rows");

  sh.eval("update users set balance = 300.00 where id == 1;");
  auto updated = sh.eval("select * from users where id == 1;");
  require(updated.rows.size() == 1, "sql update should keep row visible");
  require(updated.rows[0][3].find("300") != std::string::npos, "sql update should change balance");

  sh.eval("delete from users where id == 2;");
  auto after_delete = sh.eval("select * from users order by id asc;");
  require(after_delete.rows.size() == 2, "sql delete should remove one row");
  require(after_delete.rows[0][0] == "1", "remaining first row should be id 1");
  require(after_delete.rows[1][0] == "3", "remaining second row should be id 3");


  sh.eval("create table logs { lid int primary; user_id int; message string; };");
  sh.eval("insert into logs (lid, user_id, message) values (1, 1, 'hello');");
  sh.eval("insert into logs (lid, user_id, message) values (2, 2, 'world');");
  auto create_index = sh.eval("create index idx_logs_user on logs (user_id);");
  require_contains(create_index.message, "created index idx_logs_user", "sql create index should report success");
  auto index_status = sh.eval("index status logs;");
  require_contains(index_status.message, "user_id", "sql create index should update index metadata");
  auto indexed_lookup = sh.eval("select * from logs where user_id = 1;");
  require(indexed_lookup.rows.size() == 1 && indexed_lookup.rows[0][2] == "hello", "sql create index should preserve indexed lookup behavior");

  auto create_unique_index = sh.eval("create unique index ux_logs_message on logs (message);");
  require_contains(create_unique_index.message, "created unique index ux_logs_message", "sql create unique index should report success");
  bool duplicate_body_failed = false;
  try { sh.eval("insert into logs (lid, user_id, message) values (4, 13, 'hello');"); } catch (const std::exception&) { duplicate_body_failed = true; }
  require(duplicate_body_failed, "sql create unique index should reject duplicate inserts");
  auto drop_unique_index = sh.eval("drop index ux_logs_message on logs;");
  require_contains(drop_unique_index.message, "dropped index ux_logs_message", "sql drop unique index should report success");
  sh.eval("insert into logs (lid, user_id, message) values (4, 13, 'hello');");
  auto duplicate_after_drop = sh.eval("select * from logs where message = 'hello' order by lid asc;");
  require(duplicate_after_drop.rows.size() == 2, "sql drop unique index should allow duplicate values afterward");
  auto drop_regular_index = sh.eval("drop index idx_logs_user on logs (user_id);");
  require_contains(drop_regular_index.message, "dropped index idx_logs_user", "sql drop index should report success");

  auto sum_grouped = sh.eval("select sum(amount) from orders group by user_id;");
  require(sum_grouped.rows.size() == 2, "sql SUM group by should produce two groups");
  auto avg_grouped = sh.eval("select avg(amount) from orders group by user_id;");
  require(avg_grouped.rows.size() == 2, "sql AVG group by should produce two groups");
  auto min_grouped = sh.eval("select min(amount) from orders group by user_id;");
  require(min_grouped.rows.size() == 2, "sql MIN group by should produce two groups");
  auto max_grouped = sh.eval("select max(amount) from orders group by user_id;");
  require(max_grouped.rows.size() == 2, "sql MAX group by should produce two groups");

  auto multi_order = sh.eval("select * from orders order by user_id asc, amount desc;");
  require(multi_order.rows.size() == 3, "sql multi-column ORDER BY should return all orders");
  require(multi_order.rows[0][1] == "1" && multi_order.rows[0][2].find("40") != std::string::npos, "sql multi-column ORDER BY should sort secondary column descending");
  require(multi_order.rows[1][1] == "1" && multi_order.rows[1][2].find("25") != std::string::npos, "sql multi-column ORDER BY should keep second user 1 order after higher amount");


  auto alter = sh.eval("alter table users add column state string;");
  require_contains(alter.message, "altered table users add column state", "sql alter table add column should report success");
  auto altered_existing = sh.eval("select id, state from users where id = 1;");
  require(altered_existing.rows.size() == 1, "altered table should keep existing rows readable");
  require(altered_existing.rows[0].size() == 2, "altered projection should include new column");

  auto rename = sh.eval("alter table users rename column state to region;");
  require_contains(rename.message, "altered table users rename column state to region", "sql alter table rename column should report success");
  auto renamed_projection = sh.eval("select id, region from users where id = 1;");
  require(renamed_projection.rows.size() == 1, "renamed column should be selectable");
  bool old_column_failed = false;
  try { sh.eval("select state from users where id = 1;"); } catch (const std::exception&) { old_column_failed = true; }
  require(old_column_failed, "old renamed column should no longer bind");

  auto drop = sh.eval("alter table users drop column region;");
  require_contains(drop.message, "altered table users drop column region", "sql alter table drop column should report success");
  auto after_drop = sh.eval("select id, name from users where id = 1;");
  require(after_drop.rows.size() == 1, "dropped tail column should keep remaining row readable");
  bool dropped_column_failed = false;
  try { sh.eval("select region from users where id = 1;"); } catch (const std::exception&) { dropped_column_failed = true; }
  require(dropped_column_failed, "dropped column should no longer bind");


  auto add_default = sh.eval("alter table users add column tier string default 'active';");
  require_contains(add_default.message, "altered table users add column tier", "sql alter table add column default should report success");
  auto default_existing = sh.eval("select id, tier from users where id = 1;");
  require(default_existing.rows.size() == 1 && default_existing.rows[0][1] == "active", "alter table add column default should apply to existing decoded rows");
  sh.eval("insert into users (id, name, email, balance) values (5, 'Eve', 'eve@example.com', 5.00);");
  auto default_inserted = sh.eval("select id, tier from users where id = 5;");
  require(default_inserted.rows.size() == 1 && default_inserted.rows[0][1] == "active", "column default should apply to SQL inserts missing the column");



  sh.eval("create table accounts (aid int primary, owner string not null, acct_status string not null default 'active');");
  bool missing_not_null_failed = false;
  try { sh.eval("insert into accounts (aid) values (1);"); } catch (const std::exception&) { missing_not_null_failed = true; }
  require(missing_not_null_failed, "SQL NOT NULL should reject missing required values");
  sh.eval("insert into accounts (aid, owner) values (1, 'Mario');");
  auto account_default = sh.eval("select aid, owner, acct_status from accounts where aid = 1;");
  require(account_default.rows.size() == 1 && account_default.rows[0][2] == "active", "SQL NOT NULL DEFAULT should populate omitted defaulted values");
  bool update_null_failed = false;
  try { sh.eval("update accounts set owner = null where aid = 1;"); } catch (const std::exception&) { update_null_failed = true; }
  require(update_null_failed, "SQL NOT NULL should reject null updates");
  auto add_not_null_default = sh.eval("alter table accounts add column tier string not null default 'standard';");
  require_contains(add_not_null_default.message, "altered table accounts add column tier", "ALTER TABLE ADD COLUMN NOT NULL DEFAULT should succeed");
  auto tier_default = sh.eval("select aid, tier from accounts where aid = 1;");
  require(tier_default.rows.size() == 1 && tier_default.rows[0][1] == "standard", "not null default should decode for existing rows");


  sh.eval("create table invoices (iid int primary, account_id int index, total decimal);");
  sh.eval("insert into invoices (iid, account_id, total) values (1, 1, 19.99);");
  auto add_fk = sh.eval("alter table invoices add foreign key (account_id) references accounts(aid);");
  require_contains(add_fk.message, "add foreign key account_id references accounts(aid)", "SQL foreign key should report success");
  sh.eval("insert into invoices (iid, account_id, total) values (2, 1, 20.00);");
  bool missing_parent_failed = false;
  try { sh.eval("insert into invoices (iid, account_id, total) values (3, 999, 1.00);"); } catch (const std::exception&) { missing_parent_failed = true; }
  require(missing_parent_failed, "SQL foreign key should reject missing parent insert");
  bool update_missing_parent_failed = false;
  try { sh.eval("update invoices set account_id = 999 where iid = 2;"); } catch (const std::exception&) { update_missing_parent_failed = true; }
  require(update_missing_parent_failed, "SQL foreign key should reject update to missing parent");
  bool parent_delete_failed = false;
  try { sh.eval("delete from accounts where aid = 1;"); } catch (const std::exception&) { parent_delete_failed = true; }
  require(parent_delete_failed, "SQL foreign key should reject deleting referenced parent rows");
  auto drop_fk = sh.eval("alter table invoices drop foreign key (account_id) references accounts(aid);");
  require_contains(drop_fk.message, "drop foreign key account_id references accounts(aid)", "SQL drop foreign key should report success");
  sh.eval("insert into invoices (iid, account_id, total) values (4, 999, 2.00);");
  auto after_drop_fk = sh.eval("select * from invoices where account_id = 999;");
  require(after_drop_fk.rows.size() == 1, "SQL drop foreign key should remove child insert enforcement");

  sh.eval("create table fk_parent_cascade (id int primary, label string);");
  sh.eval("create table fk_child_cascade (id int primary, parent_id int index);");
  sh.eval("insert into fk_parent_cascade (id, label) values (1, 'p1');");
  sh.eval("insert into fk_child_cascade (id, parent_id) values (10, 1);");
  auto cascade_fk = sh.eval("alter table fk_child_cascade add foreign key (parent_id) references fk_parent_cascade(id) on delete cascade;");
  require_contains(cascade_fk.message, "on delete cascade", "SQL foreign key cascade should report action");
  sh.eval("delete from fk_parent_cascade where id = 1;");
  auto cascade_child = sh.eval("select * from fk_child_cascade where parent_id = 1;");
  require(cascade_child.rows.empty(), "SQL foreign key cascade should delete dependent rows");

  sh.eval("create table fk_parent_null (id int primary, label string);");
  sh.eval("create table fk_child_null (id int primary, parent_id int index);");
  sh.eval("insert into fk_parent_null (id, label) values (1, 'p1');");
  sh.eval("insert into fk_child_null (id, parent_id) values (10, 1);");
  auto set_null_fk = sh.eval("alter table fk_child_null add foreign key (parent_id) references fk_parent_null(id) on delete set null;");
  require_contains(set_null_fk.message, "on delete set_null", "SQL foreign key set null should report action");
  sh.eval("delete from fk_parent_null where id = 1;");
  auto null_child = sh.eval("select * from fk_child_null where parent_id is null;");
  require(null_child.rows.size() == 1, "SQL foreign key set null should null dependent rows");


  sh.eval("create table checks (id int primary, balance decimal, check (balance >= 0));");
  sh.eval("insert into checks (id, balance) values (1, 10.00);");
  bool check_failed = false;
  try { sh.eval("insert into checks (id, balance) values (2, -1.00);"); } catch (const std::exception&) { check_failed = true; }
  require(check_failed, "SQL CHECK should reject invalid inserts");

  sh.eval("create table defaults_expr (id int primary, created string default now(), token string default uuid());");
  sh.eval("insert into defaults_expr (id) values (1);");
  auto expr_defaults = sh.eval("select id, created, token from defaults_expr where id = 1;");
  require(expr_defaults.rows.size() == 1, "SQL function defaults should decode existing insert");
  require(expr_defaults.rows[0][1] == "now()" && expr_defaults.rows[0][2] == "uuid()", "SQL function defaults should be preserved as default expressions");

  sh.eval("start transaction;");
  sh.eval("insert into users (id, name, email, balance) values (6, 'Temp', 'temp@example.com', 1.00);");
  sh.eval("savepoint before_more;");
  sh.eval("insert into users (id, name, email, balance) values (7, 'Temp2', 'temp2@example.com', 1.00);");
  sh.eval("rollback to savepoint before_more;");
  sh.eval("commit;");
  auto savepoint_keep = sh.eval("select * from users where id = 6;");
  auto savepoint_drop = sh.eval("select * from users where id = 7;");
  require(savepoint_keep.rows.size() == 1, "SQL savepoint should keep pre-savepoint staged writes");
  require(savepoint_drop.rows.empty(), "SQL rollback to savepoint should discard later staged writes");

  sh.eval("create table left_join_extra (id int primary, user_id int, note string);");
  sh.eval("insert into left_join_extra (id, user_id, note) values (1, 999, 'orphan-right');");
  auto left_join = sh.eval("select * from users left join left_join_extra on id = user_id;");
  require(left_join.rows.size() >= 1, "SQL LEFT JOIN should return left rows even without right matches");

  auto view_create = sh.eval("create view active_users as select * from users where id = 1;");
  require_contains(view_create.message, "created view active_users", "SQL CREATE VIEW should report success");
  auto view_status = sh.eval("view status;");
  require_contains(view_status.message, "active_users", "view status should include created view");
  require_contains(view_status.message, "select_execution=enabled", "view status should report selectable views");
  auto view_select = sh.eval("select * from active_users;");
  require(view_select.rows.size() == 1, "SQL view should be selectable");
  auto plan_cache = sh.eval("plan cache status;");
  require_contains(plan_cache.message, "prepared_selects", "plan cache status should include prepared select count");
  require_contains(plan_cache.message, "schema_invalidation=enabled", "plan cache should report schema invalidation");
  require_contains(plan_cache.message, "view_dependency_invalidation=enabled", "plan cache should report view dependency invalidation");
  auto optimizer_stats = sh.eval("optimizer stats status;");
  require_contains(optimizer_stats.message, "optimizer_stats=v25", "optimizer stats should report v25");
  auto sql_errors = sh.eval("sql errors status;");
  require_contains(sql_errors.message, "SQL_SYNTAX_ERROR", "sql errors status should expose syntax class");
  auto sql_gate = sh.eval("sql full gate;");
  require_contains(sql_gate.message, "views=selectable", "sql full gate should report selectable views");
  require_contains(sql_gate.message, "status=pass", "sql full gate should pass");
  auto view_drop = sh.eval("drop view active_users;");
  require_contains(view_drop.message, "dropped view active_users", "SQL DROP VIEW should report success");

  auto planner = sh.eval("planner status;");
  require_contains(planner.message, "planner_status", "planner status should be available after sql");
  return 0;
}
