#include "kadoka/bad_move/random_avoid.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::bad_move::avoid_strength_name;
using kadoka::bad_move::avoid_threshold;
using kadoka::bad_move::AvoidStrength;
using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move::RandomAvoidSelector;
using kadoka::bad_move::same_move;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "1: 条件が偽なら例外を送出する",
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "make_move: 移動元と行先を指定した盤上の指し手を作る",
  "処理": "1: 移動元と行先を設定する",
  "引数": {"from_file": "移動元の筋", "from_rank": "移動元の段", "to_file": "行先の筋", "to_rank": "行先の段"},
  "戻り値": "作った指し手",
  "副作用": "なし",
  "エラー": "なし"
} */
Move make_move(const std::uint8_t from_file, const std::uint8_t from_rank, const std::uint8_t to_file,
               const std::uint8_t to_rank) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    return move;
}

/* {
  "責務": "make_score: 指定の badness と confidence を持つ評価を作る",
  "処理": "1: badness と confidence を設定し、risk と collapse は未計算にする",
  "引数": {"move": "評価対象の手", "badness": "悪さ", "confidence": "信頼度"},
  "戻り値": "作った評価",
  "副作用": "なし",
  "エラー": "なし"
} */
BadMoveScore make_score(const Move& move, const double badness, const double confidence) {
    BadMoveScore score;
    score.move = move;
    score.badness = badness;
    score.confidence = confidence;
    return score;
}

/* {
  "責務": "make_fixture: 閾値の境界をまたぐ既知の評価列を作る",
  "処理": "1: 安全（0.0・0.3）、境界ちょうど（0.5）、危険（0.6・0.9）の順に並べる",
  "引数": {},
  "戻り値": "評価の列（入力の順序は 0.0, 0.3, 0.5, 0.6, 0.9）",
  "副作用": "なし",
  "エラー": "なし"
} */
BadMoveEvaluation make_fixture() {
    BadMoveEvaluation evaluation;
    evaluation.moves.push_back(make_score(make_move(7, 7, 7, 6), 0.0, 1.0));
    evaluation.moves.push_back(make_score(make_move(2, 7, 2, 6), 0.3, 1.0));
    evaluation.moves.push_back(make_score(make_move(3, 7, 3, 6), 0.5, 1.0));
    evaluation.moves.push_back(make_score(make_move(4, 7, 4, 6), 0.6, 1.0));
    evaluation.moves.push_back(make_score(make_move(5, 7, 5, 6), 0.9, 1.0));
    return evaluation;
}

/* {
  "責務": "test_presets: 強度ごとの閾値と表示名が、loose > standard > strict の順で定義されていることを確かめる",
  "処理": "1: 3段階の閾値を比べる 2: 表示名を確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_presets() {
    require(avoid_threshold(AvoidStrength::loose) > avoid_threshold(AvoidStrength::standard),
            "loose must be looser than standard");
    require(avoid_threshold(AvoidStrength::standard) > avoid_threshold(AvoidStrength::strict),
            "standard must be looser than strict");
    require(avoid_threshold(AvoidStrength::standard) == 0.5,
            "standard threshold must match SafetySelectionConfig default");
    require(avoid_strength_name(AvoidStrength::loose) == "loose", "loose name");
    require(avoid_strength_name(AvoidStrength::standard) == "standard", "standard name");
    require(avoid_strength_name(AvoidStrength::strict) == "strict", "strict name");
}

/* {
  "責務": "test_safe_pool_only: 閾値未満の手だけが選ばれ、閾値ちょうどや危険な手は選ばれないことを確かめる",
  "処理": "1: standard（閾値0.5）で多数回抽選する 2: 選ばれた手が安全候補（0.0・0.3）だけであることを確かめる 3: 両方が現れることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_safe_pool_only() {
    const BadMoveEvaluation evaluation = make_fixture();
    RandomAvoidSelector selector(AvoidStrength::standard, 42);
    bool saw_first = false;
    bool saw_second = false;
    for (int trial = 0; trial < 400; ++trial) {
        const auto choice = selector.select(evaluation);
        require(choice.has_value(), "safe pool must produce a move");
        require(choice->candidate_count == 2, "standard threshold must leave 2 safe candidates");
        require(!choice->least_bad_fallback, "fallback must not run when safe candidates exist");
        if (same_move(choice->move, evaluation.moves[0].move))
            saw_first = true;
        else if (same_move(choice->move, evaluation.moves[1].move))
            saw_second = true;
        else
            throw std::runtime_error("selected a blunder outside the safe pool");
    }
    require(saw_first && saw_second, "uniform draw over 400 trials must hit both safe moves");
}

/* {
  "責務": "test_strictness_changes_pool: 強度を変えると安全候補の件数が変わることを確かめる",
  "処理": "1: loose・standard・strict で候補件数を比べる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_strictness_changes_pool() {
    const BadMoveEvaluation evaluation = make_fixture();
    RandomAvoidSelector loose(AvoidStrength::loose, 1);
    RandomAvoidSelector standard(AvoidStrength::standard, 1);
    RandomAvoidSelector strict(AvoidStrength::strict, 1);
    /* 閾値 0.9 未満は 0.0・0.3・0.5・0.6 の4件、0.5 未満は2件、0.1 未満は1件。 */
    require(loose.select(evaluation)->candidate_count == 4, "loose must keep 4 safe candidates");
    require(standard.select(evaluation)->candidate_count == 2, "standard must keep 2 safe candidates");
    require(strict.select(evaluation)->candidate_count == 1, "strict must keep 1 safe candidate");
    require(strict.threshold() == 0.1, "strict threshold must be reported");
}

/* {
  "責務": "test_strict_boundary_excludes_one_point: strict では駒損1点（badness 0.1）が悪手として除外されることを確かめる",
  "処理": "1: badness 0.1 の手と 0.0 の手だけの評価を作る 2: strict で 0.0 の手だけが選ばれることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_strict_boundary_excludes_one_point() {
    BadMoveEvaluation evaluation;
    evaluation.moves.push_back(make_score(make_move(1, 7, 1, 6), 0.1, 1.0));
    evaluation.moves.push_back(make_score(make_move(9, 7, 9, 6), 0.0, 1.0));
    RandomAvoidSelector selector(AvoidStrength::strict, 7);
    for (int trial = 0; trial < 50; ++trial) {
        const auto choice = selector.select(evaluation);
        require(choice.has_value() && same_move(choice->move, evaluation.moves[1].move),
                "strict must exclude badness 0.1 (one point of material)");
    }
}

/* {
  "責務": "test_least_bad_fallback: 安全候補が無い時は badness 最小の手を選び、同点は入力で先の手を選ぶことを確かめる",
  "処理": "1: 全手が閾値以上の評価で選ぶ 2: 最小の手が返ることを確かめる 3: 同点の場合に先の手が返ることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_least_bad_fallback() {
    BadMoveEvaluation evaluation;
    evaluation.moves.push_back(make_score(make_move(1, 7, 1, 6), 0.8, 1.0));
    evaluation.moves.push_back(make_score(make_move(2, 7, 2, 6), 0.6, 1.0));
    evaluation.moves.push_back(make_score(make_move(3, 7, 3, 6), 0.7, 1.0));
    RandomAvoidSelector selector(AvoidStrength::standard, 3);
    const auto choice = selector.select(evaluation);
    require(choice.has_value(), "fallback must produce a move");
    require(choice->least_bad_fallback, "all-blunder input must use least-bad fallback");
    require(choice->candidate_count == 0, "fallback must report zero safe candidates");
    require(same_move(choice->move, evaluation.moves[1].move), "fallback must pick the minimum badness");

    BadMoveEvaluation tie;
    tie.moves.push_back(make_score(make_move(4, 7, 4, 6), 0.9, 1.0));
    tie.moves.push_back(make_score(make_move(5, 7, 5, 6), 0.9, 1.0));
    const auto tie_choice = selector.select(tie);
    require(tie_choice.has_value() && same_move(tie_choice->move, tie.moves[0].move),
            "least-bad tie must keep the first move in input order");
}

/* {
  "責務": "test_zero_threshold_is_all_fallback: 閾値0では badness 0 の手も安全とみなさず、least-bad に落ちることを確かめる",
  "処理": "1: 閾値0の選択器で評価を渡す 2: fallback が使われることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_zero_threshold_is_all_fallback() {
    BadMoveEvaluation evaluation;
    evaluation.moves.push_back(make_score(make_move(1, 7, 1, 6), 0.0, 1.0));
    RandomAvoidSelector selector(0.0, 5);
    const auto choice = selector.select(evaluation);
    require(choice.has_value() && choice->least_bad_fallback, "threshold 0 must leave no safe candidates");
}

/* {
  "責務": "test_seed_reproducible: 同じ seed と同じ入力列なら同じ手の列になり、別の seed では列が変わることを確かめる",
  "処理": "1: 同じ seed の2つの選択器で同じ入力を抽選して比べる 2: 別 seed の列と比べて違いを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_seed_reproducible() {
    const BadMoveEvaluation evaluation = make_fixture();
    RandomAvoidSelector first(AvoidStrength::loose, 2026);
    RandomAvoidSelector second(AvoidStrength::loose, 2026);
    RandomAvoidSelector other(AvoidStrength::loose, 2027);
    bool differs = false;
    for (int trial = 0; trial < 64; ++trial) {
        const auto a = first.select(evaluation);
        const auto b = second.select(evaluation);
        const auto c = other.select(evaluation);
        require(a.has_value() && b.has_value() && c.has_value(), "seeded draws must produce moves");
        require(same_move(a->move, b->move), "same seed must reproduce the same move sequence");
        if (!same_move(a->move, c->move))
            differs = true;
    }
    require(differs, "different seeds must eventually produce a different sequence");
}

/* {
  "責務": "test_empty_returns_nullopt: 候補が空なら nullopt を返すことを確かめる",
  "処理": "1: 空の評価で選ぶ",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_empty_returns_nullopt() {
    RandomAvoidSelector selector(AvoidStrength::standard, 1);
    require(!selector.select(BadMoveEvaluation{}).has_value(), "empty evaluation must return nullopt");
}

/* {
  "責務": "test_invalid_inputs_rejected: 閾値と評価の不正な値（非有限・範囲外）を拒否することを確かめる",
  "処理": "1: 閾値の不正値をコンストラクタで拒否する 2: badness と confidence の不正値を select で拒否する",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ std::runtime_error"
} */
void test_invalid_inputs_rejected() {
    const double bad_thresholds[] = {-0.1, 1.1, std::numeric_limits<double>::quiet_NaN(),
                                     std::numeric_limits<double>::infinity()};
    for (const double threshold : bad_thresholds) {
        bool rejected = false;
        try {
            static_cast<void>(RandomAvoidSelector(threshold, 1));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "out-of-range or non-finite threshold must be rejected");
    }

    const double bad_values[] = {-0.1, 1.5, std::numeric_limits<double>::quiet_NaN()};
    for (const double value : bad_values) {
        RandomAvoidSelector selector(AvoidStrength::standard, 1);
        BadMoveEvaluation badness_case;
        badness_case.moves.push_back(make_score(make_move(1, 7, 1, 6), value, 1.0));
        bool rejected = false;
        try {
            static_cast<void>(selector.select(badness_case));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid badness must be rejected");

        BadMoveEvaluation confidence_case;
        confidence_case.moves.push_back(make_score(make_move(1, 7, 1, 6), 0.0, value));
        rejected = false;
        try {
            static_cast<void>(selector.select(confidence_case));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid confidence must be rejected");
    }
}

} /* namespace */

int main() {
    try {
        test_presets();
        test_safe_pool_only();
        test_strictness_changes_pool();
        test_strict_boundary_excludes_one_point();
        test_least_bad_fallback();
        test_zero_threshold_is_all_fallback();
        test_seed_reproducible();
        test_empty_returns_nullopt();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "random_avoid_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
