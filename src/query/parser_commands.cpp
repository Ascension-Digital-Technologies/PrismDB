#include "query/parser.hpp"
#include "runtime/error.hpp"
namespace prism {
StatementPtr Parser::statement(){

  if(peek().text=="tuner"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<TunerStatusStmt>(); }
    if(peek().text=="enable"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); auto st=std::make_unique<TunerEnableStmt>(); st->enabled=true; return st; }
    if(peek().text=="disable"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); auto st=std::make_unique<TunerEnableStmt>(); st->enabled=false; return st; }
    if(peek().text=="profile"){ ++pos_; auto st=std::make_unique<TunerProfileStmt>(); if(peek().kind==TokenKind::Semicolon) throw Error("expected tuner profile name"); st->profile=peek().text; ++pos_; expect(TokenKind::Semicolon,"expected ;"); return st; }
    throw Error("expected tuner status/enable/disable/profile");
  }



  if(peek().text=="io"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<IoStatusStmt>(); }
  
  if(peek().text=="benchmark"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<IoBenchmarkStmt>(); }
    if(peek().text=="mode"){
      ++pos_;
      auto st=std::make_unique<IoModeStmt>();
      if(peek().kind==TokenKind::Semicolon) throw Error("expected io mode name");
      st->mode=peek().text; ++pos_;
      expect(TokenKind::Semicolon,"expected ;");
      return st;
    }
    throw Error("expected io status/mode/benchmark");
  }


  if(peek().text=="scan"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ScanStatusStmt>(); }
    throw Error("expected scan status");
  }

  if(peek().text=="asm"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AsmStatusStmt>(); }
    throw Error("expected asm status");
  }

  if(match(TokenKind::Index)){
    if(peek().text=="advisor"){
      ++pos_;
      auto st=std::make_unique<IndexAdvisorStmt>();
      if(peek().kind==TokenKind::Identifier) st->table=expect(TokenKind::Identifier,"expected table name").text;
      expect(TokenKind::Semicolon,"expected ;");
      return st;
    }
    auto st=std::make_unique<IndexStatusStmt>();
    if(match(TokenKind::Status)){
      if(peek().kind==TokenKind::Identifier) st->table=expect(TokenKind::Identifier,"expected table name").text;
      expect(TokenKind::Semicolon,"expected ;");
      return st;
    }
    throw Error("expected index status/advisor");
  }


  if(peek().text=="replication" || peek().text=="replica") {
    ++pos_;
    if(peek().text=="status") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReplicationStatusStmt>(); }
    if(peek().text=="follow") { ++pos_; auto st=std::make_unique<ReplicationFollowStmt>(); st->target=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="promote") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReplicationPromoteStmt>(); }
    throw Error("expected replication status/follow/promote");
  }

  if(peek().text=="join"){ if(peek(1).text=="status" || peek(1).kind==TokenKind::Status){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<JoinStatusStmt>(); } return join_core(); }
  if(peek().text=="aggregate"){ if(peek(1).text=="status" || peek(1).kind==TokenKind::Status){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AggregateStatusStmt>(); } return aggregate_stmt(); }
  if(peek().text=="aggregates"){ ++pos_; if(peek().text=="status" || peek().kind==TokenKind::Status){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AggregateStatusStmt>(); } throw Error("expected aggregates status"); }
  if(peek().text=="joins"){ ++pos_; if(peek().text=="status" || peek().kind==TokenKind::Status){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<JoinStatusStmt>(); } throw Error("expected joins status"); }
  if(peek().text=="metrics"){
    ++pos_;
    if(peek().text=="reset"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<MetricsResetStmt>(); }
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<MetricsStmt>(); }
    expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<MetricsStmt>();
  }
  if(peek().text=="database"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<DatabaseStatusStmt>(); }
    throw Error("expected database status");
  }
  if(peek().text=="health"){
    ++pos_;
    if(peek().text=="check" || peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<HealthCheckStmt>(); }
    throw Error("expected health check/status");
  }
  if(peek().text=="latency"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<LatencyStmt>(); }
  if(peek().text=="format"){
    ++pos_;
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<FormatStatusStmt>(); }
    throw Error("expected format status");
  }

  if(peek().text=="hotpath"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<HotPathStatusStmt>(); }
    throw Error("expected hotpath status");
  }
  if(peek().text=="storage"){
    ++pos_;
    if(peek().text=="stats" || peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<StorageStatsStmt>(); }
    if(peek().text=="cache"){ ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<StorageCacheStatusStmt>(); } }
    throw Error("expected storage stats/status/cache status");
  }
  if(peek().text=="wal"){
    ++pos_;
    if(peek().text=="stats"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<WalStatsStmt>(); }
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<WalStatusStmt>(); }
    if(peek().text=="archive"){ ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<WalArchiveStatusStmt>(); } }
    if(peek().text=="replay"){ ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<WalReplayStatusStmt>(); } if(peek().text=="verify"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<WalReplayVerifyStmt>(); } }
    throw Error("expected wal stats/status/archive status/replay status/replay verify");
  }
  if(peek().text=="mvcc"){ ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<MvccStatusStmt>(); } throw Error("expected mvcc status"); }

  if(peek().kind==TokenKind::Commit && peek(1).text=="status"){
    ++pos_; ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CommitStatusStmt>();
  }

  if(peek().text=="benchmark"){
    ++pos_;
    if(peek().text=="history"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<BenchmarkHistoryStmt>(); }
    throw Error("expected benchmark history");
  }
  if(peek().text=="release"){
    ++pos_;
    if(peek().text=="gate"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReleaseGateStmt>(); }
    if(peek().text=="report"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReleaseReportStmt>(); }
    throw Error("expected release gate/report");
  }

  if(peek().text=="sessions"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SessionsStmt>(); }
  if(peek().text=="session"){
    ++pos_;
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SessionStatusStmt>(); }
    throw Error("expected session status");
  }
  if(peek().text=="kill"){
    ++pos_;
    if(peek().text!="session") throw Error("expected session after kill");
    ++pos_;
    auto st=std::make_unique<KillSessionStmt>();
    auto v=literal();
    if(auto i=std::get_if<int64_t>(&v)) st->id=static_cast<uint64_t>(*i); else throw Error("kill session expects integer id");
    expect(TokenKind::Semicolon,"expected ;"); return st;
  }
  if(peek().text=="migration"){
    ++pos_;
    if(match(TokenKind::Create)){ auto st=std::make_unique<MigrationCreateStmt>(); st->name=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<MigrationStatusStmt>(); }
    if(peek().text=="apply"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<MigrationApplyStmt>(); }
    if(peek().text=="rollback"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<MigrationRollbackStmt>(); }
    throw Error("expected migration command");
  }
  if(peek().text=="check"){
    ++pos_;
    if(peek().text=="database"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CheckDatabaseStmt>(); }
    if(peek().text=="table"){ ++pos_; auto st=std::make_unique<CheckTableStmt>(); st->table=expect(TokenKind::Identifier,"expected table name").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="indexes" || peek().text=="indices"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CheckIndexesStmt>(); }
    throw Error("expected check database/table/indexes");
  }
  if(peek().text=="repair"){
    ++pos_;
    if(peek().text=="plan"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RepairPlanStmt>(); }
    if(peek().text=="preflight"){
      ++pos_;
      auto st=std::make_unique<RepairPreflightStmt>();
      if(peek().text=="table") ++pos_;
      if(peek().kind==TokenKind::Identifier) st->table=expect(TokenKind::Identifier,"expected table name").text;
      expect(TokenKind::Semicolon,"expected ;"); return st;
    }
    if(peek().text=="execute"){
      ++pos_;
      auto st=std::make_unique<RepairExecuteStmt>();
      if(peek().text=="table") ++pos_;
      if(peek().kind==TokenKind::Identifier) st->table=expect(TokenKind::Identifier,"expected table name").text;
      expect(TokenKind::Semicolon,"expected ;"); return st;
    }
    if(peek().text=="rollback"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RepairRollbackStmt>(); }
    if(peek().text=="journal"){
      ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RepairJournalStatusStmt>(); }
      throw Error("expected repair journal status");
    }
    throw Error("expected repair plan/preflight/execute/rollback/journal status");
  }

  if(peek().text=="planner"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<PlannerStatusStmt>(); }
    throw Error("expected planner status");
  }
  if(peek().text=="query"){
    ++pos_;
    if(peek().text=="stats"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<QueryStatsStmt>(); }
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<QueryStatusStmt>(); }
    if(peek().text=="slow"){
      ++pos_;
      if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<QuerySlowStatusStmt>(); }
      throw Error("expected query slow status");
    }
    if(peek().text=="profile"){
      ++pos_;
      auto st=std::make_unique<QueryProfileStmt>();
      if(peek().kind==TokenKind::Identifier) st->table=expect(TokenKind::Identifier,"expected table name").text;
      expect(TokenKind::Semicolon,"expected ;"); return st;
    }
    throw Error("expected query stats/status/slow status/profile");
  }
  if(peek().text=="transaction" || peek().text=="tx"){
    ++pos_;
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<TransactionStatusStmt>(); }
    if(peek().text=="preflight"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<TransactionPreflightStmt>(); }
    if(peek().text=="stress"){
      ++pos_;
      if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<TransactionStressStatusStmt>(); }
      if(peek().text=="run"){
        ++pos_;
        auto st=std::make_unique<TransactionStressRunStmt>();
        if(peek().kind==TokenKind::Number){ auto v=literal(); if(auto i=std::get_if<int64_t>(&v)) st->iterations=static_cast<uint64_t>(*i); else throw Error("transaction stress run expects integer"); }
        expect(TokenKind::Semicolon,"expected ;"); return st;
      }
      throw Error("expected transaction stress status/run");
    }
    if(peek().text=="journal"){
      ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<TransactionJournalStatusStmt>(); }
      throw Error("expected transaction journal status");
    }
    throw Error("expected transaction status/preflight/stress/journal status");
  }

  if(peek().text=="backup"){
    ++pos_;
    if(peek().text=="stats"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<BackupStatsStmt>(); }
    if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<BackupStatusStmt>(); }
    if(peek().text=="pitr"){ ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<BackupPitrStatusStmt>(); } throw Error("expected backup pitr status"); }
    if(peek().text=="chain") { ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<BackupChainStatusStmt>(); } if(peek().text=="verify"){ ++pos_; auto st=std::make_unique<BackupChainVerifyStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; } throw Error("expected backup chain status/verify"); }
    if(peek().text=="incremental") { ++pos_; if(!match(TokenKind::To)) throw Error("expected to after backup incremental"); auto st=std::make_unique<BackupIncrementalToStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(match(TokenKind::To)){ auto st=std::make_unique<BackupToStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="verify"){ ++pos_; auto st=std::make_unique<BackupVerifyStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    throw Error("expected backup status/pitr status/chain status/chain verify/incremental to/to/verify");
  }
  if(peek().text=="restore"){
    ++pos_;
    if(peek().text=="verify"){ ++pos_; auto st=std::make_unique<RestoreVerifyStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="dry-run" || peek().text=="dryrun"){ ++pos_; auto st=std::make_unique<RestoreDryRunStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="plan"){ ++pos_; auto st=std::make_unique<RestorePlanStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="journal"){
      ++pos_;
      if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RestoreJournalStatusStmt>(); }
      throw Error("expected restore journal status");
    }
    if(peek().text=="chain"){
      ++pos_;
      auto read_target=[&](auto& st){ if(match(TokenKind::To)) st->backup_id = literal_string(); expect(TokenKind::Semicolon,"expected ;"); };
      if(peek().text=="plan"){ ++pos_; auto st=std::make_unique<RestoreChainPlanStmt>(); st->path=literal_string(); read_target(st); return st; }
      if(peek().text=="preflight"){ ++pos_; auto st=std::make_unique<RestoreChainPreflightStmt>(); st->path=literal_string(); read_target(st); return st; }
      if(peek().text=="from"){ ++pos_; auto st=std::make_unique<RestoreChainFromStmt>(); st->path=literal_string(); read_target(st); return st; }
      if(peek().text=="rollback"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RestoreChainRollbackStmt>(); }
      throw Error("expected restore chain plan/preflight/from/rollback");
    }
    if(peek().text!="from") throw Error("expected from/verify/dry-run/plan/journal status/chain plan/chain preflight/chain from/chain rollback after restore");
    ++pos_;
    auto st=std::make_unique<RestoreFromStmt>(); st->path=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st;
  }
  if(peek().text=="export"){
    ++pos_; auto st=std::make_unique<ExportStmt>(); st->table=expect(TokenKind::Identifier,"expected table name").text; expect(TokenKind::To,"expected to"); st->path=literal_string();
    if(peek().text=="format"){ ++pos_; st->format=key_literal(); }
    else if(st->path.size()>=6 && st->path.substr(st->path.size()-6)==".jsonl") st->format="jsonl";
    else st->format="csv";
    expect(TokenKind::Semicolon,"expected ;"); return st;
  }
  if(peek().text=="import"){
    ++pos_; auto st=std::make_unique<ImportStmt>(); st->table=expect(TokenKind::Identifier,"expected table name").text; if(peek().text!="from") throw Error("expected from"); ++pos_; st->path=literal_string();
    if(peek().text=="format"){ ++pos_; st->format=key_literal(); }
    else if(st->path.size()>=6 && st->path.substr(st->path.size()-6)==".jsonl") st->format="jsonl";
    else st->format="csv";
    expect(TokenKind::Semicolon,"expected ;"); return st;
  }

  if(peek().text=="hardening") {
    ++pos_;
    if(peek().text=="status") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<HardeningStatusStmt>(); }
    throw Error("expected hardening status");
  }
  if(peek().text=="soak") {
    ++pos_;
    if(peek().text=="status") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SoakStatusStmt>(); }
    if(peek().text=="run") {
      ++pos_;
      auto st=std::make_unique<SoakRunStmt>();
      while(peek().kind!=TokenKind::Semicolon && peek().kind!=TokenKind::End) {
        auto key=peek().text; ++pos_;
        if(key=="iterations") { st->iterations=static_cast<uint64_t>(std::stoull(peek().text)); ++pos_; }
        else if(key=="rows") { st->rows=static_cast<uint64_t>(std::stoull(peek().text)); ++pos_; }
        else if(key=="mode") { st->mode=peek().text; ++pos_; }
        else throw Error("unknown soak run option: "+key);
      }
      expect(TokenKind::Semicolon,"expected ;");
      return st;
    }
    throw Error("expected soak status/run");
  }
  if(peek().text=="regression") {
    ++pos_;
    if(peek().text=="status") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RegressionStatusStmt>(); }
    if(peek().text=="gate") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RegressionGateStmt>(); }
    throw Error("expected regression status/gate");
  }


  if(peek().kind==TokenKind::Alter){
    ++pos_; expect(TokenKind::Table,"expected table after alter"); auto table=expect(TokenKind::Identifier,"expected table name").text;
    if(peek().text=="rename"){ ++pos_; if(match(TokenKind::Column)){} auto st=std::make_unique<AlterTableRenameColumnStmt>(); st->table=table; st->old_name=expect(TokenKind::Identifier,"expected old column name").text; if(peek().text!="to") throw Error("expected to after old column name"); ++pos_; st->new_name=expect(TokenKind::Identifier,"expected new column name").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="drop"){
      ++pos_;
      if(peek().text=="foreign"){
        ++pos_;
        if(peek().text!="key") throw Error("expected key after foreign");
        ++pos_;
        auto st=std::make_unique<AlterTableDropForeignKeyStmt>();
        st->table=table;
        expect(TokenKind::LParen,"expected (");
        st->column=expect(TokenKind::Identifier,"expected foreign key column").text;
        expect(TokenKind::RParen,"expected )");
        if(peek().text=="references"){
          ++pos_;
          st->ref_table=expect(TokenKind::Identifier,"expected referenced table").text;
          expect(TokenKind::LParen,"expected (");
          st->ref_column=expect(TokenKind::Identifier,"expected referenced column").text;
          expect(TokenKind::RParen,"expected )");
        }
        expect(TokenKind::Semicolon,"expected ;");
        return st;
      }
      if(match(TokenKind::Column)){} auto st=std::make_unique<AlterTableDropColumnStmt>(); st->table=table; st->column=expect(TokenKind::Identifier,"expected column name").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="modify"){
      ++pos_;
      auto st=std::make_unique<AlterTableModifyColumnStmt>();
      st->table=table;
      st->column=column_definition(true);
      expect(TokenKind::Semicolon,"expected ;");
      return st;
    }
    if(peek().text=="change"){
      ++pos_;
      if(match(TokenKind::Column)){}
      auto st=std::make_unique<AlterTableChangeColumnStmt>();
      st->table=table;
      st->old_name=expect(TokenKind::Identifier,"expected old column name").text;
      st->column=column_definition(false);
      expect(TokenKind::Semicolon,"expected ;");
      return st;
    }
    if(peek().text!="add") throw Error("expected add, drop, rename, modify, or change after alter table");
    ++pos_;
    if(peek().text=="foreign"){
      ++pos_;
      if(peek().text!="key") throw Error("expected key after foreign");
      ++pos_;
      auto st=std::make_unique<AlterTableAddForeignKeyStmt>();
      st->table=table;
      expect(TokenKind::LParen,"expected (");
      st->column=expect(TokenKind::Identifier,"expected foreign key column").text;
      expect(TokenKind::RParen,"expected )");
      if(peek().text!="references") throw Error("expected references");
      ++pos_;
      st->ref_table=expect(TokenKind::Identifier,"expected referenced table").text;
      expect(TokenKind::LParen,"expected (");
      st->ref_column=expect(TokenKind::Identifier,"expected referenced column").text;
      expect(TokenKind::RParen,"expected )");
      if(peek().text=="on" && peek(1).text=="delete"){
        pos_ += 2;
        if(peek().text=="cascade") { st->on_delete="cascade"; ++pos_; }
        else if(peek().text=="restrict") { st->on_delete="restrict"; ++pos_; }
        else if(peek().text=="set" && peek(1).text=="null") { st->on_delete="set_null"; pos_ += 2; }
        else throw Error("expected cascade, restrict, or set null after on delete");
      }
      expect(TokenKind::Semicolon,"expected ;");
      return st;
    }
    auto st=std::make_unique<AlterTableAddColumnStmt>();
    st->table=table;
    st->column=column_definition(true);
    expect(TokenKind::Semicolon,"expected ;");
    return st;
  }
  if(peek().text=="drop" && peek(1).kind==TokenKind::Index){
    ++pos_; ++pos_;
    auto st=std::make_unique<DropIndexStmt>();
    st->name=expect(TokenKind::Identifier,"expected index name").text;
    if(peek().text!="on") throw Error("expected on after index name");
    ++pos_;
    st->table=expect(TokenKind::Identifier,"expected table name").text;
    if(match(TokenKind::LParen)){
      st->column=expect(TokenKind::Identifier,"expected index column").text;
      expect(TokenKind::RParen,"expected )");
    }
    expect(TokenKind::Semicolon,"expected ;");
    return st;
  }
  if(peek().kind==TokenKind::Create && peek(1).text=="view"){
    ++pos_; ++pos_;
    auto st=std::make_unique<CreateViewStmt>();
    st->name=expect(TokenKind::Identifier,"expected view name").text;
    expect(TokenKind::As,"expected as after view name");
    st->select=select_core();
    return st;
  }
  if(peek().text=="drop" && peek(1).text=="view"){
    pos_ += 2; auto st=std::make_unique<DropViewStmt>(); st->name=expect(TokenKind::Identifier,"expected view name").text; expect(TokenKind::Semicolon,"expected ;"); return st;
  }
  if(peek().text=="view" && peek(1).text=="status"){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ViewStatusStmt>(); }
  if(peek().text=="sql" && peek(1).text=="errors" && peek(2).text=="status"){ pos_ += 3; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SqlErrorsStatusStmt>(); }
  if(peek().text=="plan" && peek(1).text=="cache" && peek(2).text=="status"){ pos_ += 3; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<PlanCacheStatusStmt>(); }
  if(peek().text=="optimizer" && peek(1).text=="stats" && peek(2).text=="status"){ pos_ += 3; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<OptimizerStatsStatusStmt>(); }
  if(peek().text=="sql" && peek(1).text=="full" && peek(2).text=="gate"){ pos_ += 3; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SqlFullGateStmt>(); }
  if(peek().kind==TokenKind::Create && (peek(1).kind==TokenKind::Index || (peek(1).kind==TokenKind::Unique && peek(2).kind==TokenKind::Index))){
    ++pos_;
    auto st=std::make_unique<CreateIndexStmt>();
    if(match(TokenKind::Unique)) st->unique=true;
    expect(TokenKind::Index,"expected index");
    st->name=expect(TokenKind::Identifier,"expected index name").text;
    if(peek().text!="on") throw Error("expected on after index name");
    ++pos_;
    st->table=expect(TokenKind::Identifier,"expected table name").text;
    expect(TokenKind::LParen,"expected (");
    st->column=expect(TokenKind::Identifier,"expected index column").text;
    expect(TokenKind::RParen,"expected )");
    expect(TokenKind::Semicolon,"expected ;");
    return st;
  }
  if(peek().kind==TokenKind::Create && peek(1).kind==TokenKind::Table){ ++pos_; return table_stmt(); }
  if(peek().kind==TokenKind::Table)return table_stmt();
  if(peek().kind==TokenKind::Insert)return insert_stmt();

  if(peek().text=="replication" || peek().text=="replica") {
    ++pos_;
    if(peek().text=="status") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReplicationStatusStmt>(); }
    if(peek().text=="follow") { ++pos_; auto st=std::make_unique<ReplicationFollowStmt>(); st->target=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().text=="promote") { ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ReplicationPromoteStmt>(); }
    throw Error("expected replication status/follow/promote");
  }

  if(peek().text=="join")return join_stmt();
  if(peek().kind==TokenKind::Select)return select_stmt();
  if(peek().kind==TokenKind::Explain)return explain_stmt();
  if(peek().kind==TokenKind::Analyze)return analyze_stmt();
  if(peek().kind==TokenKind::Update)return update_stmt();
  if(peek().kind==TokenKind::Delete)return delete_stmt();
  if(peek().text=="start" && peek(1).text=="transaction"){ pos_ += 2; auto st=std::make_unique<BeginStmt>(); expect(TokenKind::Semicolon,"expected ;"); return st; }
  if(peek().text=="savepoint"){ ++pos_; auto st=std::make_unique<SavepointStmt>(); st->name=expect(TokenKind::Identifier,"expected savepoint name").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
  if(peek().kind==TokenKind::Begin){
    expect(TokenKind::Begin,"expected begin");
    auto st=std::make_unique<BeginStmt>();
    if(peek().text=="snapshot" || peek().text=="read_committed") { st->isolation=peek().text; ++pos_; }
    else if(peek().text=="isolation") { ++pos_; if(peek().text=="snapshot" || peek().text=="read_committed") { st->isolation=peek().text; ++pos_; } else throw Error("expected isolation snapshot/read_committed"); }
    expect(TokenKind::Semicolon,"expected ;"); return st;
  }
  if(peek().kind==TokenKind::Commit){expect(TokenKind::Commit,"expected commit"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CommitStmt>();}
  if(peek().kind==TokenKind::Rollback){expect(TokenKind::Rollback,"expected rollback"); if(peek().text=="to"){ ++pos_; if(peek().text=="savepoint") ++pos_; auto st=std::make_unique<RollbackToSavepointStmt>(); st->name=expect(TokenKind::Identifier,"expected savepoint name").text; expect(TokenKind::Semicolon,"expected ;"); return st; } expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RollbackStmt>();}
  if(peek().text=="recovery"){
    ++pos_;
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RecoveryStatusStmt>(); }
    throw Error("expected recovery status");
  }
  if(peek().kind==TokenKind::Recover){expect(TokenKind::Recover,"expected recover"); if(peek().text=="database"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RecoverDatabaseStmt>(); } expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<RecoverStmt>();}
  if(peek().text=="checkpoint"){ ++pos_; if(peek().text=="status"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CheckpointStatusStmt>(); } expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CheckpointStmt>();}
  if(peek().kind==TokenKind::Compact)return compact_stmt();
  if(peek().kind==TokenKind::Cache){
    expect(TokenKind::Cache,"expected cache");
    auto is_word=[&](const char* w){ return peek().text==w; };
    auto consume_word=[&](const char* w){ if(peek().text!=w) throw Error(std::string("expected ")+w); ++pos_; };
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CacheStatusStmt>(); }
    if(is_word("profile")){ consume_word("profile"); auto st=std::make_unique<CacheProfileStmt>(); if(peek().kind==TokenKind::Semicolon) throw Error("expected cache profile name"); st->profile=peek().text; ++pos_; expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("clear")){ consume_word("clear"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CacheClearStmt>(); }
    if(match(TokenKind::Set)){ auto st=std::make_unique<CacheSetStmt>(); st->key=key_literal(); st->value=literal(); if(match(TokenKind::Ttl)){ auto v=literal(); if(auto p=std::get_if<int64_t>(&v)) st->ttl_seconds=static_cast<uint64_t>(*p); else throw Error("cache ttl expects integer seconds"); } expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(match(TokenKind::Get)){ auto st=std::make_unique<CacheGetStmt>(); st->key=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(match(TokenKind::Incr)){ auto st=std::make_unique<CacheIncrStmt>(); st->key=key_literal(); if(peek().kind==TokenKind::Number){ auto v=literal(); if(auto p=std::get_if<int64_t>(&v)) st->delta=*p; else throw Error("cache incr delta expects integer"); } expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("del")){ consume_word("del"); auto st=std::make_unique<CacheDelStmt>(); st->key=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("exists")){ consume_word("exists"); auto st=std::make_unique<CacheExistsStmt>(); st->key=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(match(TokenKind::Ttl)){ auto st=std::make_unique<CacheTtlStmt>(); st->key=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("persist")){ consume_word("persist"); auto st=std::make_unique<CachePersistStmt>(); st->key=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("snapshot")){ consume_word("snapshot"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<CacheSnapshotStmt>(); }
    if(is_word("list")){ consume_word("list");
      if(is_word("push")){ consume_word("push"); auto st=std::make_unique<CacheListPushStmt>(); st->key=key_literal(); st->value=literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
      if(is_word("pop")){ consume_word("pop"); auto st=std::make_unique<CacheListPopStmt>(); st->key=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    }
    if(is_word("setadd")){ consume_word("setadd"); auto st=std::make_unique<CacheSetAddStmt>(); st->key=key_literal(); st->value=literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("sethas")){ consume_word("sethas"); auto st=std::make_unique<CacheSetHasStmt>(); st->key=key_literal(); st->value=literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("zadd")){ consume_word("zadd"); auto st=std::make_unique<CacheZAddStmt>(); st->key=key_literal(); auto score=literal(); if(auto d=std::get_if<double>(&score)) st->score=*d; else if(auto i=std::get_if<int64_t>(&score)) st->score=static_cast<double>(*i); else throw Error("cache zadd score expects number"); st->value=literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("zrange")){ consume_word("zrange"); auto st=std::make_unique<CacheZRangeStmt>(); st->key=key_literal(); auto a=literal(); auto b=literal(); if(auto i=std::get_if<int64_t>(&a)) st->start=*i; else throw Error("cache zrange start expects integer"); if(auto j=std::get_if<int64_t>(&b)) st->stop=*j; else throw Error("cache zrange stop expects integer"); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(is_word("stream")){ consume_word("stream");
      if(is_word("add")){ consume_word("add"); auto st=std::make_unique<CacheStreamAddStmt>(); st->key=key_literal(); st->value=literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
      if(is_word("read")){ consume_word("read"); auto st=std::make_unique<CacheStreamReadStmt>(); st->key=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    }
    if(match(TokenKind::Hash)){
      if(match(TokenKind::Set)){ auto st=std::make_unique<CacheHashSetStmt>(); st->key=key_literal(); st->field=key_literal(); st->value=literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
      if(match(TokenKind::Get)){ auto st=std::make_unique<CacheHashGetStmt>(); st->key=key_literal(); st->field=key_literal(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    }
    throw Error("expected cache command");
  }
  if(peek().kind==TokenKind::Worker){expect(TokenKind::Worker,"expected worker"); expect(TokenKind::Status,"expected status"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<WorkerStatusStmt>();}
  if(peek().kind==TokenKind::Tile){expect(TokenKind::Tile,"expected tile"); expect(TokenKind::Status,"expected status"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<TileStatusStmt>();}
  if(peek().kind==TokenKind::Write){expect(TokenKind::Write,"expected write"); expect(TokenKind::Status,"expected status"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<WriteStatusStmt>();}
  if(peek().kind==TokenKind::Vector){expect(TokenKind::Vector,"expected vector"); expect(TokenKind::Status,"expected status"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<VectorStatusStmt>();}
  if(peek().kind==TokenKind::Set){
    expect(TokenKind::Set,"expected set"); expect(TokenKind::Durability,"expected durability"); expect(TokenKind::Equal,"expected =");
    auto s=std::make_unique<SetDurabilityStmt>();
    if(match(TokenKind::Strict)) s->mode="strict"; else if(match(TokenKind::Balanced)) s->mode="balanced"; else if(match(TokenKind::Throughput)) s->mode="throughput"; else throw Error("expected durability mode");
    expect(TokenKind::Semicolon,"expected ;"); return s;
  }
  if(peek().kind==TokenKind::Prepare){
    expect(TokenKind::Prepare,"expected prepare"); auto s=std::make_unique<PrepareStmt>(); s->name=expect(TokenKind::Identifier,"expected prepared statement name").text; expect(TokenKind::As,"expected as"); s->stmt=statement(); return s;
  }
  if(peek().kind==TokenKind::Execute){
    expect(TokenKind::Execute,"expected execute"); auto s=std::make_unique<ExecuteStmt>(); s->name=expect(TokenKind::Identifier,"expected prepared statement name").text;
    if(match(TokenKind::LParen)){ if(!match(TokenKind::RParen)){ do { s->args.push_back(literal()); } while(match(TokenKind::Comma)); expect(TokenKind::RParen,"expected ) after execute args"); } }
    expect(TokenKind::Semicolon,"expected ;"); return s;
  }
  if(peek().kind==TokenKind::Server){
    expect(TokenKind::Server,"expected server");
    if(match(TokenKind::Mode)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ServerModeStmt>(); }
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ServerStatusStmt>(); }
    if(peek().text=="protocol"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ServerProtocolStmt>(); }
    if(peek().text=="health"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<ServerHealthStmt>(); }
    throw Error("expected server mode/status/protocol/health");
  }
  if(peek().kind==TokenKind::Security){
    expect(TokenKind::Security,"expected security");
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SecurityStatusStmt>(); }
    if(peek().text=="verify"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SecurityVerifyStmt>(); }
    if(peek().text=="crypto") { ++pos_; expect(TokenKind::Status,"expected status"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SecurityCryptoStatusStmt>(); }
    if(peek().text=="key") { ++pos_; if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SecurityKeyStatusStmt>(); } if(peek().text=="rotate"){ ++pos_; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<SecurityKeyRotateStmt>(); } }
    throw Error("expected security command");
  }
  if(peek().text=="audit"){
    ++pos_;
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuditStatusStmt>(); }
    throw Error("expected audit status");
  }

  if(peek().kind==TokenKind::Auth){
    expect(TokenKind::Auth,"expected auth");
    if(match(TokenKind::Status)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthStatusStmt>(); }
    if(match(TokenKind::Logout)){ expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthLogoutStmt>(); }
    if(match(TokenKind::Login)){ auto st=std::make_unique<AuthLoginStmt>(); st->name=expect(TokenKind::Identifier,"expected user name").text; expect(TokenKind::Password,"expected password"); st->password=literal_string(); expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(peek().kind==TokenKind::User && peek(1).kind==TokenKind::Status){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthUsersStatusStmt>(); }
    if(peek().text=="users" && peek(1).kind==TokenKind::Status){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthUsersStatusStmt>(); }
    if(peek().text=="roles" && peek(1).kind==TokenKind::Status){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthRolesStatusStmt>(); }
    if(peek().text=="policy" && peek(1).kind==TokenKind::Status){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthPolicyStatusStmt>(); }
    if(peek().text=="enforcement" && peek(1).kind==TokenKind::Status){ pos_ += 2; expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthEnforcementStatusStmt>(); }
    if(match(TokenKind::Create)){
      if(match(TokenKind::User)){ auto st=std::make_unique<AuthCreateUserStmt>(); st->name=expect(TokenKind::Identifier,"expected user name").text; expect(TokenKind::Password,"expected password"); st->password=literal_string(); if(match(TokenKind::Role)) st->role=expect(TokenKind::Identifier,"expected role name").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
      if(match(TokenKind::Role)){ auto st=std::make_unique<AuthCreateRoleStmt>(); st->role=expect(TokenKind::Identifier,"expected role name").text; if(peek().kind==TokenKind::String) st->description=expect(TokenKind::String,"expected role description").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
      throw Error("expected auth create user/role");
    }
    auto read_action=[&](){
      if(match(TokenKind::Select)) return std::string("select");
      if(match(TokenKind::Insert)) return std::string("insert");
      if(match(TokenKind::Update)) return std::string("update");
      if(match(TokenKind::Delete)) return std::string("delete");
      if(match(TokenKind::Create)) return std::string("create");
      throw Error("expected permission action");
    };
    if(match(TokenKind::Grant)){
      expect(TokenKind::Role,"expected role");
      const auto role_name = expect(TokenKind::Identifier,"expected role name").text;
      if(match(TokenKind::To)){ expect(TokenKind::User,"expected user"); auto st=std::make_unique<AuthGrantRoleStmt>(); st->role=role_name; st->user=expect(TokenKind::Identifier,"expected user name").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
      auto st=std::make_unique<AuthGrantStmt>(); st->role=role_name; st->action=read_action(); st->table=expect(TokenKind::Identifier,"expected table name").text; if(match(TokenKind::Column)) st->column=expect(TokenKind::Identifier,"expected column name").text; expect(TokenKind::Semicolon,"expected ;"); return st;
    }
    if(match(TokenKind::Revoke)){ expect(TokenKind::Role,"expected role"); auto st=std::make_unique<AuthRevokeStmt>(); st->role=expect(TokenKind::Identifier,"expected role name").text; st->action=read_action(); st->table=expect(TokenKind::Identifier,"expected table name").text; if(match(TokenKind::Column)) st->column=expect(TokenKind::Identifier,"expected column name").text; expect(TokenKind::Semicolon,"expected ;"); return st; }
    if(match(TokenKind::Permissions)){ expect(TokenKind::Status,"expected status"); expect(TokenKind::Semicolon,"expected ;"); return std::make_unique<AuthPermissionsStmt>(); }
    throw Error("expected auth command");
  }
  throw Error("expected statement");
}
}
