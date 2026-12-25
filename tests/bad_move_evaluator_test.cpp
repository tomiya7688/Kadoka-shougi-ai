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
//   責務: [test_validate_rejects_invalid_risk_collapse: risk と collapse の NaN・無限大・負値・1超を検出することを確かめる],
//   処理: [1: 有効な risk と collapse の評価が通ることを確かめる] [2: 不正な risk と collapse を1つずつ入れて拒否されるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_validate_rejects_invalid_risk_collapse() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const std::vector<Move> legal{a, b};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    BadMoveScore valid = make_score(a, 0.1, 1.0);
    valid.risk = 0.0;
    valid.collapse = 1.0;
    validate_evaluation(legal, BadMoveEvaluation{{valid, make_score(b, 0.2, 1.0)}});

    const std::vector<double> bad_values{nan, inf, -0.1, 1.1};
    for (const double value : bad_values) {
        for (const bool use_risk : {true, false}) {
            BadMoveScore broken = make_score(a, 0.1, 1.0);
            if (use_risk)
                broken.risk = value;
            else
                broken.collapse = value;

            bool rejected = false;
            try {
                validate_evaluation(legal, BadMoveEvaluation{{broken, make_score(b, 0.2, 1.0)}});
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            require(rejected, use_risk ? "invalid risk must be rejected" : "invalid collapse must be rejected");
        }
    }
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
        // 初期局面の初手では取り合いが起きないため、どの手も駒損は無い。
        require(first.moves[i].badness == 0.0, "startpos first moves must not lose material");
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
    }
}

// {
//   責務: [mirror_move: 盤を180度回転し先後を入れ替えた局面で、同じ手が写す先の指し手を作る],
//   処理: [1: 移動元があれば各座標を 10 から引いて写す] [2: 行先も同様に写す] [3: 打ち駒と成りの情報はそのまま残す],
//   引数: [move: 写す元の指し手],
//   戻り値: [mirrored: 写した指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move mirror_move(const Move& move) {
    Move mirrored = move;
    if (move.from.has_value()) {
        mirrored.from =
            Square{static_cast<std::uint8_t>(10 - move.from->file), static_cast<std::uint8_t>(10 - move.from->rank)};
    }
    mirrored.to = Square{static_cast<std::uint8_t>(10 - move.to.file), static_cast<std::uint8_t>(10 - move.to.rank)};
    return mirrored;
}

// {
//   責務: [test_rule_based_color_flip_symmetry: 先後を入れ替えた同形の局面で、参照評価器の badness が一致することを確かめる],
//   処理: [1: 原局面と180度回転・先後入替の局面の合法手数が一致するか確かめる] [2: 各合法手を写した手の badness が一致するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_color_flip_symmetry() {
    // 原局面（黒番）と、盤を180度回転して先後を入れ替えた局面（白番）は、同じ駒損になるはず。
    const Position original = Position::from_sfen("4k4/9/9/9/9/r3P4/9/9/4K4 b - 1");
    const Position mirrored = Position::from_sfen("4k4/9/9/4p3R/9/9/9/9/4K4 w - 1");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(original);
    const std::vector<Move> legal_mirrored = kadoka::shogi::generate_legal_moves(mirrored);
    require(!legal.empty() && legal.size() == legal_mirrored.size(),
            "color-flipped position must have the same number of legal moves");

    RuleBasedBadMoveEvaluator evaluator(10.0);
    const BadMoveEvaluation evaluation = evaluator.evaluate(original, legal);
    const BadMoveEvaluation evaluation_mirrored = evaluator.evaluate(mirrored, legal_mirrored);
    validate_evaluation(legal, evaluation);
    validate_evaluation(legal_mirrored, evaluation_mirrored);

    for (const BadMoveScore& score : evaluation.moves) {
        const Move target = mirror_move(score.move);
        bool found = false;
        for (const BadMoveScore& mirrored_score : evaluation_mirrored.moves) {
            if (same_square_move(mirrored_score.move, target)) {
                require(mirrored_score.badness == score.badness, "color-flipped move must have the same badness");
                found = true;
                break;
            }
        }
        require(found, "color-flipped legal move must exist");
    }
}

// {
//   責務: [test_rule_based_sacrifice_fixture: 駒を無償で差し出す犠牲の手が駒損として現れ、安全手選択では選ばれないことを確かめる],
//   処理: [1: 白飛車5aと黒飛車5iが同じ筋で向かい合う局面を作る] [2: 黒飛車を5筋で動かす手は駒損10（badness 1）になるか確かめる]
//         [3: 5aの取りと9段目の横移動は駒損0になるか確かめる] [4: 安全手選択が犠牲の手を選ばないか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_sacrifice_fixture() {
    // 白飛車5aと黒飛車5iが同じ筋で向かい合う。黒飛車を5b〜5hへ動かすと白飛車に取られる。
    const Position position = Position::from_sfen("4r3k/9/9/9/9/9/9/9/K3R4 b - 1");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);

    RuleBasedBadMoveEvaluator evaluator(10.0);
    const BadMoveEvaluation evaluation = evaluator.evaluate(position, legal);
    validate_evaluation(legal, evaluation);

    bool found_sacrifice = false;
    bool found_capture = false;
    bool found_safe_slide = false;
    for (const BadMoveScore& score : evaluation.moves) {
        if (score.move.from != Square{5, 9}) {
            continue;
        }
        if (score.move.to == Square{5, 1}) {
            // 黒飛車で白飛車を取る手は、取り返されないので駒損は無い。
            require(score.badness == 0.0, "capturing the enemy rook must not lose material");
            found_capture = true;
        } else if (score.move.to.file == 5) {
            // 5b〜5hへ動かした黒飛車は白飛車に取られる。駒損10を満点10で割って badness は 1.0。
            require(std::abs(score.badness - 1.0) < 1e-12, "rook moved along file 5 must be captured");
            found_sacrifice = true;
        } else if (score.move.to.rank == 9) {
            // 9段目の横移動は、白飛車の利きから外れるので駒損は無い。
            require(score.badness == 0.0, "rook slide on rank 9 must not lose material");
            found_safe_slide = true;
        }
    }
    require(found_sacrifice && found_capture && found_safe_slide, "expected rook moves were not generated");

    // 安全候補（badness < 0.5）の中で badness 最小の手を選ぶ。黒飛車を捨てる手は選ばれない。
    const auto chosen = select_safe_move(evaluation, SafetySelectionConfig{0.5, 0.0});
    require(chosen.has_value(), "a safe move must exist");
    require(!(chosen->from == Square{5, 9} && chosen->to.file == 5 && chosen->to.rank != 1),
            "the sacrifice move must not be chosen");
}

// {
//   責務: [test_rule_based_terminal_position: 詰みの局面では合法手も評価も無く、安全手も nullopt になることを確かめる],
//   処理: [1: 白玉5aが王手されて逃げ場が無い局面を作る] [2: 合法手が無いことを確かめる] [3: 空の結果と nullopt になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_rule_based_terminal_position() {
    // 白番の玉5aが、黒飛車1aの王手と黒金5b・黒歩5cで詰んでいる。
    const Position position = Position::from_sfen("4k3R/4G4/4P4/9/9/9/9/9/K8 w - 1");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(legal.empty(), "checkmated position must have no legal moves");

    RuleBasedBadMoveEvaluator evaluator;
    const BadMoveEvaluation evaluation = evaluator.evaluate(position, legal);
    validate_evaluation(legal, evaluation);
    require(evaluation.moves.empty(), "terminal position must give an empty result");
    require(!select_safe_move(evaluation, SafetySelectionConfig{}).has_value(), "terminal position must give nullopt");
}

// {
//   責務: [test_risk_from_utility: 効用から risk への換算の境界値と、範囲外・非有限値の拒否を確かめる],
//   処理: [1: 上端は 0、下端は 1、中点は 0.5 になるか確かめる] [2: 範囲外・非有限・不正な範囲を拒否するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_risk_from_utility() {
    require(kadoka::bad_move::risk_from_utility(10.0, 0.0, 10.0) == 0.0, "highest utility must give risk 0");
    require(kadoka::bad_move::risk_from_utility(0.0, 0.0, 10.0) == 1.0, "lowest utility must give risk 1");
    require(kadoka::bad_move::risk_from_utility(5.0, 0.0, 10.0) == 0.5, "midpoint utility must give risk 0.5");
    require(kadoka::bad_move::risk_from_utility(2.5, 0.0, 10.0) == 0.75, "utility 2.5 must give risk 0.75");

    // 範囲外・非有限・不正な範囲は黙って丸めず拒否する。
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const struct {
        double utility;
        double lowest;
        double highest;
    } rejected_cases[] = {
        {nan, 0.0, 10.0},  {inf, 0.0, 10.0},  {-0.1, 0.0, 10.0}, {10.1, 0.0, 10.0},
        {5.0, 10.0, 10.0}, {5.0, 10.0, 0.0},  {5.0, nan, 10.0},  {5.0, 0.0, inf},
    };
    for (const auto& item : rejected_cases) {
        bool rejected = false;
        try {
            static_cast<void>(kadoka::bad_move::risk_from_utility(item.utility, item.lowest, item.highest));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid risk conversion input must be rejected");
    }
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
        test_validate_rejects_invalid_risk_collapse();
        test_rule_based_hanging_pawn();
        test_rule_based_deterministic_and_empty();
        test_rule_based_rejects_bad_scale();
        test_rule_based_color_flip_symmetry();
        test_rule_based_sacrifice_fixture();
        test_rule_based_terminal_position();
        test_risk_from_utility();
    } catch (const std::exception& error) {
        std::cerr << "bad_move_evaluator_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
