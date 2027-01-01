#include "kadoka/seismic/seismic_radar.hpp"
#include "kadoka/seismic/seismic_reference.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::seismic::analyze_seismic;
using kadoka::seismic::CandidateEffect;
using kadoka::seismic::evaluate_fault_detection;
using kadoka::seismic::FaultDetectionScore;
using kadoka::seismic::NodeSeismic;
using kadoka::seismic::pure_attack_seismic_v1;
using kadoka::seismic::pure_fault_line_v1;
using kadoka::seismic::pure_reinforcement_seismic_v1;
using kadoka::seismic::pure_seismic_probe_v1;
using kadoka::seismic::pure_structural_sensitivity_v1;
using kadoka::seismic::score_candidates;
using kadoka::seismic::SeismicAnalysis;
using kadoka::seismic::SeismicParams;
using kadoka::seismic::StructuralEdge;
using kadoka::seismic::StructuralFeatureType;
using kadoka::seismic::StructuralGraph;
using kadoka::seismic::StructuralNode;

int g_failures = 0;

/* {
  "責務": "[consume: 戻り値を捨てることを明示する検査補助（[[nodiscard]] の警告を避ける）]",
  "処理": "[1: 引数を受け取って何もしない]",
  "引数": "[value: 捨てる値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
template <typename T> void consume(const T& value) {
    static_cast<void>(value);
}

/* {
  "責務": "[check: 条件が偽なら失敗を数えて表示する検査補助]",
  "処理": "[1: 条件が真なら何もしない] [2: 偽なら失敗数を増やし、ラベルを表示する]",
  "引数": "[condition: 検査する条件] [label: 検査の名前]",
  "戻り値": "[なし]",
  "副作用": "[標準出力へ失敗を書く]",
  "エラー": "[なし]"
} */
void check(bool condition, const std::string& label) {
    if (!condition) {
        ++g_failures;
        std::cout << "FAIL: " << label << "\n";
    }
}

/* {
  "責務": "[near: 2つの実数が許容誤差内で等しいかを返す検査補助]",
  "処理": "[1: 差の絶対値を許容誤差と比べる]",
  "引数": "[a: 比較する値] [b: 比較する値] [tolerance: 許容誤差]",
  "戻り値": "[ok: 許容誤差内なら真]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "[expect_throw: 動作が指定の例外を投げることを検査する補助]",
  "処理": "[1: 動作を実行する] [2: 例外 E が投げられれば成功として数えない] [3: 投げられなければ失敗を数える]",
  "引数": "[label: 検査の名前] [action: 実行する動作]",
  "戻り値": "[なし]",
  "副作用": "[失敗時は失敗数を増やす]",
  "エラー": "[E 以外の例外は失敗として数える]"
} */
template <typename E> void expect_throw(const std::string& label, const std::function<void()>& action) {
    try {
        action();
    } catch (const E&) {
        return;
    } catch (...) {
        check(false, label + "（想定外の例外）");
        return;
    }
    check(false, label + "（例外が投げられなかった）");
}

/* {
  "責務": "[intensity_of: 節点の識別子から震度を取り出す検査補助]",
  "処理": "[1: 解析の節点の震度を識別子で探す] [2: 見つからなければ nothing を返す]",
  "引数": "[analysis: 震度解析の結果] [node_id: 節点の識別子]",
  "戻り値": "[intensity: 震度（見つからなければ nothing）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<double> intensity_of(const SeismicAnalysis& analysis, std::uint32_t node_id) {
    for (const NodeSeismic& node : analysis.map.nodes) {
        if (node.node_id == node_id) {
            return node.intensity;
        }
    }
    return std::nullopt;
}

/* {
  "責務": "[test_pure_formulas: 単独の参照式の手計算の値と、範囲外の拒否を検査する]",
  "処理": "[1: 局所の損傷・攻めの利得・補強の利得・断層線の平均を手計算の値と比べる] [2: 範囲外・経路の不足・負の値を例外として拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗時は失敗数を増やす]",
  "エラー": "[想定外の例外は失敗として数える]"
} */
void test_pure_formulas() {
    check(near(pure_structural_sensitivity_v1(0.5, 0.2), 0.4), "参照式: 局所の損傷 0.5 * (1 - 0.2)");
    check(near(pure_structural_sensitivity_v1(0.5, 1.0), 0.0), "参照式: 安定度1は損傷0");
    check(near(pure_reinforcement_seismic_v1(0.4, 0.6, 1.0), 0.4), "参照式: 補強 min(0.4, 0.4) * 1");
    check(near(pure_reinforcement_seismic_v1(0.4, 0.8, 1.0), 0.2), "参照式: 補強は 1 - 安定度で頭打ち");
    const std::vector<double> strengths{0.1, 0.7, 0.3};
    check(near(pure_attack_seismic_v1(strengths), 0.7), "参照式: 攻めの利得は最大値");
    const std::vector<double> none;
    check(near(pure_attack_seismic_v1(none), 0.0), "参照式: 空の攻めの利得は0");
    const std::vector<double> path{0.5, 1.0, 0.0};
    check(near(pure_fault_line_v1(path), 0.5), "参照式: 断層線の平均");

    expect_throw<std::invalid_argument>("参照式: 摂動の大きさが範囲外",
                                        [] { consume(pure_structural_sensitivity_v1(1.5, 0.0)); });
    expect_throw<std::invalid_argument>("参照式: 安定度が非有限",
                                        [] { consume(pure_structural_sensitivity_v1(0.5, std::nan(""))); });
    expect_throw<std::invalid_argument>("参照式: 経路が1節点", [] {
        const std::vector<double> one{0.5};
        consume(pure_fault_line_v1(one));
    });
    expect_throw<std::invalid_argument>("参照式: 攻めの強さが負", [] {
        const std::vector<double> bad{-0.1};
        consume(pure_attack_seismic_v1(bad));
    });
}

/* {
  "責務": "[test_reference_matches_integrated: 統合版の解析・候補の値が単独の参照式と一致することを、直線グラフで確かめる]",
  "処理": "[1: 単独の節点（支えなし）の震度が局所の損傷の参照式と一致することを確かめる] [2: 直線グラフの断層線のスコアが断層線の参照式と一致することを確かめる] [3: 補強の利得が補強の参照式の合計と一致することを確かめる] [4: 断層線が無い設定で攻めの利得が参照式と一致し、震源が揺さぶった節点になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗時は失敗数を増やす]",
  "エラー": "[想定外の例外は失敗として数える]"
} */
void test_reference_matches_integrated() {
    // 単独の節点: 支えが無いので震度は局所の損傷に等しい
    StructuralGraph single;
    single.nodes.push_back(StructuralNode{1, StructuralFeatureType::SquareControl, 0, 0.2});
    const SeismicParams params;
    const SeismicAnalysis alone = analyze_seismic(single, params);
    const std::optional<double> alone_intensity = intensity_of(alone, 1);
    check(alone_intensity.has_value(), "単独の節点の震度が得られる");
    if (alone_intensity) {
        check(near(*alone_intensity, pure_structural_sensitivity_v1(params.probe_magnitude, 0.2)),
              "統合版の単独の震度 = 参照式の局所の損傷");
    }

    // 直線グラフ: 1 -> 2 -> 3 の支えの連なり
    StructuralGraph chain;
    chain.nodes = {
        StructuralNode{1, StructuralFeatureType::SquareControl, 0, 0.6},
        StructuralNode{2, StructuralFeatureType::Defender, 1, 0.2},
        StructuralNode{3, StructuralFeatureType::Attacker, 2, 0.0},
    };
    chain.edges = {StructuralEdge{1, 2, 0.5}, StructuralEdge{2, 3, 0.5}};
    const SeismicAnalysis analysis = analyze_seismic(chain, params);
    check(!analysis.fault_lines.empty(), "直線グラフに断層線が出る");
    for (const auto& line : analysis.fault_lines) {
        std::vector<double> values;
        for (std::uint32_t id : line.path) {
            const std::optional<double> value = intensity_of(analysis, id);
            check(value.has_value(), "断層線の節点の震度が得られる");
            values.push_back(value.value_or(0.0));
        }
        check(near(line.score, pure_fault_line_v1(values)), "断層線のスコア = 参照式の平均");
    }

    const std::optional<double> i1 = intensity_of(analysis, 1);
    const std::optional<double> i2 = intensity_of(analysis, 2);
    if (!i1 || !i2) {
        check(false, "直線グラフの節点1・2の震度が得られる");
        return;
    }

    // 補強: 節点1（安定度0.6）と節点2（安定度0.2）を量0.4で補強する
    const std::vector<CandidateEffect> reinforce{
        CandidateEffect{0, {3}, {1, 2}, 0.4, 0.2},
    };
    const auto reinforce_scores = score_candidates(analysis, reinforce, params);
    const double expected_reinforcement =
        pure_reinforcement_seismic_v1(0.4, 0.6, *i1) + pure_reinforcement_seismic_v1(0.4, 0.2, *i2);
    check(near(reinforce_scores.at(0).reinforcement_gain, expected_reinforcement), "補強の利得 = 補強の参照式の合計");

    // 断層線が無い設定: 揺さぶった節点2の強さが攻めの利得になり、震源は節点2
    SeismicParams no_fault = params;
    no_fault.fault_threshold = 0.99;
    const SeismicAnalysis calm = analyze_seismic(chain, no_fault);
    check(calm.fault_lines.empty(), "断層線の閾値を上げると断層線が無い");
    const std::optional<double> calm_i2 = intensity_of(calm, 2);
    if (calm_i2) {
        const std::vector<CandidateEffect> attack{
            CandidateEffect{0, {2}, {}, 0.0, 0.0},
        };
        const auto attack_scores = score_candidates(calm, attack, no_fault);
        const std::vector<double> strengths{*calm_i2};
        check(near(attack_scores.at(0).attack_seismic_gain, pure_attack_seismic_v1(strengths)),
              "攻めの利得 = 攻めの参照式（断層線が無い場合）");
        check(attack_scores.at(0).epicenter.has_value() && *attack_scores.at(0).epicenter == 2,
              "震源は揺さぶった節点2");
    } else {
        check(false, "断層線が無い設定でも節点2の震度が得られる");
    }
}

/* {
  "責務": "[test_fault_detection: 断層の検出の判定（fault precision・recall・false fault rate）を手計算の値で検査する]",
  "処理": "[1: 一部が一致する場合の一致率・見逃し・外れた割合を確かめる] [2: 予測が空の場合は precision と false_rate が 0 になることを確かめる] [3: 崩れが空の場合は recall が 0 になることを確かめる] [4: 重複・範囲外の升を例外として拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗時は失敗数を増やす]",
  "エラー": "[想定外の例外は失敗として数える]"
} */
void test_fault_detection() {
    const std::vector<int> predicted{1, 2, 3};
    const std::vector<int> actual{2, 3, 4, 5};
    const FaultDetectionScore score = evaluate_fault_detection(predicted, actual);
    check(score.predicted_count == 3 && score.actual_count == 4, "判定: 件数");
    check(score.true_positive == 2 && score.missed_count == 2, "判定: 一致と見逃し");
    check(near(score.precision, 2.0 / 3.0), "判定: precision = 2/3");
    check(near(score.recall, 0.5), "判定: recall = 1/2");
    check(near(score.false_rate, 1.0 / 3.0), "判定: false_rate = 1/3");

    const std::vector<int> none;
    const std::vector<int> one{2};
    const FaultDetectionScore empty_predicted = evaluate_fault_detection(none, one);
    check(near(empty_predicted.precision, 0.0) && near(empty_predicted.false_rate, 0.0),
          "判定: 予測が空なら precision と false_rate は 0");
    check(near(empty_predicted.recall, 0.0) && empty_predicted.missed_count == 1,
          "判定: 予測が空なら recall は 0、見逃しは1");

    const FaultDetectionScore empty_actual = evaluate_fault_detection(one, none);
    check(near(empty_actual.recall, 0.0) && near(empty_actual.precision, 0.0),
          "判定: 崩れが空なら recall は 0、precision は一致しない予測で 0");

    expect_throw<std::invalid_argument>("判定: 予測に重複", [&none] {
        const std::vector<int> dup{1, 1};
        consume(evaluate_fault_detection(dup, none));
    });
    expect_throw<std::invalid_argument>("判定: 崩れの升が範囲外", [&none] {
        const std::vector<int> outside{81};
        consume(evaluate_fault_detection(none, outside));
    });
}

/* {
  "責務": "[test_probe_formula: probe の局所の損傷の参照式（pure_seismic_probe_v1）を手計算と比べ、範囲外を拒否する]",
  "処理": "[1: 感度 1.0・摂動 0.5・安定度 0.2 で 0.4 を確かめる] [2: 感度 0.25 で 0.1 を確かめる] [3: 感度を1にすると pure_structural_sensitivity_v1 と一致することを確かめる] [4: 範囲外の感度を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[なし]"
} */
void test_probe_formula() {
    check(near(pure_seismic_probe_v1(1.0, 0.5, 0.2), 0.4), "probe: 感度1・摂動0.5・安定度0.2 は 0.4");
    check(near(pure_seismic_probe_v1(0.25, 0.5, 0.2), 0.1), "probe: 感度0.25 は損傷を1/4にする");
    check(near(pure_seismic_probe_v1(1.0, 0.5, 0.2), pure_structural_sensitivity_v1(0.5, 0.2)),
          "probe: 感度1は構造の局所の損傷と一致する");
    expect_throw<std::invalid_argument>("probe: 感度が範囲外", [] { consume(pure_seismic_probe_v1(1.5, 0.5, 0.2)); });
    expect_throw<std::invalid_argument>("probe: 安定度が範囲外",
                                        [] { consume(pure_seismic_probe_v1(0.5, 0.5, -0.1)); });
}

} // namespace

int main() {
    test_pure_formulas();
    test_probe_formula();
    test_reference_matches_integrated();
    test_fault_detection();
    if (g_failures != 0) {
        std::cout << "seismic_reference_test: 失敗 " << g_failures << " 件\n";
        return 1;
    }
    std::cout << "seismic_reference_test: 成功\n";
    return 0;
}
