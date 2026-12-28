// {
//   責務: [長老ピヨルの特徴抽出、先後反転、初期規則、1-ply/αβ、baseline、合法手の確保、リーグ登録を検証する],
//   依存: [kadoka_shogi_elder_piyoru]
// }

#include "kadoka/fuzzy/piyoru.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>

namespace {

namespace piyoru = kadoka::fuzzy::piyoru;
using kadoka::shogi::Color;
using kadoka::shogi::Position;

// {
//   責務: [check: 条件が偽なら内容を出して失敗終了する],
//   引数: [condition: 期待する条件] [message: 内容]
// }
void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

// {
//   責務: [is_legal: 結果の手が合法手かを返す],
//   引数: [position: 局面] [result: 探索結果],
//   戻り値: [合法ならtrue]
// }
bool is_legal(const Position& position, const kadoka::shogi::SearchResult& result) {
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    return std::any_of(moves.begin(), moves.end(), [&](const auto& move) {
        return kadoka::shogi::move_to_usi(move) == kadoka::shogi::move_to_usi(result.best_move);
    });
}

} // namespace

// {
//   責務: [main: 各検証を順に実行する],
//   戻り値: [成功なら0]
// }
int main() {
    const Position start = Position::startpos();
    check(piyoru::extract_features(start, Color::Black).size() == piyoru::kFeatureCount, "feature count");

    // 盤を180度回して色と手番を入れ替えた局面は、同じ特徴になる。
    const Position black = Position::from_sfen("4k4/9/4P4/9/9/9/9/5G3/4K4 b R2p 1");
    const Position white = Position::from_sfen("4k4/3g5/9/9/9/9/4p4/9/4K4 w r2P 1");
    check(piyoru::extract_features(black, Color::Black) == piyoru::extract_features(white, Color::White),
          "mirror symmetry");

    const auto missing = piyoru::extract_features(Position::from_sfen("9/9/9/9/9/9/9/9/4K4 b - 1"), Color::Black);
    check(!missing[piyoru::kEnemyKingDanger] && missing[piyoru::kOwnKingDanger] == 0.0, "missing is not zero");

    const auto set = piyoru::initial_rule_set();
    const auto even = piyoru::normalized_features(piyoru::extract_features(start, Color::Black));
    for (const auto kind : {piyoru::InferenceKind::mamdani, piyoru::InferenceKind::sugeno}) {
        const auto result = piyoru::infer_evaluation(set, even, kind);
        check(result.reason == kadoka::fuzzy::FallbackReason::None && std::abs(result.value - 0.5) < 1e-6,
              "start position is even");
    }
    const Position ahead = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b RB 1");
    const auto better = piyoru::normalized_features(piyoru::extract_features(ahead, Color::Black));
    check(piyoru::infer_evaluation(set, better, piyoru::InferenceKind::mamdani).value > 0.6, "material advantage");
    check(piyoru::linear_score(better) > 0, "linear baseline");
    check(piyoru::infer_priorities(set, even).defense.value < 0.5, "safe king needs little defense");

    // 規則が空なら線形の基準評価へ fallback して数える。
    auto empty = set;
    empty.rules.clear();
    const piyoru::PiyoruEvaluator fallback(empty, piyoru::EvaluatorKind::fuzzy, piyoru::InferenceKind::mamdani);
    check(fallback.evaluate(ahead) == piyoru::linear_score(better) && fallback.fallbacks() == 1, "fallback");

    for (const auto kind : {piyoru::EvaluatorKind::fuzzy, piyoru::EvaluatorKind::linear}) {
        for (const int depth : {1, 2}) {
            piyoru::PiyoruOptions options;
            options.evaluator = kind;
            options.depth = depth;
            piyoru::PiyoruEngine engine(options, set);
            const auto result = engine.search(start, {});
            check(is_legal(start, result) && result.depth == static_cast<unsigned>(depth), "legal move and depth");
        }
    }

    piyoru::PiyoruEngine engine({}, set);
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 1;
    const auto limited = engine.search(start, limits);
    check(is_legal(start, limited) && limited.nodes == 1, "node limit keeps a legal move");
    check(limited.info.find("root_static=") != std::string::npos, "firing log");

    // 頭金の一手詰め。
    const Position mate = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    check(kadoka::shogi::move_to_usi(engine.search(mate, {}).best_move) == "G*5b", "mate in one");

    kadoka::best::ParticipantRegistry registry;
    const auto participant = piyoru::make_piyoru_participant({}, set.version);
    registry.register_participant(participant);
    check(registry.find(participant.id) != nullptr, "registered");
    return 0;
}
