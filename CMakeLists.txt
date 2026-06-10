cmake_minimum_required(VERSION 3.20)
project(PrismDB VERSION 1.6.0 LANGUAGES CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PRISMDB_BUILD_MYSQL "Build MySQL-compatible server and tools" ON)
option(PRISMDB_BUILD_TESTS "Build PrismDB test executables" ON)
option(PRISMDB_BUILD_BENCHMARKS "Build PrismDB benchmark executables" ON)

# Keep final executables in the standard root-level bin/ directory.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  string(TOUPPER ${config} config_upper)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${config_upper} ${CMAKE_SOURCE_DIR}/bin)
endforeach()

# Compile the AVX2 kernel in its own translation unit so runtime dispatch can
# safely choose it only on machines that support AVX2.
if(MSVC)
  set_source_files_properties(src/query/vectorized_avx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set_source_files_properties(src/query/vectorized_avx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2")
endif()

set(PRISMDB_ENGINE_SOURCES
  src/cli/shell.cpp
  src/core/database.cpp
  src/core/database_ops.cpp
  src/core/database_ops_runtime.cpp
  src/core/database_ops_admin.cpp
  src/index/lsm.cpp
  src/index/store.cpp
  src/index/store_internal.cpp
  src/query/lexer.cpp
  src/query/parser.cpp
  src/query/parser_commands.cpp
  src/query/parser_ddl.cpp
  src/query/parser_sql.cpp
  src/query/executor.cpp
  src/query/executor_helpers.cpp
  src/query/planner.cpp
  src/query/binder.cpp
  src/query/vectorized.cpp
  src/query/vectorized_avx2.cpp
  src/query/simd.cpp
  src/query/scan_engine.cpp
  src/query/join_engine.cpp
  src/query/aggregate_engine.cpp
  src/schema/catalog.cpp
  src/record/codec.cpp
  src/storage/table.cpp
  src/storage/wal.cpp
  src/storage/tier.cpp
  src/storage/io.cpp
  src/security/audit.cpp
  src/security/keyring.cpp
  src/security/crypto.cpp
  src/security/auth.cpp
  src/security/access.cpp
  src/runtime/error.cpp
  src/runtime/hash.cpp
  src/runtime/tile.cpp
  src/runtime/write_pipeline.cpp
  src/runtime/workers.cpp
  src/runtime/session.cpp
  src/runtime/metrics.cpp
  src/runtime/format.cpp
  src/runtime/benchmark_history.cpp
  src/runtime/tuner.cpp
  src/runtime/cache_manager.cpp
  src/runtime/mvcc.cpp
  src/runtime/asm.cpp
  src/runtime/hardening.cpp
  src/runtime/soak.cpp
  src/runtime/replication.cpp
  src/runtime/performance.cpp
  src/runtime/plan_cache.cpp
  src/runtime/wal_group_commit.cpp
  src/cache/store.cpp
  src/admin/migration.cpp
  src/admin/backup.cpp
  src/admin/backup_internal.cpp
  src/admin/integrity.cpp
  src/admin/transfer.cpp
  src/server/protocol.cpp
  src/server/result_codec.cpp
  src/webadmin/http.cpp)

set(PRISMDB_MYSQL_SOURCES
  src/mysql/protocol.cpp
  src/mysql/compat.cpp
  src/mysql/server.cpp
  src/mysql/import_export.cpp
  src/mysql/bridge.cpp
  src/mysql/binlog.cpp)

function(prismdb_apply_common_settings target_name)
  target_include_directories(${target_name}
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/include/PrismDB
      ${CMAKE_CURRENT_SOURCE_DIR}/src)
  if(MSVC)
    target_compile_options(${target_name} PRIVATE /W4 /permissive-)
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic -Wno-maybe-uninitialized)
  else()
    target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

function(prismdb_add_app target_name)
  add_executable(${target_name} ${ARGN})
  prismdb_apply_common_settings(${target_name})
  target_link_libraries(${target_name} PRIVATE prismdb_engine)
endfunction()

function(prismdb_add_test target_name source_file)
  add_executable(${target_name} ${source_file})
  prismdb_apply_common_settings(${target_name})
  target_link_libraries(${target_name} PRIVATE prismdb_engine)
endfunction()

add_library(prismdb_engine STATIC ${PRISMDB_ENGINE_SOURCES})
prismdb_apply_common_settings(prismdb_engine)
target_include_directories(prismdb_engine
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/PrismDB>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/PrismDB>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(prismdb_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(PRISMDB_BUILD_MYSQL)
  add_library(prismdb_mysql STATIC ${PRISMDB_MYSQL_SOURCES})
  prismdb_apply_common_settings(prismdb_mysql)
  target_link_libraries(prismdb_mysql PUBLIC prismdb_engine)
  if(WIN32)
    target_link_libraries(prismdb_mysql PUBLIC ws2_32)
  endif()

  add_executable(prismdb-mysql src/app/mysql_main.cpp)
  prismdb_apply_common_settings(prismdb-mysql)
  target_link_libraries(prismdb-mysql PRIVATE prismdb_mysql)

  add_executable(prismdb-mysql-tool src/app/mysql_tool_main.cpp)
  prismdb_apply_common_settings(prismdb-mysql-tool)
  target_link_libraries(prismdb-mysql-tool PRIVATE prismdb_mysql)

  add_executable(prismdb-mysql-bridge src/app/mysql_bridge_main.cpp)
  prismdb_apply_common_settings(prismdb-mysql-bridge)
  target_link_libraries(prismdb-mysql-bridge PRIVATE prismdb_mysql)
endif()

prismdb_add_app(prismdb src/app/main.cpp)
prismdb_add_app(prismdb-admin src/app/admin_main.cpp)
prismdb_add_app(prismdb-webadmin src/app/webadmin_main.cpp)
if(WIN32)
  target_link_libraries(prismdb-webadmin PRIVATE ws2_32)
endif()

add_executable(prismdb-server src/app/server_main.cpp src/server/tcp.cpp)
prismdb_apply_common_settings(prismdb-server)
target_link_libraries(prismdb-server PRIVATE prismdb_engine)
if(WIN32)
  target_link_libraries(prismdb-server PRIVATE ws2_32)
endif()

if(PRISMDB_BUILD_TESTS)
  enable_testing()

  prismdb_add_test(prismdb_tests tests/basic.cpp)
  prismdb_add_test(prismdb_conformance tests/conformance.cpp)
  prismdb_add_test(prismdb_fuzz tests/fuzz.cpp)
  prismdb_add_test(prismdb_crash tests/crash.cpp)
  prismdb_add_test(prismdb_soak tests/soak.cpp)
  prismdb_add_test(prismdb_production_transactions tests/production_transactions.cpp)

  add_custom_target(prismdb_test_suite
    DEPENDS
      prismdb_tests
      prismdb_conformance
      prismdb_fuzz
      prismdb_crash
      prismdb_soak
      prismdb_production_transactions)

  add_test(NAME prismdb_basic COMMAND prismdb_tests)
  add_test(NAME prismdb_conformance COMMAND prismdb_conformance)
  add_test(NAME prismdb_fuzz COMMAND prismdb_fuzz)
  add_test(NAME prismdb_crash COMMAND prismdb_crash)
  add_test(NAME prismdb_soak COMMAND prismdb_soak)
  add_test(NAME prismdb_production_transactions COMMAND prismdb_production_transactions)
endif()

if(PRISMDB_BUILD_BENCHMARKS)
  prismdb_add_test(prismdb_bench tests/benches/throughput.cpp)
  prismdb_add_test(prismdb_bench_report tests/benches/report.cpp)
  prismdb_add_test(prismdb_perf_foundation tests/benches/performance_foundation.cpp)
  if(TARGET prismdb_mysql)
    target_link_libraries(prismdb_perf_foundation PRIVATE prismdb_mysql)
  endif()

  add_custom_target(prismdb_benchmark_suite
    DEPENDS
      prismdb_bench
      prismdb_bench_report
      prismdb_perf_foundation)
endif()

set(PRISMDB_INSTALL_TARGETS
  prismdb prismdb-admin prismdb-server prismdb-webadmin)
if(TARGET prismdb-mysql)
  list(APPEND PRISMDB_INSTALL_TARGETS prismdb-mysql prismdb-mysql-tool prismdb-mysql-bridge)
endif()

install(TARGETS ${PRISMDB_INSTALL_TARGETS} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/PrismDB DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} OPTIONAL)
install(DIRECTORY docs/ DESTINATION ${CMAKE_INSTALL_DOCDIR} OPTIONAL)
install(DIRECTORY data/config/ DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/prismdb OPTIONAL)
install(DIRECTORY data/examples/ DESTINATION ${CMAKE_INSTALL_DOCDIR}/examples OPTIONAL)
install(FILES README.md LICENSE VERSION CHANGELOG.md DESTINATION ${CMAKE_INSTALL_DOCDIR})

set(CPACK_PACKAGE_NAME "PrismDB")
set(CPACK_PACKAGE_VENDOR "PrismDB")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "PrismDB database engine and MySQL-compatible server")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "PrismDB")
if(WIN32)
  set(CPACK_GENERATOR "ZIP;NSIS")
  set(CPACK_NSIS_DISPLAY_NAME "PrismDB")
  set(CPACK_NSIS_PACKAGE_NAME "PrismDB")
  set(CPACK_NSIS_MODIFY_PATH ON)
  set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
else()
  set(CPACK_GENERATOR "TGZ;ZIP")
endif()
include(CPack)
