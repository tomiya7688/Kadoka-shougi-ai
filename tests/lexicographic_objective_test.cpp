#include "kadoka/lexicographic/lexicographic_objective.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::lexicographic::CandidateFeatures;
using kadoka::lexicographic::LexicographicObjective;
using kadoka::lexicographic::ObjectiveChoice;
using kadoka::lexicographic::ObjectiveConfig;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make: 特徴量を1件作る],
//   処理: [1: 引数の値をそのまま詰める],
//   引数: [loss: loss_risk] [win: win_conversion] [pressure: opponent_pressure] [secondary: 副次的な有用度],
//   戻り値: [feature: 作った特徴量],
//   副作用: [なし],
//   エラー: [なし]
// }
CandidateFeatures make(const double loss, const double win, const double pressure, const double secondary = 0.0) {
    return CandidateFeatures{loss, win, pressure, secondary};
}

// {
//   責務: [weighted_sum: 比較用の単純加重和（上位目的が破れることを示すための参照値）],
//   処理: [1: loss_risk に -1、win_conversion と opponent_pressure に +1 の重みを掛けて足す],
//   引数: [feature: 評価する特徴量],
//   戻り値: [score: 加重和の値],
//   副作用: [なし],
//   エラー: [なし]
// }
double weighted_sum(const CandidateFeatures& feature) {
    return -1.0 * feature.loss_risk + 1.0 * feature.win_conversion + 1.0 * feature.opponent_pressure;
}

// {
//   責務: [expect_choice: 選択結果の位置と least-bad 接続の有無を検査する],
//   処理: [1: 結果が無ければ失敗させる] [2: 位置と接続の有無を比べる],
//   引数: [choice: 検査する結果] [index: 期待する位置] [fallback: 期待する least-bad 接続の有無] [label: 失敗理由の項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void expect_choice(const std::optional<ObjectiveChoice>& choice, const std::size_t index, const bool fallback,
                   const std::string& label) {
    require(choice.has_value(), label + ": 結果が nullopt でした");
    require(choice->index == index, label + ": 選ばれた位置が期待と違います");
    require(choice->least_bad_fallback == fallback, label + ": least-bad 接続の有無が期待と違います");
}

// {
//   責務: [expect_invalid: 不正な入力や設定が std::invalid_argument で拒否されることを検査する],
//   処理: [1: 関数を実行し、例外が出ることを確かめる],
//   引数: [action: 実行する処理] [label: 失敗理由の項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出なければ runtime_error]
// }
template <typename Action> void expect_invalid(Action action, const std::string& label) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(label + ": 不正な入力が拒否されませんでした");
}

// {
//   責務: [test_empty_and_default: 空の候補は nullopt、同点は入力順の先を選ぶことを検証する],
//   処理: [1: 空の列で nullopt を確かめる] [2: 全同値の列で先頭を選ぶことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_empty_and_tie() {
    const LexicographicObjective objective;
    require(!objective.choose(std::span<const CandidateFeatures>{}).has_value(), "空の候補は nullopt であるべき");
    const std::vector<CandidateFeatures> same{make(0.1, 0.5, 0.5), make(0.1, 0.5, 0.5)};
    expect_choice(objective.choose(same), 0, false, "同点");
}

// {
//   責務: [test_invalid_inputs: 値域外の特徴量と設定が拒否されることを検証する],
//   処理: [1: NaN・範囲外・無限大の特徴量を拒否する] [2: 範囲外の設定を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_invalid_inputs() {
    const LexicographicObjective objective;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<CandidateFeatures> bad_loss{make(nan, 0.5, 0.5)};
    const std::vector<CandidateFeatures> bad_win{make(0.1, 1.5, 0.5)};
    const std::vector<CandidateFeatures> bad_secondary{make(0.1, 0.5, 0.5, inf)};
    expect_invalid([&] { (void)objective.choose(bad_loss); }, "NaN の loss_risk");
    expect_invalid([&] { (void)objective.choose(bad_win); }, "範囲外の win_conversion");
    expect_invalid([&] { (void)objective.choose(bad_secondary); }, "無限大の secondary");
    expect_invalid([] { (void)LexicographicObjective(ObjectiveConfig{0.5, -0.1, 0.05, 0.05}); }, "負の許容差");
    expect_invalid([] { (void)LexicographicObjective(ObjectiveConfig{2.0, 0.05, 0.05, 0.05}); }, "範囲外の閾値");
}

// {
//   責務: [test_loss_gate_precedes_win: 勝ちの利得が大きくても危険手は選ばれないことを検証する],
//   処理: [1: 危険でない手が勝ちの小さい手であっても、それを選ぶことを確かめる] [2: 閾値ちょうどの loss_risk は危険として除外することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_loss_gate_precedes_win() {
    const LexicographicObjective objective;
    const std::vector<CandidateFeatures> safe_but_small{make(0.1, 0.2, 0.0), make(0.6, 1.0, 1.0)};
    expect_choice(objective.choose(safe_but_small), 0, false, "危険手より安全手を優先");
    // 閾値 0.5 ちょうどは危険とみなすため、0.49 の手が選ばれる。
    const std::vector<CandidateFeatures> at_threshold{make(0.5, 1.0, 1.0), make(0.49, 0.0, 0.0)};
    expect_choice(objective.choose(at_threshold), 1, false, "閾値ちょうどは危険");
}

// {
//   責務: [test_weighted_sum_can_break_priority: 単純加重和では危険手が選ばれ、辞書順では選ばれないことを検証する],
//   処理: [1: 加重和で選ぶと勝ちの大きい手（危険度が高い手）になることを確かめる] [2: 辞書順では負けにくい手になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_weighted_sum_can_break_priority() {
    const LexicographicObjective objective;
    const std::vector<CandidateFeatures> candidates{make(0.1, 0.3, 0.0), make(0.2, 1.0, 0.0)};
    // 加重和では 0.2 の手が勝ちの大きさで上回る（-0.1 + 0.3 = 0.2 < -0.2 + 1.0 = 0.8）。
    require(weighted_sum(candidates[1]) > weighted_sum(candidates[0]),
            "加重和は負けにくさの差を勝ちで覆す前提が崩れています");
    // 辞書順は負けにくさの差 0.1 が許容差 0.05 を超えるため、勝ちの手を選ばない。
    expect_choice(objective.choose(candidates), 0, false, "辞書順は加重和と違い負けにくさを優先する");
}

// {
//   責務: [test_epsilon_equivalence: 許容差の内側の差を同程度として次の段へ送ることを検証する],
//   処理: [1: 勝ちの差が win_epsilon 以内なら相手への判断要求で選ぶことを確かめる] [2: 差が許容差の外なら勝ちを優先することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_epsilon_equivalence() {
    const LexicographicObjective objective;
    // 負けにくさは 0.10 と 0.12 で同程度（差 0.02 <= 0.05）。勝ちは 0.50 と 0.53 で同程度（差 0.03 <= 0.05）。判断要求の差で後者。
    const std::vector<CandidateFeatures> within{make(0.10, 0.50, 0.2), make(0.12, 0.53, 0.9)};
    expect_choice(objective.choose(within), 1, false, "許容差内は次の段へ");
    // 勝ちの差 0.2 は許容差の外なので、判断要求が高くても勝ちの高い手を選ぶ。
    const std::vector<CandidateFeatures> outside{make(0.10, 0.50, 0.9), make(0.12, 0.70, 0.0)};
    expect_choice(objective.choose(outside), 1, false, "許容差外は勝ちを優先");
}

// {
//   責務: [test_secondary_tie_break: 最後の同点処理で副次的な有用度が使われることを検証する],
//   処理: [1: 負けにくさ・勝ち・判断要求が同程度なら secondary が大きい手を選ぶことを確かめる] [2: secondary も同じなら入力順で先の手を選ぶことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_secondary_tie_break() {
    const LexicographicObjective objective;
    const std::vector<CandidateFeatures> by_secondary{make(0.10, 0.9, 0.5, 0.0), make(0.14, 0.9, 0.5, 1.0)};
    expect_choice(objective.choose(by_secondary), 1, false, "同点は secondary で決める");
    const std::vector<CandidateFeatures> by_order{make(0.10, 0.9, 0.5, 0.3), make(0.14, 0.9, 0.5, 0.3)};
    expect_choice(objective.choose(by_order), 0, false, "secondary も同点なら入力順");
}

// {
//   責務: [test_least_bad_fallback: 全候補が危険なら負けにくさが最小の手へ接続することを検証する],
//   処理: [1: 全候補が閾値以上のとき least-bad を選び、接続フラグを立てることを確かめる] [2: least-bad の同点は入力順で先の手を選ぶことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_least_bad_fallback() {
    const LexicographicObjective objective;
    const std::vector<CandidateFeatures> all_dangerous{make(0.9, 1.0, 1.0), make(0.7, 0.0, 0.0), make(0.7, 1.0, 1.0)};
    expect_choice(objective.choose(all_dangerous), 1, true, "全候補危険は least-bad");
}

// {
//   責務: [test_determinism: 同じ入力と設定なら同じ結果になることを検証する],
//   処理: [1: 同じ入力で複数回選び、結果が変わらないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [結果が変われば runtime_error]
// }
void test_determinism() {
    const LexicographicObjective objective;
    const std::vector<CandidateFeatures> candidates{make(0.10, 0.5, 0.2, 0.1), make(0.12, 0.53, 0.9, 0.4),
                                                    make(0.11, 0.52, 0.8, 0.4)};
    const auto first = objective.choose(candidates);
    for (int i = 0; i < 10; ++i) {
        const auto again = objective.choose(candidates);
        require(again.has_value() && first.has_value() && again->index == first->index, "同じ入力で結果が変わりました");
    }
}

} // namespace

// {
//   責務: [main: 辞書順の目的関数の検証を順に実行し、失敗があれば非0で終わる],
//   処理: [1: 各検証を実行する] [2: 例外があれば失敗として報告する],
//   引数: [なし],
//   戻り値: [終了コード: 全件成功なら 0]
//   副作用: [標準出力と標準エラーへ結果を書く],
//   エラー: [検証の失敗は標準エラーへ報告し 1 を返す]
// }
int main() {
    try {
        test_empty_and_tie();
        test_invalid_inputs();
        test_loss_gate_precedes_win();
        test_weighted_sum_can_break_priority();
        test_epsilon_equivalence();
        test_secondary_tie_break();
        test_least_bad_fallback();
        test_determinism();
    } catch (const std::exception& error) {
        std::cerr << "lexicographic_objective_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "lexicographic_objective_test passed\n";
    return 0;
}
