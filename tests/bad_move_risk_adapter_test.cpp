#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/risk_search/bad_move_risk_adapter.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move::same_move;
using kadoka::risk_search::apply_bad_move_risk;
using kadoka::risk_search::CvarStrategy;
using kadoka::risk_search::RiskSearchStrategy;
using kadoka::risk_search::WorstCaseStrategy;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"near": "2つの浮動小数が許容誤差内で等しいかを判定する"},
  "処理": ["1: 差の絶対値を許容誤差と比べる"],
  "引数": {"lhs": "比較値", "rhs": "比較値"},
  "戻り値": {"same": "許容誤差内なら true"}
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

/* {
  "責務": {"make_move": "行先と移動元で区別できる盤上の指し手を作る"},
  "処理": ["1: 移動元と行先を設定する"],
  "引数": {"from_file": "移動元の筋", "from_rank": "移動元の段", "to_file": "行先の筋", "to_rank": "行先の段"},
  "戻り値": {"move": "作った指し手"}
} */
Move make_move(const std::uint8_t from_file, const std::uint8_t from_rank, const std::uint8_t to_file,
               const std::uint8_t to_rank) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    return move;
}

/* {
  "責務": {"make_score": "指定の badness と confidence を持つ BadMoveScore を作る"},
  "処理": ["1: 手と評価値を設定し risk と collapse は未計算にする"],
  "引数": {"move": "評価対象の手", "badness": "悪さ", "confidence": "信頼度"},
  "戻り値": {"score": "作った評価"}
} */
BadMoveScore make_score(const Move& move, const double badness, const double confidence) {
    BadMoveScore score;
    score.move = move;
    score.badness = badness;
    score.confidence = confidence;
    return score;
}

/* {
  "責務": {"test_length_one_matches_badness": "長さ1の列で worst-case と CVaR が badness × full_loss_value と一致し、risk が badness になることを確かめる"},
  "処理": [
    "1: badness を変えた評価を作る",
    "2: 最悪ケース・CVaR（alpha 0.5 と 1）で risk を求める",
    "3: 各 risk が badness と一致するか確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "不一致のとき"}
} */
void test_length_one_matches_badness() {
    BadMoveEvaluation evaluation;
    const std::vector<double> badness_values{0.0, 0.25, 0.8, 1.0};
    for (std::size_t i = 0; i < badness_values.size(); ++i)
        evaluation.moves.push_back(
            make_score(make_move(7, 7, 7, static_cast<std::uint8_t>(i + 1)), badness_values[i], 0.5));

    const WorstCaseStrategy worst;
    const CvarStrategy half(0.5);
    const CvarStrategy whole(1.0);
    const std::vector<const RiskSearchStrategy*> strategies{&worst, &half, &whole};
    for (const RiskSearchStrategy* strategy : strategies) {
        const BadMoveEvaluation out = apply_bad_move_risk(*strategy, evaluation, 10.0);
        require(out.moves.size() == badness_values.size(), "risk output must keep the input count");
        for (std::size_t i = 0; i < out.moves.size(); ++i) {
            require(out.moves[i].risk.has_value(), "risk must be set");
            require(near(*out.moves[i].risk, badness_values[i]), "length-one risk must equal badness");
        }
    }
}

/* {
  "責務": {"test_order_and_range_preserved": "件数と順序を保ち、risk が [0, 1] に収まり、confidence と badness が変わらないことを確かめる"},
  "処理": [
    "1: 異なる手を3件評価する",
    "2: 集約して出力を得る",
    "3: 件数・順序・値域・入力値の保存を確かめる",
    "4: 空の入力が空の出力になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "不一致のとき"}
} */
void test_order_and_range_preserved() {
    BadMoveEvaluation evaluation;
    evaluation.moves.push_back(make_score(make_move(1, 1, 2, 2), 0.3, 0.9));
    evaluation.moves.push_back(make_score(make_move(3, 3, 4, 4), 0.9, 0.2));
    evaluation.moves.push_back(make_score(make_move(5, 5, 6, 6), 0.1, 1.0));

    const WorstCaseStrategy worst;
    const BadMoveEvaluation out = apply_bad_move_risk(worst, evaluation, 10.0);
    require(out.moves.size() == evaluation.moves.size(), "risk output must have the same count");
    for (std::size_t i = 0; i < out.moves.size(); ++i) {
        const BadMoveScore& in_score = evaluation.moves[i];
        const BadMoveScore& out_score = out.moves[i];
        require(same_move(out_score.move, in_score.move), "risk output must keep the input order");
        require(near(out_score.badness, in_score.badness), "badness must be kept");
        require(near(out_score.confidence, in_score.confidence), "confidence must be kept");
        require(out_score.risk.has_value(), "risk must be set");
        require(*out_score.risk >= 0.0 && *out_score.risk <= 1.0, "risk must be within [0, 1]");
    }

    const BadMoveEvaluation empty = apply_bad_move_risk(worst, BadMoveEvaluation{}, 10.0);
    require(empty.moves.empty(), "empty evaluation must give an empty output");
}

/* {
  "責務": {"expect_invalid": "関数が invalid_argument を送出することを確かめる"},
  "処理": ["1: 関数を実行する", "2: invalid_argument が出ればtrueを返す"],
  "引数": {"action": "実行する処理"},
  "戻り値": {"thrown": "invalid_argument が送出されたら true"}
} */
template <typename Action> bool expect_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {"test_invalid_inputs_rejected": "full_loss_value と badness の不正値が invalid_argument で拒否されることを確かめる"},
  "処理": [
    "1: full_loss_value が 0・負・非有限の場合を確かめる",
    "2: badness が範囲外・非有限の場合を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "拒否されなかったとき"}
} */
void test_invalid_inputs_rejected() {
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const WorstCaseStrategy worst;

    BadMoveEvaluation valid;
    valid.moves.push_back(make_score(make_move(1, 1, 2, 2), 0.5, 1.0));

    require(expect_invalid([&] { (void)apply_bad_move_risk(worst, valid, 0.0); }),
            "zero full_loss_value must be rejected");
    require(expect_invalid([&] { (void)apply_bad_move_risk(worst, valid, -1.0); }),
            "negative full_loss_value must be rejected");
    require(expect_invalid([&] { (void)apply_bad_move_risk(worst, valid, nan); }),
            "NaN full_loss_value must be rejected");
    require(expect_invalid([&] { (void)apply_bad_move_risk(worst, valid, inf); }),
            "infinite full_loss_value must be rejected");

    const std::vector<double> bad_badness{-0.1, 1.1, nan, inf, -inf};
    for (const double badness : bad_badness) {
        BadMoveEvaluation bad;
        bad.moves.push_back(make_score(make_move(1, 1, 2, 2), badness, 1.0));
        require(expect_invalid([&] { (void)apply_bad_move_risk(worst, bad, 10.0); }),
                "badness outside [0, 1] or non-finite must be rejected");
    }
}

} /* namespace */

int main() {
    try {
        test_length_one_matches_badness();
        test_order_and_range_preserved();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "bad_move_risk_adapter_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
