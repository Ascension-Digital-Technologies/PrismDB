# Changelog

## 1.6.0-rc1-v131-stable-release-candidate

- Added v127 stable GitHub release packaging and repo hygiene gates.
- Added v128 Windows installer verification scripts.
- Added v129 Linux service polish: systemd units, logrotate, default config, service install/uninstall, install verification.
- Added v130 long-soak and recovery matrix scripts.
- Added v131 stable release-candidate gate and packaging scripts.
- Cleaned top-level docs into a current release-focused set and archived older milestone notes.

# 1.5.6-v126-final-regression-release-candidate

- Added a dedicated transaction/index visibility regression gate covering commit, rollback, update, delete, reopen, checkpoint, and recovery visibility behavior.
- Added a legacy name scan release gate to prevent old pre-Prism naming from returning to source/docs/scripts/reports.
- Added v126 final regression release gate combining unit tests, conformance, performance foundation, transaction visibility gate, and legacy-name scan.
- Updated package version to final regression release candidate.

# 1.5.5-v125-transaction-visibility-correctness

- Fixed committed transaction visibility in the current database handle by flushing WAL commit events and tracking runtime committed transaction ids.
- Hydrated runtime committed transaction ids during database open.
- Fixed stale persisted index lookup behavior by invalidating index block-cache metadata after append paths.
- Added `docs/TRANSACTION-VISIBILITY-CORRECTNESS-v125.md`.
- Rebuilt and reran unit, conformance, performance foundation, and MySQL target validation.

# 1.5.5-v125-transaction-visibility-correctness

- Fixed committed transaction visibility after commit in throughput durability mode by preserving committed transaction ids in memory and flushing transaction commit records.
- Fixed persisted committed insert visibility across reopen by hydrating committed transaction ids during database open.
- Fixed stale index sidecar/cache reuse after same-tick index appends by advancing index log timestamps and invalidating index block cache metadata.
- Added WAL flush API used by transaction commit to make committed rows visible to newly opened database handles.
- Restored full `prismdb_tests` runtime correctness pass.

# Changelog

## 1.5.4-v124-github-ready-prism-cleanup

- Finished repository cleanup for GitHub publication.
- Removed legacy pre-Prism naming from source, docs, scripts, examples, reports, and package manifests.
- Renamed the internal C++ namespace to `prism` and the build source-list variable to `PRISM_SOURCES`.
- Updated Prism storage/index magic labels to `PRISMTB3`, `PRISMIX1`, and `PRISMIB2`.
- Added GitHub-ready repository files: `.gitignore`, license, contribution guide, issue templates, pull-request template, and CI workflow.
- Added cross-platform install/package CMake rules.
- Rebuilt and validated tests, conformance, and performance benchmark after cleanup.

## v71 - Mutable primary-key live map

- Added an in-memory mutable primary-key live-head map for point SELECT/UPDATE/DELETE fast paths.
- Primary-key fast paths now try direct live row-id lookup before falling back to stale index-chain resolution.
- Insert, primary-key update, and primary-key delete paths update the live-head map directly.
- Generic batch update/delete invalidates affected table live maps to preserve correctness.
- Extended primary-key fast-path status with live-map entries, hit/miss, rebuild, and invalidation counters.
- Added v71 performance documentation and report artifacts.


## v70 - Live-version primary-key resolver

- Added `TableFile::read_latest_live_with_ids_committed` to resolve the newest committed live row from stale index candidate chains.
- Updated primary-key select/update/delete fast paths to use the live-version resolver instead of blindly reading the first indexed row id.
- Improved correctness after repeated primary-key updates where old index entries remain in append-only index logs.
- Updated primary-key fast-path status to report live-version candidate resolution and stale-index-chain skipping.
- Generated v70 performance report and documentation.


## v69 - Primary-key write fast path

- Added dedicated primary-key equality update/delete fast paths.
- Added explicit `Database::update_primary_key_equal_fast` and `Database::erase_primary_key_equal_fast` APIs.
- Updated the normal update/delete path to dispatch primary-key equality predicates into the fast path.
- Added benchmark cases for direct primary-key update and delete hot paths.
- Updated hotpath status and performance documentation.

# v1.1.0-v68 - Batched Write Hot Path

- Added `TableFile::tombstone_many_tx` to avoid per-row tombstone/meta file opens on deletes and updates.
- Reworked update execution to batch WAL append, tombstones, table appends, and index appends after validation.
- Reworked delete execution to batch tombstone writes and audit/WAL status events.
- Expanded the performance foundation benchmark with `update_range_batch` and `delete_range_batch`.
- Updated hot-path status output to expose v68 write batching state.

# v67 - Performance Runtime + WAL Writer Foundation

- Added persistent WAL append stream foundation.
- Added persistent commit metadata stream foundation.
- Added WAL runtime counters for stream opens/reuse and commit metadata writes.
- Added point-read payload cache counters to the table runtime cache.
- Updated the performance benchmark with a real WAL append throughput case.
- Added v67 performance/runtime documentation and validation report.


## v66 - Real Performance + MySQL Engine Bridge

- Linked `prismdb-mysql` against the real PrismDB engine sources.
- Added per-connection MySQL `EngineSession` using `prism::Database` and `prism::Executor`.
- Routed non-metadata `COM_QUERY` SQL and prepared execution through the PrismDB parser/executor bridge.
- Added MySQL engine bridge gate scripts.
- Added v66 performance reports separating measured cases from model-only hooks.
- Added `docs/REAL-PERFORMANCE-MYSQL-BRIDGE-v66.md`.

# v65 - Cache and MySQL Fast Result Path

- Added prepared statement cache utilities with schema-version guarded lookup.
- Added plan-cache and prepared-cache benchmark cases.
- Added MySQL fast text-result encoder helper.
- Routed MySQL protocol query/result responses through the fast encoder.
- Updated performance gate/report naming to v65.

# v64 - Primary-Key Fast Path

- Added direct primary-key point lookup API and table single-row fetch helper.
- Split performance benchmark into generic indexed lookup and fast primary-key lookup cases.
- Added plan-cache helpers for primary-key fast-path entries.
- Added v64 performance fast-path documentation and reports.


## v63 - Performance Foundation

- Added `prismdb_perf_foundation` benchmark target.
- Added performance gate scripts for Linux/Windows.
- Added reusable performance report helpers.
- Added plan-cache foundation utilities.
- Added WAL group-commit policy hooks.
- Added higher-performance-than-MySQL engineering plan and v63 performance docs.

# v61 - MySQL Completion Pass

## v62 - MySQL Production Candidate

- Added external MySQL client matrix tooling.
- Added strict MySQL compatibility scoring and category reporting.
- Added MySQL migration import/export gate.
- Added MySQL production gate wrappers for Linux and Windows.
- Added `data/config/mysql.toml` production config template.
- Added v62 MySQL protocol source smoke.
- Expanded MySQL session/metadata compatibility markers.
- Added SQLSTATE-capable MySQL error packet helper.


- Expanded MySQL protocol compatibility commands and metadata coverage.
- Added `information_schema` compatibility responses.
- Added more MySQL scalar/session query compatibility.
- Hardened import/export MySQL dump handling and binlog event scaffolding.
- Added v61 MySQL completion gate and reports.

# v60 MySQL Sync, Binlog, and Type Compatibility

- Added MySQL binlog follower v1 scaffolding with checkpoint init/advance/status commands and row-event decode summaries.
- Expanded MySQL protocol compatibility with more metadata/status commands, session variable queries, COM_STATISTICS, COM_RESET_CONNECTION, and safer DDL/DML compatibility acknowledgements.
- Hardened MySQL SQL normalization for comments, backtick identifiers, INSERT IGNORE, LIMIT offset,count, and common MySQL migration syntax.
- Expanded MySQL type compatibility v2 with parameterized integer/text/blob/date/decimal/json mapping helpers.
- Added MySQL integration gate v60, client compatibility v60, production packaging scripts, docs, and reports.

# v59 MySQL Protocol v2 and Migration Wizard

- Added MySQL protocol v2 support markers: auth response parsing, database selection, `COM_INIT_DB`, `COM_FIELD_LIST`, and prepared statement lifecycle skeleton.
- Expanded MySQL metadata compatibility commands including `SHOW COLUMNS`, `SHOW INDEX`, `SHOW CREATE TABLE`, `SHOW VARIABLES`, `SHOW STATUS`, `SELECT DATABASE()`, and `SELECT VERSION()`.
- Expanded `prismdb-mysql-tool` import/export options for database/table filters, schema/data-only modes, batch size, and SQL/CSV/JSON output formats.
- Added raw-socket MySQL client compatibility smoke asset.
- Added WebAdmin MySQL migration wizard scaffold.
- Updated MySQL integration gate and docs for v59.

# v58 MySQL Integration

- Added MySQL import/export utility target.
- Added MySQL sync bridge readiness target.
- Added binlog checkpoint foundation.
- Added WebAdmin MySQL integration status endpoint.
- Added MySQL integration gate scripts and reports.

# v57 - MySQL Integration Phases 1-5

- Added `prismdb-mysql` compatibility server target.
- Added MySQL handshake, OK/error/resultset packet helpers.
- Added `COM_PING`, `COM_QUIT`, and initial `COM_QUERY` path.
- Added MySQL SHOW/DESCRIBE compatibility subset.
- Added MySQL type mapping docs and smoke-test gate.


## v56 - Replication and Observability Production Gate

- Added `replication-readiness-gate` scripts.
- Added `observability-release-gate` scripts.
- Extended `production-gate` to include replication and observability checks.
- Added `docs/PRODUCTION-READINESS-v56.md`.
- Updated `VERSION` to `1.1.0-v56-replication-observability-gate`.

# v55 Production Hardening

- Added WebAdmin auth-required-by-default startup behavior.
- Added explicit `PRISMDB_WEBADMIN_ALLOW_NO_AUTH=1` local development bypass.
- Added WebAdmin security gate scripts.
- Added backup/recovery readiness gate scripts.
- Expanded production gate to include SQL compatibility, WebAdmin security, and backup/recovery readiness.
- Added v55 production hardening docs and generated reports.

# v54 Production Gate

- Added production-readiness gate scripts for Linux, Windows, and Python.
- Added `prismdb_production_transactions` C++ test target.
- Wired crash, conformance, transaction, source-audit, source-size, and MySQL compatibility checks into one gate.
- Added v54 production gate documentation and reports.

# Changelog

## v53 - Standard Project Layout

- Reorganized PrismDB into the requested C++ project root layout.
- Added `bin/`, `build/`, `cmake/`, `data/`, `external/`, `include/PrismDB/`, `src/`, and `tests/`.
- Moved project headers into `include/PrismDB/` and kept implementation files in `src/`.
- Moved WebAdmin assets into `data/webadmin/`.
- Moved scripts under `cmake/scripts/` and benchmark sources under `tests/benches/`.
- Updated CMake include paths and benchmark source paths.

## v52 - MySQL Scalar Compatibility

- Added MySQL-style scalar expression functions for strings: LOWER/LCASE, UPPER/UCASE, LENGTH/CHAR_LENGTH, CONCAT, CONCAT_WS, SUBSTRING/SUBSTR.
- Added numeric scalar functions: ABS, ROUND, CEIL/CEILING, FLOOR.
- Added date/time convenience scalar functions: NOW, CURRENT_TIMESTAMP, CURDATE/CURRENT_DATE, CURTIME/CURRENT_TIME.
- Expanded CAST type aliases for CHAR/VARCHAR/SIGNED/UNSIGNED/REAL/DATE/TIME/DATETIME/TIMESTAMP compatibility.
- Bumped MySQL compatibility suite to v52 with runnable string/numeric/date scalar cases.
- Added docs/MYSQL-SCALAR-COMPAT-v52.md and regenerated v52 compatibility reports.


## v51 - MySQL Compatibility Runner Hardening

- Added expected-result metadata to the MySQL compatibility suite.
- Expanded compatibility coverage into runnable, blocked, and planned case classes.
- Added report outputs for JSON, Markdown, text, and JUnit-style XML.
- Added WebAdmin compatibility suite detail rendering.
- Added `docs/MYSQL-COMPAT-RUNNER-v51.md`.
- Added v51 validation report.

# v50 - MySQL Compatibility Suite

- Added `scripts/mysql-compat-suite.py` with scored MySQL-style compatibility cases.
- Added shell and Windows wrappers for the compatibility suite.
- Added `examples/mysql-compat-suite-v50.sql` as a SQL corpus/roadmap.
- Added `reports/mysql-compat-suite-v50.txt` and `.json`.
- Added WebAdmin endpoint `/api/webadmin/mysql-compat-suite`.
- Added `docs/MYSQL-COMPAT-SUITE-v50.md`.
- Updated VERSION to `1.1.0-v50-mysql-compat-suite`.

## v49 - MySQL Readiness Tracker

- Added WebAdmin MySQL Gap tab with honest MySQL-style product-readiness scoring.
- Added `/api/webadmin/mysql-compat` endpoint.
- Added `docs/MYSQL-READINESS-v49.md`.
- Added `scripts/mysql-readiness.py`, `.sh`, and `.bat` wrappers.
- Updated the package version to `1.1.0-v49-mysql-readiness`.


## v48 - WebAdmin Workbench / Schema / Events

- Added SQL Workbench v2 controls for saved queries, favorites, CSV export, and JSON export.
- Added local saved-query browser backed by browser localStorage.
- Added visual Schema Designer table builder with generated SQL preview and create-from-preview flow.
- Added Events v2 controls for severity filtering, JSON copy/export, and optional live refresh.
- Added `docs/WEBADMIN-WORKBENCH-SCHEMA-EVENTS-v48.md`.
- Added `scripts/smoke-webadmin-v48.py`.
- Verified WebAdmin JavaScript syntax and required UI/API markers through the v48 smoke script.


## v47 - WebAdmin Schema, Config, and Events

- Added Schema Designer tab for guarded column/table schema actions.
- Added effective config and config validation endpoints/UI.
- Added backend Events tab and event feed endpoint.
- Added WebAdmin v47 smoke script.
- Verified `prismdb-webadmin` build, JS syntax, smoke script, and live health/config/events/UI endpoints.


## 1.1.0-v46-webadmin-backup-index-admin

- Added WebAdmin Backup tab with full backup, incremental backup, verify, restore dry-run, and restore plan actions.
- Added WebAdmin Indexes tab with index status, create-index, and drop-index actions.
- Added WebAdmin Admin tab with session/auth visibility and logout.
- Added `/api/webadmin/session`, backup/restore admin endpoints, and index admin endpoints.
- Kept destructive restore execution out of the browser UI; restore actions are plan/dry-run only.

## v45 - WebAdmin Management + Operations Console

- Added WebAdmin management API routes for create-table, drop-table guard, import SQL, export SQL, explain, explain analyze, and operations status.
- Added Manage tab to `webadmin/index.html` for table creation, guarded table drop, SQL import, and SQL export.
- Added SQL Workbench result-table rendering above raw JSON output.
- Added local query-history persistence.
- Added operations dashboard cards for WAL, Backup/PITR, Replication, and Release Gate status.
- Added `docs/WEBADMIN-MANAGEMENT-OPS-v45.md`.
- Verified `prismdb-webadmin` builds successfully and health/ops/create-table/export endpoints respond locally.


## v44 - WebAdmin Live API + Auth

- Added optional WebAdmin admin-token enforcement through `PRISMDB_WEBADMIN_TOKEN`.
- Added `/api/webadmin/login` token validation route.
- Added frontend token storage and token-aware API requests.
- Added backend row filter/sort/page support for WebAdmin browsing.
- Added WebAdmin live/auth documentation.
- Verified `prismdb-webadmin` builds and authenticated/unauthenticated API behavior works.


## v43 - WebAdmin integration

- Renamed the uploaded workstation HTML template to PrismDB WebAdmin.
- Added root-level `webadmin/index.html`.
- Added a local loopback HTTP server target: `prismdb-webadmin`.
- Added initial `/api/webadmin` JSON endpoints for health, databases, tables, schema, rows, query execution, and metrics.
- Added WebAdmin integration plan and start scripts.

# Changelog

## 1.1.0-v42-final-verify

- Added final v42 verification document.
- Updated release-candidate validation to emit v42 reports.
- Fixed release report timestamp generation to use timezone-aware UTC.
- Preserved source audit and source-size gates for final packaging.
- Recorded build verification status honestly for constrained tool windows.

# v41 Release Candidate Packaging

- Added final release-candidate validation scripts for Linux and Windows.
- Added `docs/RELEASE-CANDIDATE-v41.md` with final package gates and validation checklist.
- Added generated release-candidate report outputs under `reports/`.
- Updated README and VERSION for `1.1.0-v41-release-candidate`.
- Kept the source-size gate active with the documented legacy `database.cpp` waiver.

# v40 Source Cleanup and Repo Polish

- Split `src/core/database_ops.cpp` into focused status, runtime/cache, and admin/ops translation units.
- Updated CMake source registration for the new core operation files.
- Tightened the source-size gate by removing the temporary `database_ops.cpp` waiver.
- Added a documentation index and repository cleanup plan for reducing old versioned docs/scripts.
- Updated README usage flow for the current PrismDB package.


## v39 - source split gate

- Split backup internals out of `src/admin/backup.cpp`.
- Split executor helpers out of `src/query/executor.cpp`.
- Split index store internals out of `src/index/store.cpp`.
- Added source-size release gate scripts for Python, shell, and batch.
- Added v39 source split documentation and generated source-size report.

# v38 Parser Source Split

- Split parser command dispatch into `src/query/parser_commands.cpp`.
- Split DDL/column parsing into `src/query/parser_ddl.cpp`.
- Kept `src/query/parser.cpp` as a tiny parser helper facade.
- Added parser split documentation and source audit report.
- Verified Linux `prismdb` and `prismdb-admin` builds plus init/health smoke test.

# v37 Source Split Cleanup

- Split late-stage operations/status wrappers out of `src/core/database.cpp` into `src/core/database_ops.cpp`.
- Reduced `database.cpp` by roughly 1,000 lines without changing the public `Database` facade.
- Updated CMake source list so all binaries share the new translation unit.
- Added a concrete large-file split plan with target modules and safe acceptance gates.

# Changelog

## v36 - Source Cleanup and Large File Plan

- Deduplicated repeated CMake target settings through `prismdb_apply_common_settings()`.
- Added `scripts/source-audit.py` plus `.sh` and `.bat` wrappers for repeatable large-file reporting.
- Added `docs/SOURCE-CLEANUP-LARGE-FILES-v36.md` with current source-size audit and the large-file split plan.
- Established warning and hard-split thresholds for source files.

## v35 - Ops validation and aggregate hardening

- Added `prismdb-admin ops-check` for operator preflight checks.
- Added `prismdb-admin release-report` for combined release diagnostics.
- Hardened vectorized aggregate accounting with null and non-numeric counters plus safe average support.
- Added `docs/OPS-VALIDATION-v35.md` and `examples/ops-validation-v35.aql`.

# v34 - Engine/Ops Release Pass

- Added vectorized projection and numeric aggregate helper APIs.
- Added projection/aggregate counters to vectorized scan stats.
- Added admin aliases: `status`, `doctor`, and `release-gate`.
- Added `docs/ENGINE-OPS-RELEASE-v34.md` and `examples/engine-ops-release-v34.aql`.

# v33 - Major Completion Batch

- Completed the next six PrismDB major update areas after v32.
- Added stronger window execution for ROW_NUMBER, RANK, DENSE_RANK, LAG, and LEAD.
- Added one-column PARTITION BY / ORDER BY window clause handling from projection expressions.
- Added schema rebuild journal entries for ALTER TABLE rename/drop/modify/change column operations.
- Added deadlock diagnostics fields to transaction status.
- Added parallel query foundation markers to planner/vector status.
- Upgraded replication status to v1.1-v33 with snapshot shipping/read-replica reporting.
- Hardened backup PITR status with manifest, timeline, and corruption validation reporting.
- Added docs/MAJOR-UPDATES-v33.md and examples/major-updates-v33.aql.


## v32 - optimizer join direction, covering recognition, and pushdown diagnostics

- Added reordered indexed nested-loop join path for inner joins when the left-side index is the best access path.
- Added join planner diagnostics: build side, probe side, estimated cost, chosen reason, and reordered flag.
- Added covering-index and predicate-pushdown fields to select plans.
- Added `docs/OPTIMIZER-JOIN-v32.md` and `examples/sql-optimizer-join-v32.aql`.


## v31 - Optimizer Stats + EXPLAIN Polish

- Promoted `ANALYZE` stats from diagnostic files into planner row-estimate input.
- Added `optimizer_stats_available()` and `optimizer_stats_summary()` helpers.
- Updated `EXPLAIN` and `EXPLAIN ANALYZE` with stats visibility, stats summaries, full alternatives, and v31 planner metadata.
- Updated `planner status;` to advertise the stats-aware costed select phase.
- Added `docs/OPTIMIZER-STATS-EXPLAIN-v31.md` and `examples/sql-optimizer-stats-v31.aql`.

# v30 - SQL set operations, window foundation, optimizer/concurrency plan

- Added SQL set operation execution for `UNION`, `UNION ALL`, `INTERSECT`, and `EXCEPT`.
- Added set-operation AST wiring and parser support for SQL `SELECT ... FROM ...` branches.
- Added projection-level ranking foundation for `ROW_NUMBER()`, `RANK()`, and `DENSE_RANK()`.
- Documented the completed ALTER TABLE surface and remaining rollback-safe schema rewrite work.
- Documented Optimizer v1 and concurrency hardening milestones for the following implementation passes.
- Added `examples/sql-set-window-v30.aql`.
- Added `docs/SQL-SET-WINDOW-OPTIMIZER-CONCURRENCY-v30.md`.
- Validation: Linux `prismdb` target built successfully; set-operation/window smoke test passed.


## v29 - SQL CASE projection expressions

- Added searched `CASE WHEN ... THEN ... ELSE ... END` support in SQL projection execution.
- Added simple predicate evaluation for CASE branches, including equality, inequality, range comparisons, and null checks.
- Added `examples/sql-case-v29.aql`.
- Added `docs/SQL-CASE-EXPRESSIONS-v29.md`.
- Verified Linux `prismdb` target build and CASE projection smoke test.

# v28 - SQL Projection Expressions

- Added SQL projection expression parsing for `SELECT ... FROM ...`.
- Added scalar projection execution for `COALESCE`, `IFNULL`, `NULLIF`, and `CAST`.
- Added projection aliases for expression columns.
- Added `docs/SQL-EXPRESSIONS-v28.md` and `examples/v028-sql-expressions.aql`.
- Verified Linux `prismdb` target builds and expression smoke test passes.

# v27 - SQL ALTER MODIFY/CHANGE

- Added parser and AST support for `ALTER TABLE ... MODIFY [COLUMN] ...`.
- Added parser and AST support for `ALTER TABLE ... CHANGE [COLUMN] old_name new_definition`.
- Added catalog mutation paths for metadata-only modify/change operations.
- Added database-level validation for NOT NULL and UNIQUE/PRIMARY upgrades before catalog commit.
- Added WAL/audit events and index rebuild hooks for affected column modifier changes.
- Added documentation and example coverage for the new SQL column-evolution path.
- Verified targeted Linux build of the `prismdb` executable and a smoke test covering modify + change + select.

## v26 - Completion Plan and Release Roadmap

- Added `docs/COMPLETION-PLAN-v26.md` with the concrete PrismDB completion roadmap from v26 through v33.
- Defined milestone gates for SQL completion, optimizer costing, parallel/vectorized execution, concurrency hardening, replication/failover, recovery stress, server/admin polish, and the 1.2 release gate.
- Added acceptance criteria and exact module touch-points for each completion phase.

## v25 - Selectable SQL Views + Dependency Status

- Added read-only SQL view select execution.
- Added view dependency/invalidation status reporting.
- Added plan-cache view-dependency invalidation reporting.
- Expanded SQL compatibility tests for selectable views.


## SQL hardening v24

- Added read-only runtime view definitions: `CREATE VIEW`, `DROP VIEW`, and `view status`.
- Added SQL error class status surface.
- Added plan cache status for prepared SELECT/INSERT/UPDATE/DELETE plans.
- Added optimizer statistics status.
- Added SQL full gate summary command.
- Expanded `prismdb_sql_compat` coverage for updates 6-10.


## SQL hardening v22
- Added `ALTER TABLE ... DROP FOREIGN KEY`.
- Added test coverage for `ON DELETE SET NULL`.
- Added FK metadata cleanup with WAL/audit records.


## SQL hardening v21
- Added explicit foreign-key parent delete action metadata.
- Added `ON DELETE RESTRICT` and `ON DELETE CASCADE` parsing/execution.
- Persisted foreign-key action strings in catalog metadata.
- Added SQL compatibility tests for cascading parent deletes.

## SQL hardening v20

- Added `ALTER TABLE ... ADD FOREIGN KEY (...) REFERENCES ...(...)`.
- Added catalog persistence for foreign-key metadata.
- Added insert/update validation against referenced parent rows.
- Added parent delete protection while child rows reference the parent.
- Expanded `prismdb_sql_compat` coverage for foreign-key success and failure paths.

## v1.1-rc19
- Added SQL `DROP INDEX name ON table` and `DROP INDEX name ON table (column)`.
- Added catalog cleanup for indexed/unique metadata when indexes are dropped.
- Rebuilt remaining index sidecars after index removal.
- Added WAL/audit records for index drops.
- Expanded SQL compatibility tests for dropping unique and regular indexes.

## v1.1-rc18
- Added SQL `CREATE UNIQUE INDEX name ON table (column)` with duplicate validation and insert/update enforcement.
- Expanded SQL compatibility tests for unique-index behavior.


## SQL hardening v17
- Added SQL `NOT NULL` column constraints.
- Persisted `notnull` column metadata in the catalog.
- Enforced NOT NULL on insert/update paths.
- Added `ALTER TABLE ... ADD COLUMN ... NOT NULL DEFAULT ...` coverage.
- Expanded SQL compatibility tests.

# Changelog

## v1.1-rc23
- Added CHECK constraints with enforcement.
- Added default function parsing for now()/uuid().
- Added SQL START TRANSACTION/SAVEPOINT/ROLLBACK TO SAVEPOINT.
- Added explicit INNER/LEFT JOIN parsing and left join execution.
- Added SQL hardening docs/examples and tests.

## v16 - SQL default-column hardening
- Added `ALTER TABLE ... ADD COLUMN ... DEFAULT <literal>` parsing.
- Added catalog persistence for column default values.
- Existing rows decode new columns using stored defaults.
- SQL inserts that omit defaulted columns now apply the default.

## SQL hardening v15
- Added `ALTER TABLE ... DROP COLUMN ...` for safe tail-column schema evolution.
- Added catalog/schema-version handling for dropped columns.
- Added WAL/audit records for dropped columns.
- Expanded SQL compatibility tests for dropped-column selection and old-name rejection.


## SQL Hardening v14
- Added `ALTER TABLE ... RENAME COLUMN old TO new` SQL compatibility support.
- Added catalog schema-version bump and index rebuild support for renamed indexed columns.
- Expanded SQL compatibility tests for renamed-column selection and stale-name rejection.

## SQL hardening v13
- Added SQL `ALTER TABLE ... ADD COLUMN ...`.
- Existing row decode now tolerates schema growth with type defaults.
- Expanded SQL compatibility tests for schema evolution.

## SQL hardening v11
- Added SQL `CREATE INDEX name ON table (column)` parsing and execution.
- Added catalog-side index metadata mutation and index sidecar rebuilds for committed rows.
- Added WAL/audit records for index creation.
- Expanded aggregate SQL coverage for `SUM`, `AVG`, `MIN`, and `MAX` with `GROUP BY`.
- Expanded `prismdb_sql_compat` test coverage for create-index and aggregate functions.

## SQL hardening v10
- Added prepared INSERT, UPDATE, and DELETE with `?` placeholders.
- Added prepared CRUD argument substitution and execution messages.
- Expanded `prismdb_sql_compat` coverage for prepared SQL writes.

## SQL hardening v9
- Added parameterized prepared SELECT execution with `?` placeholders.
- Added `EXECUTE name(value, ...)` argument parsing.
- Added prepared parameter substitution before execution while keeping the cached bound plan.
- Expanded `prismdb_sql_compat` test coverage for prepared parameters.


## SQL hardening v8
- Added aggregate `WHERE` filtering for SQL aggregate statements.
- Added grouped aggregate `HAVING` filters for expressions like `HAVING count(*) > 1`.
- Added SQL compatibility tests for filtered grouped analytics.
- Removed an unused aggregate formatting helper to keep warning output clean.


## SQL hardening v7
- Added SQL `LIKE` wildcard predicates with `%` and `_`.
- Added SQL `DISTINCT` for projected result sets.
- Added SQL `LIMIT ... OFFSET ...`.
- Added SQL `IS NULL` and `IS NOT NULL` predicate parsing/execution.
- Expanded `prismdb_sql_compat` coverage for LIKE/DISTINCT/OFFSET/NULL predicates.


## SQL Hardening v6
- Added SQL `OR` predicate groups.
- Added SQL `IN (...)` predicates.
- Added SQL `BETWEEN ... AND ...` predicates.
- Added SQL compatibility tests for OR/IN/BETWEEN.
- Avoided index shortcuts for complex SQL predicates that require row-level evaluation.

# Changelog

## v16 - SQL default-column hardening
- Added `ALTER TABLE ... ADD COLUMN ... DEFAULT <literal>` parsing.
- Added catalog persistence for column default values.
- Existing rows decode new columns using stored defaults.
- SQL inserts that omit defaulted columns now apply the default.

## v1.1-rc2
- Hardened SQL compatibility with MySQL-style `CREATE TABLE (...)` parsing.
- Added single-quoted SQL strings and `<>` not-equal support.
- Added projection aliases, table aliases, and qualified join columns such as `u.id = o.user_id`.
- Expanded SQL compatibility tests for aliases, qualified joins, single quotes, and parenthesized table definitions.

## v1.1.0-rc2 - SQL Hardening v3

- Added SQL projection lists for `SELECT id, name FROM ...`.
- Added SQL single-equals support for `WHERE` and `JOIN ... ON`.
- Added binder validation for projected columns.
- Expanded SQL compatibility tests.

## SQL hardening pass

- Added SQL prepared-statement coverage through `PREPARE ... AS SELECT ...` and `EXECUTE ...`.
- Added SQL join syntax routing to the existing `JoinEngine`.
- Added SQL grouped aggregate syntax routing to the existing `AggregateEngine`.
- Expanded `prismdb_sql_compat` to cover CRUD, prepare/execute, join, and group-by execution.

## SQL hardening v5
- Added chained SQL `AND` predicate support for SELECT filters.
- Added SQL planner/explain aggregate coverage tests.

## v1.1-rc1
- Added SQL compatibility parsing for SELECT/INSERT/UPDATE/DELETE/CREATE TABLE.
- Kept the native AQL syntax intact.

## v1.0.0 - Observability, Auth Enforcement, and Transaction Stress Hardening

### Added

- Added `database status;` for root, table, row, file, integrity, WAL, audit, and auth readiness visibility.
- Added `storage stats;` for live rows, row versions, dead versions, tombstones, table/index/WAL/cache/maintenance bytes, and compaction recommendation.
- Added `wal stats;` for WAL records, bytes, append/flush counters, LSNs, segment counters, and transaction summary.
- Added `query stats;` for metrics snapshot, query categories, latency summary pointers, last scan stats, and planner status.
- Added `backup stats;` for backup directory footprint, WAL archive footprint, restore operation footprint, chain catalog presence, and restore journal presence.
- Added `health check;` for a consolidated ready verdict across WAL, audit, integrity, auth mode, active transactions, and interrupted commit intents.
- Added `auth enforcement status;` for bootstrap/enforced mode, current user/role, admin-required command groups, table permission actions, permission rule count, server auth default policy, and safe default.
- Added `transaction stress status;` and `transaction stress run <iterations>;` for bounded transaction begin/commit/rollback stress validation.
- Added admin CLI commands: `database-status`, `storage-stats`, `wal-stats`, `query-stats`, `backup-stats`, `health-check`, `auth-enforcement`, `tx-stress-status`, and `tx-stress-run`.
- Added `docs/QUERY-ENGINE-v1.0.0.md` and `examples/v100-query-status.aql`.

### Changed

- Updated release metadata and shell/admin banners to v1.0.0.
- Updated auth/security status version labels to v1.0.0.
- `readonly` is now treated as a built-in select-only role by the access manager.
- Release report and release gate now include rc4 observability/auth/transaction hardening signals.

### Validation

- Built runtime, admin CLI, server, test, conformance, fuzz, crash, soak, bench, and bench-report targets.
- Passed `prismdb_tests`.
- Passed `prismdb_conformance`.
- Passed CTest: 5/5 tests, 0 failed.

## v0.99.0 - Server Protocol Hardening

- Added protocol v2 metadata and validation.
- Added JSON result payload support.
- Added server status, protocol, and health commands.
