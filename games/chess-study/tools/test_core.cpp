// Host unit tests for CHESS STUDY core modules (zero dsn_* dependencies).
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "../builtin_engine.h"
#include "../chess_board.h"
#include "../coach_analyzer.h"
#include "../lichess_json.h"
#include "../puzzle_format.h"
#include "../sha256.h"
#include "../starter_puzzles.h"
#include "../uci_parser.h"

using namespace cs;

static void testPerftAndRules() {
  ChessBoard b;
  char fenBuf[100];
  assert(b.toFen(fenBuf, sizeof(fenBuf)) > 0);
  assert(std::strcmp(fenBuf, kStartFen) == 0);

  assert(b.perft(1) == 20);
  assert(b.perft(2) == 400);
  assert(b.perft(3) == 8902);
  assert(b.perft(4) == 197281);

  // Kiwipete (castling, en passant, promotions, pins)
  assert(b.setFen("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"));
  assert(b.perft(1) == 48);
  assert(b.perft(2) == 2039);
  assert(b.perft(3) == 97862);

  // Promotion / en passant FEN
  assert(b.setFen("8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1"));
  assert(b.perft(3) == 2812);

  // PGN & SAN round-trip
  PgnGame g;
  g.clear();
  std::strcpy(g.white, "Alice");
  std::strcpy(g.black, "Bob");
  std::strcpy(g.result, "1-0");
  b.reset();
  const char* sans[] = {"e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "O-O"};
  for (const char* s : sans) {
    Move m = b.parseSan(s);
    assert(!m.isNull());
    g.moves[g.plyCount++] = m;
    UndoInfo u;
    b.makeMove(m, u);
  }
  char pgn[1024];
  assert(g.exportPgn(pgn, sizeof(pgn)) > 0);
  PgnGame g2;
  assert(g2.importPgn(pgn));
  assert(g2.plyCount == g.plyCount);
  assert(std::strcmp(g2.white, "Alice") == 0);
  assert(std::strcmp(g2.black, "Bob") == 0);
  assert(std::strcmp(g2.result, "1-0") == 0);
  for (int i = 0; i < g.plyCount; ++i) assert(g2.moves[i] == g.moves[i]);

  // Draw detection: insufficient material
  assert(b.setFen("8/8/8/8/8/8/4K3/4k3 w - - 0 1"));
  assert(b.status() == GameStatus::DrawInsufficientMaterial);

  // Checkmate detection
  assert(b.setFen("rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3"));
  assert(b.status() == GameStatus::CheckmateBlackWon);

  // Stalemate detection
  assert(b.setFen("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"));
  assert(b.status() == GameStatus::Stalemate);

  puts("[PASS] ChessBoard perft (startpos d4=197281, kiwipete d3=97862), SAN/PGN, end states");
}

static void testBuiltInEngine() {
  static BuiltInEngine eng;
  ChessBoard b;
  char uci[6];

  // Mate in 1: Qxf7#
  assert(b.setFen("r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4"));
  SearchOptions opts;
  opts.maxDepth = 3;
  opts.multiPv = 1;
  SearchResult r = eng.search(b, opts);
  assert(r.pvCount >= 1);
  b.moveToUci(r.bestMove, uci);
  assert(std::strcmp(uci, "h5f7") == 0);
  assert(r.pvs[0].mateIn == 1);

  // Mate in 1: back-rank Ra8#
  assert(b.setFen("6k1/5ppp/8/8/8/8/5PPP/R5K1 w - - 0 1"));
  r = eng.search(b, opts);
  b.moveToUci(r.bestMove, uci);
  assert(std::strcmp(uci, "a1a8") == 0);

  // Capture hanging queen
  assert(b.setFen("4k3/8/8/3q4/8/8/3Q4/4K3 w - - 0 1"));
  r = eng.search(b, opts);
  b.moveToUci(r.bestMove, uci);
  assert(std::strcmp(uci, "d2d5") == 0);

  // Multi-PV from startpos returns 3 distinct legal moves
  b.reset();
  opts.maxDepth = 2;
  opts.multiPv = 3;
  r = eng.search(b, opts);
  assert(r.pvCount == 3);
  assert(r.pvs[0].moves[0] != r.pvs[1].moves[0]);
  assert(r.pvs[0].moves[0] != r.pvs[2].moves[0]);
  assert(r.pvs[1].moves[0] != r.pvs[2].moves[0]);

  puts("[PASS] BuiltInEngine mate-in-1, hanging piece, Multi-PV (128 KB TT)");
}

static void testUciParser() {
  UciParser p;
  p.reset();
  // Real output captured from sf11-classic.dvm inside dessen_vm (DVM_RVC=1)
  const char* sample =
      "id name Stockfish 11\n"
      "uciok\n"
      "readyok\n"
      "info depth 3 seldepth 3 multipv 1 score cp 139 nodes 407 nps 980 tbhits 0 time 415 pv d2d4 c7c6 e2e3\n"
      "info depth 3 seldepth 3 multipv 2 score cp 121 nodes 407 nps 980 tbhits 0 time 415 pv e2e4 e7e6 d2d4\n"
      "info depth 3 seldepth 3 multipv 3 score cp 72 nodes 407 nps 980 tbhits 0 time 415 pv e2e3 e7e6 d2d4\n"
      "bestmove d2d4 ponder c7c6\n";
  p.feed(sample, static_cast<int>(std::strlen(sample)), kStartFen);
  assert(p.gotUciOk && p.gotReadyOk && p.gotBestMove);
  assert(p.result.pvCount == 3);
  assert(p.result.pvs[0].depth == 3);
  assert(p.result.pvs[0].scoreCp == 139);
  assert(p.result.pvs[1].scoreCp == 121);
  assert(p.result.pvs[2].scoreCp == 72);
  assert(p.result.nodes == 407);
  char uci[6];
  ChessBoard b;
  b.moveToUci(p.result.bestMove, uci);
  assert(std::strcmp(uci, "d2d4") == 0);

  puts("[PASS] UciParser parses real sf11-classic.dvm Multi-PV output");
}

static void testCoach() {
  assert(CoachAnalyzer::winPct(0) == 50);
  assert(CoachAnalyzer::winPct(400) > 75 && CoachAnalyzer::winPct(400) < 90);
  assert(CoachAnalyzer::winPct(-400) == 100 - CoachAnalyzer::winPct(400));
  assert(CoachAnalyzer::classifyLoss(0) == MoveQuality::Best);
  assert(CoachAnalyzer::classifyLoss(80) == MoveQuality::Inaccuracy);
  assert(CoachAnalyzer::classifyLoss(180) == MoveQuality::Mistake);
  assert(CoachAnalyzer::classifyLoss(300) == MoveQuality::Blunder);
  assert(CoachAnalyzer::classifyLoss(0, true) == MoveQuality::Blunder);

  ChessBoard b;
  // Fork detection: Nc7+ forks K(e8) and R(a8)
  assert(b.setFen("r3k3/pp3ppp/8/1N6/8/8/PPP2PPP/4K3 w - - 0 1"));
  Move forkMove = b.parseUci("b5c7");
  assert(!forkMove.isNull());
  assert(CoachAnalyzer::detectMotif(b, forkMove) == Motif::Fork);

  SearchResult sr{};
  sr.bestMove = forkMove;
  sr.pvCount = 1;
  sr.pvs[0].moves[0] = forkMove;
  sr.pvs[0].moveCount = 1;
  CoachHint h = CoachAnalyzer::buildHint(b, sr);
  assert(h.motif == Motif::Fork);
  assert(std::strstr(h.nudge, "fork") != nullptr);
  assert(std::strstr(h.highlight, "b5") != nullptr);
  assert(std::strstr(h.why, "two targets") != nullptr);

  // Blunder explanation: hangs queen
  assert(b.setFen("4k3/8/8/3q4/8/8/3Q4/4K3 b - - 0 1"));
  Move bad = b.parseUci("d5d4");
  Move best = b.parseUci("d5d2");
  Move reply = b.parseUci("d2d4");
  char msg[128];
  CoachAnalyzer::explainBlunder(b, bad, best, 900, reply, 0, msg);
  assert(msg[0] != '\0');

  puts("[PASS] CoachAnalyzer win%, classification, fork detection, blunder explain");
}

static void testPuzzles() {
  PuzzlePack pack;
  assert(pack.openMemory(kStarterPuzzles, kStarterPuzzlesLen));
  assert(pack.count() >= 20);

  int invalid = 0;
  for (uint32_t i = 0; i < pack.count(); ++i) {
    PuzzleRecord rec;
    if (!pack.readPuzzle(i, rec)) {
      fprintf(stderr, "Puzzle %u failed to read\n", i);
      ++invalid;
      continue;
    }
    ChessBoard b;
    if (!b.setFen(rec.fen)) {
      fprintf(stderr, "Puzzle %u (%s) bad FEN: %s\n", i, rec.id, rec.fen);
      ++invalid;
      continue;
    }
    for (uint8_t m = 0; m < rec.moveCount; ++m) {
      if (!b.isLegal(rec.moves[m])) {
        char uci[6];
        b.moveToUci(rec.moves[m], uci);
        fprintf(stderr, "Puzzle %u (%s) ply %u illegal move %s on %s\n", i, rec.id, m, uci, rec.fen);
        ++invalid;
        break;
      }
      UndoInfo u;
      b.makeMove(rec.moves[m], u);
    }
  }
  assert(invalid == 0);
  printf("[PASS] PuzzleFormat validated all %u starter puzzles (%zu bytes)\n",
         pack.count(), kStarterPuzzlesLen);
}

static void testSha256() {
  uint8_t d[32];
  char hex[65];

  Sha256::hashBytes(reinterpret_cast<const uint8_t*>(""), 0, d);
  Sha256::toHex(d, hex);
  assert(Sha256::hexEqual(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));

  Sha256::hashBytes(reinterpret_cast<const uint8_t*>("abc"), 3, d);
  Sha256::toHex(d, hex);
  assert(Sha256::hexEqual(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

  // Multi-block streaming check
  const char* msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  Sha256 s;
  s.init();
  s.update(reinterpret_cast<const uint8_t*>(msg), 20);
  s.update(reinterpret_cast<const uint8_t*>(msg + 20), std::strlen(msg) - 20);
  s.final(d);
  Sha256::toHex(d, hex);
  assert(Sha256::hexEqual(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));

  puts("[PASS] Sha256 vectors (empty, abc, streaming multi-block)");
}

static void testJsonAndWire() {
  assert(sizeof(ChessWire) == 100);

  char user[32];
  assert(parseLichessAccount(R"({"id":"drnykterstein","username":"DrNykterstein"})", user));
  assert(std::strcmp(user, "DrNykterstein") == 0);

  const char* playing = R"({
    "nowPlaying": [
      {
        "gameId": "abc12345",
        "color": "black",
        "fen": "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1",
        "lastMove": "e2e4",
        "isMyTurn": true,
        "secondsLeft": 172800,
        "opponent": { "username": "Alice", "rating": 1540 }
      }
    ]
  })";
  LichessGame games[4];
  int ng = parseLichessPlaying(playing, games, 4);
  assert(ng == 1);
  assert(std::strcmp(games[0].gameId, "abc12345") == 0);
  assert(!games[0].playWhite && games[0].myTurn);
  assert(games[0].secondsLeft == 172800);
  assert(std::strcmp(games[0].opponent, "Alice") == 0 && games[0].opponentRating == 1540);

  const char* challenges = R"({"in":[{"id":"ch1","challenger":{"name":"Bob","rating":1320},"timeControl":{"daysPerTurn":5}}]})";
  LichessChallenge ch[4];
  int nc = parseLichessChallenges(challenges, ch, 4);
  assert(nc == 1 && std::strcmp(ch[0].id, "ch1") == 0 && std::strcmp(ch[0].challenger, "Bob") == 0 && ch[0].days == 5);

  const char* pm = R"({"schema_version":1,"packs":[{"id":"sf11-classic","name":"Stockfish 11 Classical","kind":"engine","version":"11.0.0","filename":"sf11-classic.dvm","size_bytes":460984,"arena_kb":3072,"sha256":"442ce0735aec19d06c2be28b82114fa3b9427809b38e3ebd6c70dd22fa1927cb","url":"https://github.com/glintux/XSlate-Apps/releases/download/chess-study-packs-v1/sf11-classic.dvm"}]})";
  PackManifestEntry pe[4];
  int np = parsePacksManifest(pm, pe, 4);
  assert(np == 1 && pe[0].isEngine && pe[0].sizeBytes == 460984 && pe[0].arenaKb == 3072);

  puts("[PASS] LichessJson + packs_manifest.json + ChessWire (100 bytes)");
}

int main() {
  testPerftAndRules();
  testBuiltInEngine();
  testUciParser();
  testCoach();
  testPuzzles();
  testSha256();
  testJsonAndWire();
  puts("ALL CHESS STUDY CORE TESTS PASSED");
  return 0;
}
