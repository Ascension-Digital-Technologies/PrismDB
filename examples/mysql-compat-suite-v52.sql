-- PrismDB MySQL compatibility suite v52
-- Runnable cases may be executed individually by scripts/mysql-compat-suite.py --binary <path>.
-- Blocked/planned cases remain documented until their engine features land.

-- case: sql-select-basic | Basic SQL | supported | runnable | P0
-- expected: one row, one column named one
SELECT 1 AS one;

-- case: sql-create-insert-select | Basic SQL | supported | runnable | P0
-- expected: row returned with id/name
CREATE TABLE users (id INT, name TEXT);
INSERT INTO users VALUES (1, 'mario');
SELECT * FROM users;

-- case: sql-update-delete | Basic SQL | supported | runnable | P0
-- expected: empty result after delete
CREATE TABLE upd (id INT, name TEXT);
INSERT INTO upd VALUES (1, 'mario');
UPDATE upd SET name='neo' WHERE id=1;
DELETE FROM upd WHERE id=1;
SELECT * FROM upd;

-- case: sql-alter-add | DDL | supported | runnable | P0
-- expected: schema includes email
CREATE TABLE alter_add (id INT);
ALTER TABLE alter_add ADD COLUMN email TEXT;

-- case: sql-alter-rename | DDL | foundation | runnable | P1
-- expected: table renamed
CREATE TABLE alter_rename (id INT);
ALTER TABLE alter_rename RENAME TO alter_renamed;

-- case: sql-alter-drop | DDL | foundation | runnable | P1
-- expected: schema rebuild succeeds
CREATE TABLE alter_drop (id INT, email TEXT);
ALTER TABLE alter_drop DROP COLUMN email;

-- case: sql-expr-functions | Expressions | supported | runnable | P0
-- expected: computed label none
CREATE TABLE expr (id INT, name TEXT);
INSERT INTO expr VALUES (1, NULL);
SELECT CASE WHEN id = 1 THEN COALESCE(name, 'none') ELSE CAST(id AS TEXT) END AS label FROM expr;

-- case: sql-string-functions | Expressions | supported | runnable | P0
-- expected: string function projections match MySQL-style behavior
CREATE TABLE strfn (id INT, name TEXT);
INSERT INTO strfn VALUES (1, 'Mario');
SELECT LOWER(name) AS lower_name, UPPER(name) AS upper_name, LENGTH(name) AS len, CONCAT(name, '-db') AS label, SUBSTRING(name, 2, 3) AS mid FROM strfn;

-- case: sql-numeric-functions | Expressions | supported | runnable | P0
-- expected: numeric scalar functions return MySQL-style values
CREATE TABLE numfn (id INT, amount DOUBLE);
INSERT INTO numfn VALUES (1, -12.75);
SELECT ABS(amount) AS abs_amount, ROUND(amount, 1) AS rounded, CEIL(amount) AS ceil_amount, FLOOR(amount) AS floor_amount FROM numfn;

-- case: sql-date-functions | Expressions | foundation | runnable | P1
-- expected: date/time scalar functions return formatted strings
CREATE TABLE dtfn (id INT);
INSERT INTO dtfn VALUES (1);
SELECT NOW() AS now_value, CURDATE() AS date_value, CURTIME() AS time_value FROM dtfn;

-- case: sql-set-ops | Set operations | supported | runnable | P1
-- expected: UNION dedups; UNION ALL keeps duplicates
SELECT 1 AS id UNION SELECT 1 AS id;
SELECT 1 AS id UNION ALL SELECT 1 AS id;

-- case: sql-window-basic | Window functions | foundation | runnable | P1
-- expected: ordered row numbers
CREATE TABLE win (id INT);
INSERT INTO win VALUES (1);
INSERT INTO win VALUES (2);
SELECT id, ROW_NUMBER() OVER (ORDER BY id) AS rn FROM win;

-- case: sql-window-lag-lead | Window functions | foundation | runnable | P1
-- expected: previous/next values
CREATE TABLE laglead (id INT);
INSERT INTO laglead VALUES (1);
INSERT INTO laglead VALUES (2);
SELECT id, LAG(id) OVER (ORDER BY id) AS prev_id, LEAD(id) OVER (ORDER BY id) AS next_id FROM laglead;

-- case: sql-subquery-where | Subqueries | planned | blocked | P0
-- expected: filtered result
-- SELECT * FROM accounts WHERE id IN (SELECT id FROM accounts);

-- case: sql-subquery-exists | Subqueries | planned | blocked | P0
-- expected: semi-join style filter
-- SELECT * FROM accounts a WHERE EXISTS (SELECT 1 FROM accounts b WHERE b.id=a.id);

-- case: sql-subquery-derived | Subqueries | planned | blocked | P1
-- expected: derived result
-- SELECT * FROM (SELECT id FROM accounts) AS t;

-- case: sql-join-inner | Joins | supported | blocked | P0
-- expected: joined result
-- SELECT * FROM accounts a JOIN accounts b ON a.id=b.id;

-- case: sql-join-left | Joins | planned | blocked | P0
-- expected: outer join result
-- SELECT * FROM accounts a LEFT JOIN accounts b ON a.id=b.id;

-- case: optimizer-stats | Optimizer | foundation | blocked | P0
-- expected: estimated rows/cost
-- ANALYZE accounts; EXPLAIN SELECT * FROM accounts WHERE id=1;

-- case: optimizer-multijoin | Optimizer | foundation | blocked | P0
-- expected: costed join order
-- EXPLAIN SELECT * FROM accounts a JOIN accounts b ON a.id=b.id JOIN accounts c ON b.id=c.id;

-- case: index-composite | Indexes | planned | blocked | P0
-- expected: index created and planned
-- CREATE INDEX idx_accounts_id_name ON accounts (id, name);

-- case: index-covering | Indexes | foundation | blocked | P1
-- expected: index-only plan
-- EXPLAIN SELECT id FROM accounts WHERE id=1;

-- case: tx-isolation | Transactions/MVCC | foundation | blocked | P0
-- expected: isolation invariant
-- BEGIN; SELECT * FROM accounts; COMMIT;

-- case: tx-deadlock | Transactions/MVCC | foundation | planned | P0
-- expected: deadlock victim selected
-- -- two-session lock wait/deadlock scenario

-- case: repl-snapshot-wal | Replication | foundation | planned | P0
-- expected: replica catches up
-- -- create snapshot, stream WAL, verify replica root

-- case: backup-pitr | Backup/PITR | foundation | planned | P0
-- expected: restored state matches target
-- -- backup, mutate, PITR restore, verify result
