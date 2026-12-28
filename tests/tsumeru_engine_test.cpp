// {
//   "責務": "つめるやつの Engine と固定seed対局（#190）の合法性・打ち切り・接続口・再現性を検証する"
// }

#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/evaluation.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace kadoka;
using shogi::Position;

namespace {

int failures = 0;

// {"責務": "check: 条件が偽なら失敗を数えて表示する", "引数": {"ok": "条件", "label": "検査名"}}
void check(bool ok, const char* label) {
    if (!ok) {
        ++failures;
        std::cerr << "failed: " << label << '\n';
    }
}

// {"責務": "legal_text: 手が局面の合法手かを返す", "引数": {"position": "局面", "move": "手"}, "戻り値": {"legal": "合法なら true"}}
bool legal_text(const Position& position, const shogi::Move& move) {
    return shogi::move_from_usi(position, shogi::move_to_usi(move)).has_value();
}

// {"責務": "FixedProver: 指定した結果を返す証明器の代役", "フィールド": {"result": "返す結果"}}
struct FixedProver final : tsumeru::MateProver {
    tsumeru::MateProofResult result{};
    // {"責務": "prove: 指定の結果を返す", "戻り値": {"result": "固定値"}}
    tsumeru::MateProofResult prove(const Position&, std::span<const Position>, const tsumeru::PortBudget&) override {
        return result;
    }
};

// {"責務": "FixedThreats: 指定した候補を返す詰めろ検出の代役", "フィールド": {"moves": "返す候補"}}
struct FixedThreats final : tsumeru::ThreatDetector {
    std::vector<shogi::Move> moves{};
    // {"責務": "detect: 指定の候補を返す", "戻り値": {"result": "固定値"}}
    tsumeru::ThreatResult detect(const Position&, std::span<const Position>, const tsumeru::PortBudget&) override {
        return {moves, 1};
    }
};

// {"責務": "has: info に部分文字列があるかを返す", "引数": {"result": "探索結果", "text": "部分文字列"}, "戻り値": {"found": "あれば true"}}
bool has(const shogi::SearchResult& result, const char* text) {
    return result.info.find(text) != std::string::npos;
}

} // namespace

// {"責務": "main: 全検査を実行する", "戻り値": {"code": "失敗が無ければ0"}}
int main() {
    // 頭金の1手詰め（先手番と、180度回して先後を入れ替えた後手番）
    const Position mate_black = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    const Position mate_white = Position::from_sfen("4k4/9/9/9/9/9/4p4/9/4K4 w g 1");
    tsumeru::TsumeruEngine engine;
    const auto black = engine.search(mate_black, {});
    const auto white = engine.search(mate_white, {});
    check(shogi::move_to_usi(black.best_move) == "G*5b", "mate in one black");
    check(shogi::move_to_usi(white.best_move) == "G*5h", "mate in one white");
    check(black.score_cp == tsumeru::kProvenWinScore && has(black, "source=immediate_mate"), "mate trace");

    // 打歩詰は合法手に無いので選ばない
    const Position pawn_drop = Position::from_sfen("8k/9/7GK/9/9/9/9/9/9 b P 1");
    check(shogi::move_to_usi(engine.search(pawn_drop, {}).best_move) != "P*1b", "no pawn drop mate");

    const Position start = Position::startpos();
    const auto first = engine.search(start, {});
    check(legal_text(start, first.best_move), "startpos legal");
    check(has(first, "stop=completed") && has(first, "proof=unknown") && !has(first, "proof=proven"), "unconnected");
    check(shogi::move_to_usi(engine.search(start, {}).best_move) == shogi::move_to_usi(first.best_move),
          "deterministic");

    shogi::SearchLimits tiny;
    tiny.node_limit = 1;
    const auto cut = engine.search(start, tiny);
    check(legal_text(start, cut.best_move) && has(cut, "stop=budget_exhausted") && cut.nodes == 1, "node limit");

    tsumeru::TsumeruOptions cancel_options;
    cancel_options.cancelled = [] { return true; };
    tsumeru::TsumeruEngine cancelled(cancel_options);
    const auto stopped = cancelled.search(start, {});
    check(legal_text(start, stopped.best_move) && has(stopped, "stop=cancelled"), "cancelled");

    // 王手を受けた局面でも合法手を返す
    const Position in_check = Position::from_sfen("4k4/9/9/9/9/9/9/4r4/4K4 b - 1");
    check(legal_text(in_check, engine.search(in_check, {}).best_move), "evasion");

    // 合法手が無ければ投了
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    check(engine.search(mated, {}).action == shogi::EngineAction::Resign, "resign");

    // 接続口: 合法な手は使い、合法でない手は捨てる
    const auto legal = shogi::generate_legal_moves(start);
    FixedProver prover;
    prover.result = {tsumeru::ProofStatus::proven, legal.back(), 1};
    tsumeru::TsumeruEngine proving({}, {&prover, nullptr, nullptr});
    const auto proved = proving.search(start, {});
    check(shogi::move_to_usi(proved.best_move) == shogi::move_to_usi(legal.back()) && has(proved, "source=mate_proof"),
          "prover port");
    prover.result.move = shogi::Move{shogi::Square{5, 9}, shogi::Square{5, 5}};
    const auto rejected = proving.search(start, {});
    check(legal_text(start, rejected.best_move) && !has(rejected, "proof=proven"), "illegal prover move");
    FixedThreats threats;
    threats.moves = {legal.back()};
    tsumeru::TsumeruEngine threatening({}, {nullptr, &threats, nullptr});
    const auto threat = threatening.search(start, {});
    check(shogi::move_to_usi(threat.best_move) == shogi::move_to_usi(legal.back()) && has(threat, "source=threat"),
          "threat port");

    // 基準の寄せ評価は範囲内で、先後を反転しても同じ値
    const tsumeru::BaselineAttackEstimator estimator;
    const auto a = estimator.estimate(mate_black, shogi::Color::Black);
    const auto b = estimator.estimate(mate_white, shogi::Color::White);
    check(a.value >= 0.0 && a.value <= 1.0 && std::abs(a.value - b.value) < 1e-12, "estimate mirror");

    // 履歴の末尾が違えば拒否する
    const std::vector<Position> wrong{mate_black};
    bool thrown = false;
    try {
        (void)engine.search(shogi::SearchRequest{start, {}, {wrong}});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "history mismatch");

    check(tsumeru::make_tsumeru_participant().family == "tsumeru_yatsu", "participant");

    // 固定seedの通常対局（先後各1局）は非合法出力が無く、再実行で同じ
    tsumeru::EvaluationConfig config;
    config.max_plies = 60;
    const auto run1 = tsumeru::run_evaluation(config);
    const auto run2 = tsumeru::run_evaluation(config);
    check(run1.size() == 2 && run2.size() == 2, "games");
    for (std::size_t i = 0; i < run1.size() && i < run2.size(); ++i) {
        check(run1[i].plies > 0 && run1[i].illegal_outputs == 0, "legal game");
        check(run1[i].moves == run2[i].moves && run1[i].score == run2[i].score, "reproducible game");
    }

    return failures == 0 ? 0 : 1;
}
