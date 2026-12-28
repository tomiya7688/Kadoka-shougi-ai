#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move::RuleBasedBadMoveEvaluator;
using kadoka::bad_move::RuleBasedMoveFeatures;
using kadoka::bad_move::SafetySelectionConfig;
using kadoka::bad_move::select_safe_move;
using kadoka::bad_move::validate_evaluation;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_move: 行先と移動元で区別できる盤上の指し手を作る],
//   処理: [1: 移動元と行先を設定する],
//   引数: [from_file: 移動元の筋] [from_rank: 移動元の段] [to_file: 行先の筋] [to_rank: 行先の段],
//   戻り値: [move: 作った指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move make_move(const std::uint8_t from_file, const std::uint8_t from_rank, const std::uint8_t to_file,
               const std::uint8_t to_rank) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    return move;
}

// {
//   責務: [make_score: 指定の評価値を持つ BadMoveScore を作る],
//   処理: [1: badness と confidence を設定しrisk と collapse は未計算にする],
//   引数: [move: 評価対象の手] [badness: 悪さ] [confidence: 信頼度],
//   戻り値: [score: 作った評価],
//   副作用: [なし],
//   エラー: [なし]
// }
BadMoveScore make_score(const Move& move, const double badness, const double confidence) {
    BadMoveScore score;
    score.move = move;
    score.badness = badness;
    score.confidence = confidence;
    return score;
}

// {
//   責務: [same_square_move: 選ばれた手が期待する移動元と行先かを判定する],
//   処理: [1: 移動元と行先を比べる],
//   引数: [move: 検査する手] [expected: 期待する手],
//   戻り値: [same: 一致すればtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_square_move(const Move& move, const Move& expected) {
    return move.from == expected.from && move.to == expected.to;
}

// {
//   責務: [test_safe_picks_min_badness: 安全候補の中で最小badnessの手を選ぶことを確かめる],
//   処理: [1: 安全候補が複数ある評価を作る] [2: 安全候補の最小を選ぶか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_safe_picks_min_badness() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const Move c = make_move(8, 8, 8, 7);
    const BadMoveEvaluation evaluation{{make_score(a, 0.3, 1.0), make_score(b, 0.1, 1.0), make_score(c, 0.8, 1.0)}};
    const auto chosen = select_safe_move(evaluation, SafetySelectionConfig{0.5, 0.0});
    require(chosen.has_value() && same_square_move(*chosen, b), "safe selection must pick the minimum badness");
}

// {
//   責務: [test_all_unsafe_returns_least_bad: 全候補が危険でも最小badnessの手（least-bad）を返すことを確かめる],
//   処理: [1: すべてthreshold以上の評価を作る] [2: least-badの手が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_all_unsafe_returns_least_bad() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const BadMoveEvaluation evaluation{{make_score(a, 0.9, 1.0), make_score(b, 0.6, 1.0)}};
    const auto chosen = select_safe_move(evaluation, SafetySelectionConfig{0.5, 0.0});
    require(chosen.has_value() && same_square_move(*chosen, b), "all-unsafe must fall back to least-bad");
}

// {
//   責務: [test_tie_keeps_first: 同点の場合は入力順で先の手を選ぶことを確かめる],
//   処理: [1: 同じbadnessの手を2つ並べる] [2: 先頭の手が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_tie_keeps_first() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const BadMoveEvaluation evaluation{{make_score(a, 0.2, 1.0), make_score(b, 0.2, 1.0)}};
    const auto chosen = select_safe_move(evaluation, SafetySelectionConfig{0.5, 0.0});
    require(chosen.has_value() && same_square_move(*chosen, a), "tie must keep the earlier move");
}

// {
//   責務: [test_low_confidence_excluded: 信頼度が閾値未満の評価を選択から除外することを確かめる],
//   処理: [1: 最小badnessだが信頼度の低い手を含める] [2: その手が除外され次点が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_low_confidence_excluded() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const BadMoveEvaluation evaluation{{make_score(a, 0.0, 0.2), make_score(b, 0.4, 0.9)}};
    const auto chosen = select_safe_move(evaluation, SafetySelectionConfig{0.5, 0.5});
    require(chosen.has_value() && same_square_move(*chosen, b), "low confidence score must be excluded");
}

// {
//   責務: [test_all_low_confidence_returns_nullopt: 全候補が低信頼度ならnulloptを返すことを確かめる],
//   処理: [1: 全候補の信頼度を閾値未満にする] [2: nulloptが返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_all_low_confidence_returns_nullopt() {
    const BadMoveEvaluation evaluation{{make_score(make_move(7, 7, 7, 6), 0.1, 0.1)}};
    require(!select_safe_move(evaluation, SafetySelectionConfig{0.5, 0.5}).has_value(),
            "all low confidence must return nullopt");
}

// {
//   責務: [test_empty_returns_nullopt: 空の候補ではnulloptを返すことを確かめる],
//   処理: [1: 空の評価を渡す] [2: nulloptが返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_empty_returns_nullopt() {
    require(!select_safe_move(BadMoveEvaluation{}, SafetySelectionConfig{}).has_value(),
            "empty evaluation must return nullopt");
}

// {
//   責務: [test_invalid_values_rejected: badness・confidence・閾値のNaN・無限大・範囲外を拒否することを確かめる],
//   処理: [1: 不正値を1つずつ入れた評価と設定を作る] [2: どれも invalid_argument になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_invalid_values_rejected() {
    const Move a = make_move(7, 7, 7, 6);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<double> bad_values{nan, inf, -0.1, 1.1};

    for (const double value : bad_values) {
        bool rejected = false;
        try {
            static_cast<void>(
                select_safe_move(BadMoveEvaluation{{make_score(a, value, 1.0)}}, SafetySelectionConfig{}));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid badness must be rejected");

        rejected = false;
        try {
            static_cast<void>(
                select_safe_move(BadMoveEvaluation{{make_score(a, 0.1, value)}}, SafetySelectionConfig{}));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid confidence must be rejected");
    }

    bool rejected = false;
    try {
        static_cast<void>(select_safe_move(BadMoveEvaluation{}, SafetySelectionConfig{nan, 0.0}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN threshold must be rejected");
}

// {
//   責務: [test_validate_detects_contract_violations: 欠落・重複・未知・順序違い・risk範囲外を検出することを確かめる],
//   処理: [1: 正しい評価が通ることを確かめる] [2: 件数不一致・順序違い・未知の手・risk範囲外が拒否されるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_validate_detects_contract_violations() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const Move unknown = make_move(1, 1, 1, 2);
    const std::vector<Move> legal{a, b};

    const BadMoveEvaluation good{{make_score(a, 0.1, 1.0), make_score(b, 0.2, 1.0)}};
    validate_evaluation(legal, good);

    auto expect_rejected = [&](const BadMoveEvaluation& evaluation, const std::string& message) {
        bool rejected = false;
        try {
            validate_evaluation(legal, evaluation);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, message);
    };

    // 欠落: 件数が足りない。
    expect_rejected(BadMoveEvaluation{{make_score(a, 0.1, 1.0)}}, "missing move must be rejected");
    // 重複: bが2回並ぶ（件数は合うが順序が一致しない）。
    expect_rejected(BadMoveEvaluation{{make_score(a, 0.1, 1.0), make_score(a, 0.2, 1.0)}},
                    "duplicate move must be rejected");
    // 順序違い。
    expect_rejected(BadMoveEvaluation{{make_score(b, 0.2, 1.0), make_score(a, 0.1, 1.0)}},
                    "reordered moves must be rejected");
    // 未知の手。
    expect_rejected(BadMoveEvaluation{{make_score(a, 0.1, 1.0), make_score(unknown, 0.2, 1.0)}},
                    "unknown move must be rejected");

    BadMoveScore out_of_range = make_score(a, 0.1, 1.0);
    out_of_range.risk = 1.5;
    expect_rejected(BadMoveEvaluation{{out_of_range, make_score(b, 0.2, 1.0)}}, "risk above 1 must be rejected");
}

// {
//   責務: [test_rule_based_hanging_pawn: 着手後に取られる駒がある手のbadnessが駒損に比例することを確かめる],
//   処理: [1: 白飛車が5筋の黒歩を狙う局面を作る] [2: 歩を動かさない王の手は駒損分の badness になり、歩を前に進める手は0になるか確かめる]
//         [3: 局面が変わらないか確かめる] [4: risk と collapse が未計算（nullopt）か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_hanging_pawn() {
    // 黒玉5i・黒歩5f・白飛車9f・白玉5a。白飛車が5fの歩を取れる。
    const Position position = Position::from_sfen("4k4/9/9/9/9/r3P4/9/9/4K4 b - 1");
    const std::string before = position.to_sfen();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);

    RuleBasedBadMoveEvaluator evaluator(10.0);
    const BadMoveEvaluation evaluation = evaluator.evaluate(position, legal);
    validate_evaluation(legal, evaluation);
    require(position.to_sfen() == before, "evaluator must not change the input position");

    bool found_pawn_push = false;
    bool found_king_move = false;
    for (const BadMoveScore& score : evaluation.moves) {
        require(!score.risk.has_value() && !score.collapse.has_value(),
                "reference evaluator leaves risk and collapse unset");
        require(score.confidence == 1.0, "rule-based confidence must be 1");

        if (score.move.from == Square{5, 6}) {
            // 歩を5eへ進めれば、白飛車は取れない。
            require(score.move.to == Square{5, 5} && score.badness == 0.0, "pawn push must not lose material");
            found_pawn_push = true;
        }
        if (score.move.from == Square{5, 9}) {
            // 王を動かしても歩は残り、取られる。歩の価値1を満点10で割った0.1になる。
            require(std::abs(score.badness - 0.1) < 1e-12, "king move must expose the pawn with badness 0.1");
            found_king_move = true;
        }
    }
    require(found_pawn_push && found_king_move, "expected moves were not generated");

    const auto chosen = select_safe_move(evaluation, SafetySelectionConfig{0.5, 0.0});
    require(chosen.has_value() && chosen->from == Square{5, 6}, "safe selection must keep the pawn");
}

// {
//   責務: [test_rule_based_deterministic_and_empty: 同じ入力で同じ結果になり、空の候補では空の結果を返すことを確かめる],
//   処理: [1: 初期局面の合法手を2回評価して比べる] [2: 件数と順序が入力と一致するか確かめる] [3: 空の候補で空の結果を得るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_deterministic_and_empty() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(!legal.empty(), "startpos must have legal moves");

    RuleBasedBadMoveEvaluator evaluator;
    const BadMoveEvaluation first = evaluator.evaluate(position, legal);
    const BadMoveEvaluation second = evaluator.evaluate(position, legal);
    require(first.moves.size() == legal.size(), "one evaluation per legal move is required");
    require(first.moves.size() == second.moves.size(), "repeated evaluation must have the same size");
    for (std::size_t i = 0; i < legal.size(); ++i) {
        require(same_square_move(first.moves[i].move, legal[i]), "output order must match input order");
        require(first.moves[i].badness == second.moves[i].badness, "repeated evaluation must be deterministic");
        // 初手では取り合いが起きないため、守備駒が玉から離れる分だけが badness になる（最大でも1枚分）。
        require(first.moves[i].badness <= 0.125, "startpos first moves must stay safe");
    }

    for (const auto& feature : evaluator.observe(position, legal)) {
        require(feature.material_loss == 0.0 && feature.hanging_increase == 0.0,
                "startpos first moves must not lose material");
    }

    const BadMoveEvaluation empty = evaluator.evaluate(position, std::span<const Move>{});
    require(empty.moves.empty(), "empty candidates must give an empty result");
    require(!select_safe_move(empty, SafetySelectionConfig{}).has_value(), "empty result must give nullopt");
}

// {
//   責務: [test_rule_based_rejects_bad_scale: 駒損の上限価値が正の有限値でなければ拒否することを確かめる],
//   処理: [1: 0・負・NaN・無限大を渡す] [2: すべて invalid_argument になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_rule_based_rejects_bad_scale() {
    const std::vector<double> bad_scales{0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
                                         std::numeric_limits<double>::infinity()};
    for (const double scale : bad_scales) {
        bool rejected = false;
        try {
            RuleBasedBadMoveEvaluator evaluator(scale);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "non-positive or non-finite full_loss_value must be rejected");

        rejected = false;
        try {
            RuleBasedBadMoveEvaluator evaluator(10.0, scale);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "non-positive or non-finite full_exposure_count must be rejected");
    }
}

// {
//   責務: [feature_of: 指定の移動元と行先を持つ手の特徴を観測する],
//   処理: [1: 局面の合法手をすべて観測する] [2: 移動元と行先が一致する特徴を返す],
//   引数: [sfen: 局面] [from: 移動元] [to: 行先],
//   戻り値: [feature: 一致した手の特徴],
//   副作用: [なし],
//   エラー: [一致する合法手が無ければruntime_error]
// }
RuleBasedMoveFeatures feature_of(const std::string& sfen, const Square from, const Square to) {
    const Position position = Position::from_sfen(sfen);
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    for (const auto& feature : RuleBasedBadMoveEvaluator{}.observe(position, legal)) {
        if (feature.move.from == from && feature.move.to == to && !feature.move.promote)
            return feature;
    }
    throw std::runtime_error("expected move is not legal: " + sfen);
}

// {
//   責務: [test_rule_based_king_exposure: 守備駒が玉から離れる手と、玉が利きへ近づく手を露出として数えることを確かめる],
//   処理: [1: 金が玉の隣から離れる手を観測する] [2: 玉が飛の利きの隣へ出る手を観測する] [3: 後手番の対称局面も同じ値になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_king_exposure() {
    // 先手玉5i・金4i。金が3hへ出ると守備駒が1枚減る。
    const auto leave = feature_of("4k4/9/9/9/9/9/9/9/4KG3 b - 1", Square{4, 9}, Square{3, 8});
    require(leave.king_exposure == 1.0, "guard leaving the king must count as exposure");
    require(leave.material_loss == 0.0 && leave.hanging_increase == 0.0, "guard move loses no material");
    // 盤を180度回した後手番の同じ形。
    const auto mirrored = feature_of("3gk4/9/9/9/9/9/9/9/4K4 w - 1", Square{6, 1}, Square{7, 2});
    require(mirrored.king_exposure == leave.king_exposure, "color symmetry must give the same exposure");
    // 後手飛が2aから2筋を支配する。玉が4hから3hへ出ると、隣の2筋の3升が利きの中に入る。
    const auto approach = feature_of("4k2r1/9/9/9/9/9/9/5K3/9 b - 1", Square{4, 8}, Square{3, 8});
    require(approach.king_exposure == 3.0, "king approaching an attacked file must count attacked squares");
}

// {
//   責務: [test_rule_based_hanging_increase: 動かした駒以外が取られ得るようになる手を検出し、王手中でも観測できることを確かめる],
//   処理: [1: 飛の利きを止めている歩の後ろの銀がある局面を観測する] [2: 王手中の局面を例外なく観測する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_hanging_increase() {
    // 後手飛9f、先手歩5f、先手銀1f。歩が5eへ進むと銀が取られ得る。
    const auto opened = feature_of("4k4/9/9/9/9/r3P3S/9/9/4K4 b - 1", Square{5, 6}, Square{5, 5});
    // 歩1が安全になり銀5が取られ得るので、増加分は4。
    require(opened.hanging_increase == 4.0, "discovered attack must increase hanging value");
    require(opened.material_loss == 5.0, "the silver can be captured next");
    // 王手中の局面（後手飛5e）。玉を横へ逃げる手を観測できる。
    const auto evade = feature_of("4k4/9/9/9/4r4/9/9/9/4K4 b - 1", Square{5, 9}, Square{4, 9});
    require(evade.material_loss == 0.0 && evade.king_exposure == 0.0, "evasion must be safe");
}

// {
//   責務: [test_rule_based_sacrifice_and_all_unsafe: 犠牲の攻めも駒損として数え、全手が危険でも least-bad を返すことを確かめる],
//   処理: [1: 飛で守られた歩を取る王手の特徴を観測する] [2: その手と同じ駒損の手だけを候補にして評価する]
//         [3: すべて閾値以上でも badness 最小の手が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_sacrifice_and_all_unsafe() {
    // 後手玉5a・後手歩5b、先手飛5e。飛が5bの歩を取る王手は、玉に取り返される犠牲になる。
    const Position position = Position::from_sfen("4k4/4p4/9/9/4R4/9/9/9/K8 b - 1");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    std::vector<Move> candidates;
    for (const Move& move : legal) {
        // 成らない5bの歩取りと、取り返される位置の5cへの移動を候補にする。
        if (move.from == Square{5, 5} && !move.promote && move.to.file == 5 && (move.to.rank == 2 || move.to.rank == 3))
            candidates.push_back(move);
    }
    require(candidates.size() == 2, "sacrifice candidates must be legal");

    const RuleBasedBadMoveEvaluator evaluator;
    for (const auto& feature : evaluator.observe(position, candidates))
        require(feature.material_loss == 10.0, "a sacrificed rook must be observed as material loss");

    const BadMoveEvaluation evaluation = evaluator.evaluate(position, candidates);
    validate_evaluation(candidates, evaluation);
    for (const BadMoveScore& score : evaluation.moves)
        require(score.badness == 1.0, "both rook moves must be unsafe");
    const auto chosen = select_safe_move(evaluation, SafetySelectionConfig{});
    require(chosen.has_value() && same_square_move(*chosen, candidates.front()),
            "all-unsafe must still return the first least-bad move");
}

} // namespace

int main() {
    try {
        test_safe_picks_min_badness();
        test_all_unsafe_returns_least_bad();
        test_tie_keeps_first();
        test_low_confidence_excluded();
        test_all_low_confidence_returns_nullopt();
        test_empty_returns_nullopt();
        test_invalid_values_rejected();
        test_validate_detects_contract_violations();
        test_rule_based_hanging_pawn();
        test_rule_based_deterministic_and_empty();
        test_rule_based_rejects_bad_scale();
        test_rule_based_king_exposure();
        test_rule_based_hanging_increase();
        test_rule_based_sacrifice_and_all_unsafe();
    } catch (const std::exception& error) {
        std::cerr << "bad_move_evaluator_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
