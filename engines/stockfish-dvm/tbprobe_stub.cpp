// No-op Syzygy tablebase stub for standalone RV32IMC worker builds (no filesystem access).
#include "syzygy/tbprobe.h"

namespace Tablebases {

int MaxCardinality = 0;

void init(const std::string&) { MaxCardinality = 0; }
WDLScore probe_wdl(Position&, ProbeState* result) {
  if (result) *result = FAIL;
  return WDLScoreNone;
}
int probe_dtz(Position&, ProbeState* result) {
  if (result) *result = FAIL;
  return 0;
}
bool root_probe(Position&, Search::RootMoves&) { return false; }
bool root_probe_wdl(Position&, Search::RootMoves&) { return false; }

}  // namespace Tablebases
