#include "kadoka/lexicographic/lexicographic_objective.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::lexicographic::choose_lexicographic;
using kadoka::lexicographic::is_equivalent;
using kadoka::lexicographic::LexicographicConfig;
using kadoka::lexicographic::LexicographicDecision;
using kadoka::lexicographic::ObjectiveCandidate;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "期待条件が偽の時" },
  "補足": []
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "make_move": "行先と移動元で区別できる盤上の指し手を作る" },
  "処理": ["移動元と行先を設定する"],
  "引数": {
    "from_file": "移動元の筋",
    "from_rank": "移動元の段",
    "to_file": "行先の筋",
    "to_rank": "行先の段"
  },
  "戻り値": { "move": "作った指し手" },
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
Move make_move(const std::uint8_t from_file, const std::uint8_t from_rank, const std::uint8_t to_file,
               const std::uint8_t to_rank) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    return move;
}

/*
{
  "責務": { "make_candidate": "3段の入力値を持つ候補を作る" },
  "処理": ["各値を候補へ設定する"],
  "引数": {
    "move": "評価対象の手",
    "loss_risk": "負けに近い危険の度合い",
    "win_value": "勝ちへ近い度合い",
    "opponent_pressure": "相手への判断要求の度合い",
    "uncertainty": "不確かさ"
  },
  "戻り値": { "candidate": "作った候補" },
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
ObjectiveCandidate make_candidate(const Move& move, const double loss_risk, const double win_value,
                                  const double opponent_pressure, const double uncertainty) {
    ObjectiveCandidate candidate;
    candidate.move = move;
    candidate.loss_risk = loss_risk;
    candidate.win_value = win_value;
    candidate.opponent_pressure = opponent_pressure;
    candidate.uncertainty = uncertainty;
    return candidate;
}

/*
{
  "責務": { "same_square_move": "選ばれた手が期待する移動元と行先かを判定する" },
  "処理": ["移動元と行先を比べる"],
  "引数": {
    "move": "判定する手",
    "expected": "期待する手"
  },
  "戻り値": { "same": "移動元と行先が同じなら true" },
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
bool same_square_move(const Move& move, const Move& expected) {
    return move.from == expected.from && move.to == expected.to;
}

/*
{
  "責務": { "test_lexicographic_beats_weighted_sum": "重み付き和では危険手が勝つ場面で、辞書順が上位の安全性を守ることを確かめる" },
  "処理": [
    "安全で勝ちは平凡な手 A と、危険だが勝ちと判断要求が高い手 B を作る",
    "辞書順の選択が A を返すことを確かめる",
    "同じ値の重み付き和（-loss + win + pressure）では B が選ばれることを確かめ、辞書順との差を示す"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": ["B の loss は安全閾値 0.5 未満だが同等の幅 0.05 の外にあるため、勝ちの段に進まない"]
}
*/
void test_lexicographic_beats_weighted_sum() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const std::vector<ObjectiveCandidate> candidates{
        make_candidate(a, 0.0, 0.4, 0.1, 0.0),
        make_candidate(b, 0.3, 1.0, 1.0, 0.0),
    };
    const auto decision = choose_lexicographic(candidates, LexicographicConfig{});
    require(decision.has_value() && decision->index == 0, "lexicographic must keep the safest move first");
    require(!decision->least_bad && decision->loss_set_size == 1, "B must be outside the loss equivalence");

    // 同じ値の重み付き和では B が勝つ（辞書順と結果が異なることの確認）
    const double weighted_a = 0.0 + 0.4 + 0.1;
    const double weighted_b = -0.3 + 1.0 + 1.0;
    require(weighted_b > weighted_a, "weighted sum must prefer the risky move for this fixture");
}

/*
{
  "責務": { "test_win_stage_among_equivalent": "負けにくさが同等の候補の中では勝ちへの度合いが選ばれ、同等の幅の外の候補は除外されることを確かめる" },
  "処理": [
    "最も安全な A と、幅 0.25 の範囲内の B と、幅の外の C を作る",
    "B が A と同等として残り、勝ちの段で B が選ばれることを確かめる",
    "C が負けにくさの段で除外されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": ["同等の幅は epsilon = 0.25 と不確かさ 0 で決めるため、境界の値は 2 進数で正確に表せる"]
}
*/
void test_win_stage_among_equivalent() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const Move c = make_move(3, 7, 3, 6);
    const std::vector<ObjectiveCandidate> candidates{
        make_candidate(a, 0.0, 0.2, 0.9, 0.0),
        make_candidate(b, 0.25, 0.75, 0.1, 0.0),
        make_candidate(c, 0.375, 1.0, 1.0, 0.0),
    };
    LexicographicConfig config;
    config.epsilon = 0.25;
    const auto decision = choose_lexicographic(candidates, config);
    require(decision.has_value() && decision->index == 1, "win stage must pick the winning equivalent move");
    require(decision->loss_set_size == 2, "move outside the epsilon band must be excluded at the loss stage");
    require(decision->win_set_size == 1, "win set must keep only the winning candidate here");
}

/*
{
  "責務": { "test_pressure_stage_and_tie": "勝ちが同等なら相手への判断要求が選ばれ、すべて同じなら入力順で先の手が選ばれることを確かめる" },
  "処理": [
    "勝ちと負けにくさが同じで判断要求だけ違う2手を作り、要求の高い手が選ばれることを確かめる",
    "すべての値が同じ2手を作り、先頭の手が選ばれることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
void test_pressure_stage_and_tie() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const std::vector<ObjectiveCandidate> pressure{
        make_candidate(a, 0.0, 0.5, 0.3, 0.0),
        make_candidate(b, 0.0, 0.5, 0.7, 0.0),
    };
    const auto chosen = choose_lexicographic(pressure, LexicographicConfig{});
    require(chosen.has_value() && chosen->index == 1, "pressure stage must pick the higher opponent pressure");
    require(chosen->win_set_size == 2, "both moves must remain in the win set");

    const std::vector<ObjectiveCandidate> tie{
        make_candidate(a, 0.0, 0.5, 0.5, 0.0),
        make_candidate(b, 0.0, 0.5, 0.5, 0.0),
    };
    const auto first = choose_lexicographic(tie, LexicographicConfig{});
    require(first.has_value() && first->index == 0 && same_square_move(first->move, a),
            "a full tie must keep the earlier move");
}

/*
{
  "責務": { "test_uncertainty_widens_equivalence": "不確かさが大きい候補は同等とみなされ、重みを 0 にすると同等とみなされないことを確かめる" },
  "処理": [
    "不確かさの大きい B が A と同等になる設定で、判断要求の高い B が選ばれることを確かめる",
    "不確かさの重みを 0 にすると B が除外され、A が選ばれることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
void test_uncertainty_widens_equivalence() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const std::vector<ObjectiveCandidate> candidates{
        make_candidate(a, 0.0, 0.4, 0.1, 0.0),
        make_candidate(b, 0.25, 0.9, 0.8, 0.5),
    };
    const auto widened = choose_lexicographic(candidates, LexicographicConfig{});
    require(widened.has_value() && widened->index == 1, "uncertainty must make B equivalent to A");

    LexicographicConfig narrow;
    narrow.uncertainty_weight = 0.0;
    const auto strict = choose_lexicographic(candidates, narrow);
    require(strict.has_value() && strict->index == 0, "without uncertainty weight B must be excluded");
}

/*
{
  "責務": { "test_all_unsafe_returns_least_bad": "全候補が安全閾値以上なら least-bad を返し、閾値ちょうども危険として扱うことを確かめる" },
  "処理": [
    "全候補が閾値以上の3手を作り、最小の loss_risk の手が least-bad として返ることを確かめる",
    "閾値ちょうどの1手だけでも least-bad になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
void test_all_unsafe_returns_least_bad() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const Move c = make_move(3, 7, 3, 6);
    const std::vector<ObjectiveCandidate> candidates{
        make_candidate(a, 0.6, 1.0, 1.0, 0.0),
        make_candidate(b, 0.55, 0.0, 0.0, 0.0),
        make_candidate(c, 0.9, 1.0, 1.0, 0.0),
    };
    const auto decision = choose_lexicographic(candidates, LexicographicConfig{});
    require(decision.has_value() && decision->least_bad && decision->index == 1,
            "all-unsafe must return the least-bad move");
    require(decision->loss_set_size == 0 && decision->win_set_size == 0, "least-bad must skip later stages");

    const std::vector<ObjectiveCandidate> boundary{make_candidate(a, 0.5, 0.0, 0.0, 0.0)};
    const auto at_threshold = choose_lexicographic(boundary, LexicographicConfig{});
    require(at_threshold.has_value() && at_threshold->least_bad, "loss equal to the threshold is unsafe");
}

/*
{
  "責務": { "test_empty_returns_nullopt": "候補が空なら選択を行わず nullopt を返すことを確かめる" },
  "処理": ["空の候補で選択し、結果が無いことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
void test_empty_returns_nullopt() {
    const std::vector<ObjectiveCandidate> none;
    require(!choose_lexicographic(none, LexicographicConfig{}).has_value(), "empty candidates must give nullopt");
}

/*
{
  "責務": { "test_invalid_inputs_rejected": "非有限値、範囲外の値、着手の重複、不正な設定を拒否することを確かめる" },
  "処理": [
    "候補の NaN・範囲外・不確かさの負の値・着手の重複を作り、いずれも invalid_argument になることを確かめる",
    "設定の NaN と負の epsilon、範囲外の安全閾値を指定し、いずれも invalid_argument になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "拒否されなかった時" },
  "補足": []
}
*/
void test_invalid_inputs_rejected() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const double nan = std::numeric_limits<double>::quiet_NaN();

    const std::vector<std::vector<ObjectiveCandidate>> bad_candidates{
        {make_candidate(a, nan, 0.0, 0.0, 0.0)},
        {make_candidate(a, 0.0, 1.5, 0.0, 0.0)},
        {make_candidate(a, 0.0, 0.0, 0.0, -0.1)},
        {make_candidate(a, 0.0, 0.0, 0.0, 0.0), make_candidate(a, 0.1, 0.0, 0.0, 0.0)},
        {make_candidate(a, 0.0, 0.0, std::numeric_limits<double>::infinity(), 0.0)},
    };
    for (const auto& candidates : bad_candidates) {
        bool rejected = false;
        try {
            (void)choose_lexicographic(candidates, LexicographicConfig{});
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid candidate must be rejected");
    }

    const std::vector<ObjectiveCandidate> valid{make_candidate(b, 0.0, 0.0, 0.0, 0.0)};
    LexicographicConfig nan_epsilon;
    nan_epsilon.epsilon = nan;
    LexicographicConfig negative_weight;
    negative_weight.uncertainty_weight = -1.0;
    LexicographicConfig bad_threshold;
    bad_threshold.safety.unsafe_threshold = 1.5;
    const std::vector<LexicographicConfig> bad_configs{nan_epsilon, negative_weight, bad_threshold};
    for (const auto& config : bad_configs) {
        bool rejected = false;
        try {
            (void)choose_lexicographic(valid, config);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid config must be rejected");
    }
}

/*
{
  "責務": { "test_is_equivalent_boundary": "同等の幅の境界（ちょうどは同等、超えると非同等）と不確かさの加算を確かめる" },
  "処理": [
    "epsilon 0.25 で差 0.25 は同等、差 0.375 は非同等であることを確かめる",
    "不確かさ 0.25 + 0.25 を加えると差 0.375 も同等になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
void test_is_equivalent_boundary() {
    LexicographicConfig config;
    config.epsilon = 0.25;
    require(is_equivalent(0.25, 0.0, 0.0, 0.0, config), "difference equal to epsilon must be equivalent");
    require(!is_equivalent(0.375, 0.0, 0.0, 0.0, config), "difference beyond epsilon must not be equivalent");
    require(is_equivalent(0.375, 0.0, 0.25, 0.25, config), "uncertainty must widen the band");
}

/*
{
  "責務": { "test_deterministic_repeat": "同じ入力と設定なら何度呼んでも同じ選択と同じ集合の大きさになることを確かめる" },
  "処理": ["同じ候補で2回選択し、手と各段の候補数が一致することを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {},
  "補足": []
}
*/
void test_deterministic_repeat() {
    const Move a = make_move(7, 7, 7, 6);
    const Move b = make_move(2, 7, 2, 6);
    const std::vector<ObjectiveCandidate> candidates{
        make_candidate(a, 0.0, 0.4, 0.1, 0.2),
        make_candidate(b, 0.25, 0.9, 0.8, 0.1),
    };
    const auto first = choose_lexicographic(candidates, LexicographicConfig{});
    const auto second = choose_lexicographic(candidates, LexicographicConfig{});
    require(first.has_value() && second.has_value(), "deterministic fixture must produce a decision");
    require(first->index == second->index && first->loss_set_size == second->loss_set_size &&
                first->win_set_size == second->win_set_size,
            "repeated calls must give the same decision");
}

} // namespace

int main() {
    try {
        test_lexicographic_beats_weighted_sum();
        test_win_stage_among_equivalent();
        test_pressure_stage_and_tie();
        test_uncertainty_widens_equivalence();
        test_all_unsafe_returns_least_bad();
        test_empty_returns_nullopt();
        test_invalid_inputs_rejected();
        test_is_equivalent_boundary();
        test_deterministic_repeat();
    } catch (const std::exception& error) {
        std::cerr << "lexicographic_objective_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "lexicographic_objective_test passed\n";
    return 0;
}
