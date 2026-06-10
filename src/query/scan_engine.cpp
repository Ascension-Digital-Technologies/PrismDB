#include "query/scan_engine.hpp"
#include <sstream>

namespace prism {
std::string ScanEngine::status_text(const VectorizedScanStats& stats) {
  std::ostringstream out;
  out << "scan_engine=v3\n";
  out << "mode=" << stats.mode << "\n";
  out << "rows_seen=" << stats.rows_seen << "\n";
  out << "row_id_source_rows=" << stats.row_id_source_rows << "\n";
  out << "column_decode_batches=" << stats.column_decode_batches << "\n";
  out << "predicate_batches=" << stats.predicate_batches << "\n";
  out << "numeric_values=" << stats.numeric_values << "\n";
  out << "matched_rows=" << stats.matched_rows << "\n";
  out << "projection_fetch_rows=" << stats.projection_fetch_rows << "\n";
  out << "result_chunks=" << stats.result_chunks << "\n";
  out << "batch_size=" << stats.scan_batch_size << "\n";
  out << "match_mask=" << (stats.match_mask_used ? "true" : "false") << "\n";
  out << "numeric_path=" << (stats.numeric_path ? "true" : "false") << "\n";
  out << "simd_used=" << (stats.simd_used ? "true" : "false") << "\n";
  out << "vector_chunks=" << stats.vector_chunks << "\n";
  out << "scalar_tail=" << stats.scalar_tail << "\n";
  out << "pipeline=row-id-source,column-decode-batch,predicate-batch,match-mask,projection-fetch,result-chunk";
  return out.str();
}
}
