-- PrismDB MySQL compatibility suite v50
-- This file is a roadmap/test corpus; some planned cases are expected to fail until implemented.

-- sql-select-basic | Basic SQL | supported | P0
SELECT 1 AS one;

-- sql-create-insert-select | Basic SQL | supported | P0
CREATE TABLE users (id INT, name TEXT);
INSERT INTO users VALUES (1, 'mario');
SELECT * FROM users;

-- sql-update-delete | Basic SQL | supported | P0
UPDATE users SET name='neo' WHERE id=1;
DELETE FROM users WHERE id=1;

-- sql-alter-add | DDL | supported | P0
ALTER TABLE users ADD COLUMN email TEXT;

-- sql-alter-rename | DDL | foundation | P1
ALTER TABLE users RENAME TO accounts;

-- sql-alter-drop | DDL | foundation | P1
ALTER TABLE accounts DROP COLUMN email;

-- sql-expr-functions | Expressions | supported | P0
SELECT CASE WHEN id = 1 THEN COALESCE(name, 'none') ELSE CAST(id AS TEXT) END AS label FROM accounts;

-- sql-set-ops | Set operations | supported | P1
SELECT id FROM accounts UNION SELECT id FROM accounts;

-- sql-window-basic | Window functions | foundation | P1
SELECT id, ROW_NUMBER() OVER (ORDER BY id) AS rn FROM accounts;

-- sql-window-lag-lead | Window functions | foundation | P1
SELECT id, LAG(id) OVER (ORDER BY id) AS prev_id FROM accounts;

-- sql-subquery-where | Subqueries | planned | P0
SELECT * FROM accounts WHERE id IN (SELECT id FROM accounts);

-- sql-subquery-derived | Subqueries | planned | P1
SELECT * FROM (SELECT id FROM accounts) AS t;

-- sql-join-inner | Joins | supported | P0
SELECT * FROM accounts a JOIN accounts b ON a.id=b.id;

-- sql-join-left | Joins | planned | P0
SELECT * FROM accounts a LEFT JOIN accounts b ON a.id=b.id;

-- optimizer-stats | Optimizer | foundation | P0
ANALYZE accounts;
EXPLAIN SELECT * FROM accounts WHERE id=1;

-- optimizer-multijoin | Optimizer | foundation | P0
EXPLAIN SELECT * FROM accounts a JOIN accounts b ON a.id=b.id JOIN accounts c ON b.id=c.id;

-- index-composite | Indexes | planned | P0
CREATE INDEX idx_accounts_id_name ON accounts (id, name);

-- index-covering | Indexes | foundation | P1
EXPLAIN SELECT id FROM accounts WHERE id=1;

-- tx-isolation | Transactions/MVCC | foundation | P0
BEGIN;
SELECT * FROM accounts;
COMMIT;

-- tx-deadlock | Transactions/MVCC | foundation | P0
-- two-session lock wait/deadlock scenario

-- repl-snapshot-wal | Replication | foundation | P0
-- create snapshot, stream WAL, verify replica root

-- backup-pitr | Backup/PITR | foundation | P0
-- backup, mutate, PITR restore, verify result
