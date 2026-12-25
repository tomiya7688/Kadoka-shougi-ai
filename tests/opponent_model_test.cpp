#include "kadoka/opponent_model/opponent_model.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::opponent_model::ExploitCandidate;
using kadoka::opponent_model::FallbackReason;
using kadoka::opponent_model::ModelConfig;
using kadoka::opponent_model::ObservedMove;
using kadoka::opponent_model::ResponseModel;
using kadoka::opponent_model::ResponseProbability;
using kadoka::opponent_model::select_safe_exploit;
using kadoka::opponent_model::SelectionResult;

/* {
  "責務": "回帰条件を評価し、失敗時は理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "Release でも検証を外さないために assert を使わない"
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "2つの実数が許容誤差内で等しいかを検証する",
  "処理": ["差の絶対値が tolerance 以下かを確認する"],
  "引数": {"actual": "実測値", "expected": "期待値", "tolerance": "許容誤差", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "差が許容誤差を超えると std::runtime_error",
  "補足": "確率や評価値の比較に使う"
} */
void require_near(double actual, double expected, double tolerance, const std::string& message) {
    require(std::abs(actual - expected) <= tolerance, message);
}

/* {
  "責務": "一般priorとして2手の一様な分布を作る",
  "処理": ["応手 a と b に 0.5 ずつ割り当てる"],
  "引数": [],
  "戻り値": "prior の一覧",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "縮約の計算を手で追える単純な入力にする"
} */
std::vector<ResponseProbability> uniform_prior() {
    return {{"a", 0.5}, {"b", 0.5}};
}

/* {
  "責務": "指定した応手の観測を相手モデルへ記録する",
  "処理": ["move_id を持つ ObservedMove を回数分 observe する"],
  "引数": {"model": "相手モデル", "move_id": "観測する応手", "times": "観測回数"},
  "戻り値": "なし",
  "副作用": "モデルの観測を更新する",
  "エラー": "observe の例外をそのまま送出する",
  "補足": "テストの繰り返しを短くするための補助"
} */
void observe_times(ResponseModel& model, const std::string& move_id, int times) {
    for (int i = 0; i < times; ++i) {
        model.observe(ObservedMove{move_id, 30, std::nullopt});
    }
}

/* {
  "責務": "応手IDに対応する推定確率を返す",
  "処理": ["predict の結果から一致する要素を探す。無ければ0を返す"],
  "引数": {"predicted": "推定分布", "move_id": "応手ID"},
  "戻り値": "推定確率",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "応手IDの順序に依存しないための補助"
} */
double probability_of(const std::vector<ResponseProbability>& predicted, const std::string& move_id) {
    for (const ResponseProbability& entry : predicted) {
        if (entry.move_id == move_id) {
            return entry.probability;
        }
    }
    return 0.0;
}

/* {
  "責務": "未知の相手は一般priorへ戻ることを検証する",
  "処理": ["観測ゼロで predict が prior と一致し、信頼度が0であることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "unknown opponent fallback の純粋部分"
} */
void test_unknown_opponent_returns_prior() {
    ResponseModel model(uniform_prior());
    require(model.sample_count() == 0, "観測前の件数は0");
    require_near(model.confidence(), 0.0, 1e-12, "観測前の信頼度は0");
    const auto predicted = model.predict();
    require(predicted.size() == 2, "prior の2手が含まれる");
    require_near(probability_of(predicted, "a"), 0.5, 1e-12, "観測前は prior と一致する");
    require_near(probability_of(predicted, "b"), 0.5, 1e-12, "観測前は prior と一致する");
}

/* {
  "責務": "縮約の式 (count + k * prior) / (n + k) と確率の合計1を検証する",
  "処理": ["k=20、a を10回観測した時の値を手計算と比べる"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "a: (10 + 20*0.5)/30 = 2/3、b: (0 + 20*0.5)/30 = 1/3"
} */
void test_shrinkage_formula() {
    ResponseModel model(uniform_prior());
    observe_times(model, "a", 10);
    const auto predicted = model.predict();
    require_near(probability_of(predicted, "a"), 2.0 / 3.0, 1e-12, "a の縮約推定が式と一致する");
    require_near(probability_of(predicted, "b"), 1.0 / 3.0, 1e-12, "b の縮約推定が式と一致する");
    double total = 0.0;
    for (const ResponseProbability& entry : predicted) {
        total += entry.probability;
    }
    require_near(total, 1.0, 1e-12, "推定確率の合計は1");
    require_near(model.confidence(), 10.0 / 30.0, 1e-12, "信頼度は n/(n+k)");
}

/* {
  "責務": "観測に現れない prior の応手と、prior に無い観測の応手を両方含むことを検証する",
  "処理": ["prior に無い z を観測し、z の確率が観測回数に比例して正になることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "prior に無い応手の確率は0から出発して観測で増える"
} */
void test_observed_move_outside_prior() {
    ResponseModel model(uniform_prior());
    observe_times(model, "z", 20);
    const auto predicted = model.predict();
    require_near(probability_of(predicted, "z"), 20.0 / 40.0, 1e-12, "prior に無い応手も観測で確率を得る");
    require_near(probability_of(predicted, "a"), 10.0 / 40.0, 1e-12, "prior の応手は縮約される");
}

/* {
  "責務": "信頼度が観測数に伴って単調に増え、1未満にとどまることを検証する",
  "処理": ["観測を1件ずつ増やして信頼度を比べる"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "n=20 で信頼度0.5（既定の min_confidence と一致）"
} */
void test_confidence_monotonic() {
    ResponseModel model(uniform_prior());
    double previous = model.confidence();
    for (int i = 0; i < 40; ++i) {
        observe_times(model, "a", 1);
        const double current = model.confidence();
        require(current > previous, "観測が増えると信頼度は増える");
        require(current < 1.0, "信頼度は1未満");
        previous = current;
    }
    ResponseModel twenty(uniform_prior());
    observe_times(twenty, "a", 20);
    require_near(twenty.confidence(), 0.5, 1e-12, "n=k の信頼度は0.5");
}

/* {
  "責務": "不正な入力を例外で拒否することを検証する",
  "処理": ["空の prior、負の確率、重複ID、合計0、空IDや不正な観測を順に与える"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待どおり例外が出ない場合は std::runtime_error",
  "補足": "入口で止めることで推定値の破損を防ぐ"
} */
void test_invalid_inputs_throw() {
    auto expect_throw = [](auto&& action, const std::string& message) {
        bool thrown = false;
        try {
            action();
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, message);
    };
    expect_throw([] { ResponseModel model(std::vector<ResponseProbability>{}); }, "空の prior は拒否");
    expect_throw([] { ResponseModel model({{"a", -0.1}, {"b", 1.1}}); }, "負の確率は拒否");
    expect_throw([] { ResponseModel model({{"a", 0.5}, {"a", 0.5}}); }, "重複IDは拒否");
    expect_throw([] { ResponseModel model({{"a", 0.0}}); }, "合計0は拒否");
    expect_throw([] { ResponseModel model({{"", 1.0}}); }, "空IDの prior は拒否");
    expect_throw(
        [] {
            ModelConfig config;
            config.prior_strength = 0.0;
            ResponseModel model(uniform_prior(), config);
        },
        "prior_strength は正であること");
    expect_throw(
        [] {
            ModelConfig config;
            config.min_coverage = 0.0;
            ResponseModel model(uniform_prior(), config);
        },
        "min_coverage は0より大きいこと");
    expect_throw(
        [] {
            ResponseModel model(uniform_prior());
            model.observe(ObservedMove{"", 30, std::nullopt});
        },
        "空の move_id は拒否");
    expect_throw(
        [] {
            ResponseModel model(uniform_prior());
            model.observe(ObservedMove{"a", 0, std::nullopt});
        },
        "合法手数0は拒否");
    expect_throw(
        [] {
            ResponseModel model(uniform_prior());
            model.observe(ObservedMove{"a", 30, -1.0});
        },
        "負の思考時間は拒否");
    expect_throw(
        [] {
            ResponseModel model(uniform_prior());
            model.observe(ObservedMove{"a", 30, std::numeric_limits<double>::quiet_NaN()});
        },
        "非有限の思考時間は拒否");
}

/* {
  "責務": "思考時間が無くても観測と推定が動くことを検証する",
  "処理": ["think_ms を省略した観測を記録し、件数と推定が変わることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "timing 情報が無い環境の要件"
} */
void test_works_without_timing() {
    ResponseModel model(uniform_prior());
    model.observe(ObservedMove{"b", 12, std::nullopt});
    require(model.sample_count() == 1, "思考時間が無くても観測は1件");
    require(probability_of(model.predict(), "b") > 0.5, "観測した応手の確率が増える");
}

/* {
  "責務": "候補を作る補助。基準評価と応手ごとの評価を与える",
  "処理": ["ExploitCandidate を組み立てる"],
  "引数": {
    "move_id": "候補手",
    "robust": "基準評価（センチポーン）",
    "response_a": "応手 a に対する評価",
    "response_b": "応手 b に対する評価",
    "forced": "詰み・強制負けの恐れ"
  },
  "戻り値": "候補",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "テストの候補定義を短くする"
} */
ExploitCandidate make_candidate(const std::string& move_id, double robust, double response_a, double response_b,
                                bool forced = false) {
    ExploitCandidate candidate;
    candidate.move_id = move_id;
    candidate.robust_value_cp = robust;
    candidate.response_values_cp = {{"a", response_a}, {"b", response_b}};
    candidate.forced_loss_risk = forced;
    return candidate;
}

/* {
  "責務": "信頼度が足りない時は搾取を使わず基準手へ戻ることを検証する（unknown opponent の選択）",
  "処理": ["観測ゼロで、搾取が大きく見える候補があっても基準手が選ばれることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "Safe Exploitation の low-confidence fallback"
} */
void test_low_confidence_falls_back_to_baseline() {
    ResponseModel model(uniform_prior());
    // 基準は x（100）、y は基準が少し低いが応手 a が強い。
    std::vector<ExploitCandidate> candidates = {
        make_candidate("x", 100.0, 100.0, 100.0),
        make_candidate("y", 90.0, 500.0, -500.0),
    };
    const SelectionResult result = select_safe_exploit(model, candidates);
    require(result.move_id.has_value() && *result.move_id == "x", "低信頼では基準手 x を選ぶ");
    require(!result.exploit_applied, "低信頼では搾取を適用しない");
    require(result.fallback == FallbackReason::low_confidence, "低信頼の理由を報告する");
}

/* {
  "責務": "観測が十分な時は、期待応手評価が高い候補を選ぶことを検証する",
  "処理": ["a を多く観測し、a で強い候補 y を選ぶことを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "信頼度0.5以上の時の搾取適用"
} */
void test_high_confidence_exploits() {
    ResponseModel model(uniform_prior());
    observe_times(model, "a", 60); // 観測 60 件、信頼度 0.75
    // 応手 a を指されると y は大きく得する。x は堅いが搾取余地が無い。
    std::vector<ExploitCandidate> candidates = {
        make_candidate("x", 100.0, 100.0, 100.0),
        make_candidate("y", 90.0, 200.0, 0.0),
    };
    const SelectionResult result = select_safe_exploit(model, candidates);
    require(result.move_id.has_value() && *result.move_id == "y", "信頼が高い時は搾取の効用が大きい y を選ぶ");
    require(result.exploit_applied, "基準と異なる手を搾取で選んだことを報告する");
    require(result.fallback == FallbackReason::none, "通常選択の理由は none");
    require(result.exploit_gain_cp > 0.0, "搾取利得は正");
}

/* {
  "責務": "詰み・強制負けの恐れがある候補は、効用が最大でも選ばれないことを検証する",
  "処理": ["強制負けの恐れがある候補の効用を最大にし、選ばれないことを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "mate / forced loss を誘発する exploit の禁止"
} */
void test_forced_loss_candidate_never_selected() {
    ResponseModel model(uniform_prior());
    observe_times(model, "a", 60);
    std::vector<ExploitCandidate> candidates = {
        make_candidate("x", 100.0, 100.0, 100.0),
        make_candidate("trap", 100.0, 1000.0, 1000.0, true),
    };
    const SelectionResult result = select_safe_exploit(model, candidates);
    require(result.move_id.has_value() && *result.move_id == "x", "強制負けの恐れがある候補は選ばない");
    require(result.excluded_count == 1, "除外数に含める");
}

/* {
  "責務": "基準の許容帯より大きく悪化する候補が除外されることを検証する",
  "処理": ["基準が max_robust_drop_cp を超えて悪い候補の効用が大きくても選ばれないことを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "既定の max_robust_drop_cp は100（#307）"
} */
void test_robust_drop_excluded() {
    ResponseModel model(uniform_prior());
    observe_times(model, "a", 60);
    std::vector<ExploitCandidate> candidates = {
        make_candidate("x", 100.0, 100.0, 100.0),
        make_candidate("far", -50.0, 5000.0, 5000.0), // 基準が150悪化するので除外
    };
    const SelectionResult result = select_safe_exploit(model, candidates);
    require(result.move_id.has_value() && *result.move_id == "x", "許容帯の外の候補は選ばない");
    require(result.excluded_count == 1, "許容帯の外の候補は除外数に含める");
}

/* {
  "責務": "最悪応手の下振れが罰則として効くことを検証する",
  "処理": ["期待値が同じで下振れが大きい候補より、下振れが小さい候補が選ばれることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "期待値は a 0.5、b 0.5 で同じ。下振れだけが異なる"
} */
void test_downside_penalty() {
    ResponseModel model(uniform_prior());
    observe_times(model, "a", 60);
    std::vector<ExploitCandidate> candidates = {
        make_candidate("risky", 100.0, 110.0, 30.0), // 期待 0.875*110 + 0.125*30 = 100、最悪 30
        make_candidate("safe", 100.0, 100.0, 100.0), // 期待 100、最悪 100
    };
    const SelectionResult result = select_safe_exploit(model, candidates);
    require(result.move_id.has_value() && *result.move_id == "safe", "同じ期待値なら下振れの小さい手を選ぶ");
    require_near(result.downside_cp, 0.0, 1e-12, "選んだ手の下振れは0");
}

/* {
  "責務": "被覆率が足りない候補は搾取項を使わず、基準評価だけで比べることを検証する",
  "処理": ["応手評価を持たない候補は搾取利得0で、基準評価の高い手が選ばれることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "min_coverage 既定0.5"
} */
void test_low_coverage_uses_robust_only() {
    ResponseModel model(uniform_prior());
    observe_times(model, "a", 60);
    ExploitCandidate uncovered;
    uncovered.move_id = "u";
    uncovered.robust_value_cp = 100.0;
    uncovered.response_values_cp = {{"z", 9999.0}}; // 予測の応手に無い
    std::vector<ExploitCandidate> candidates = {uncovered, make_candidate("x", 100.0, 100.0, 100.0)};
    const SelectionResult result = select_safe_exploit(model, candidates);
    require(result.move_id.has_value() && *result.move_id == "u", "同点は入力順の先を選ぶ");
    require_near(result.exploit_gain_cp, 0.0, 1e-12, "被覆不足の候補の搾取利得は0");
}

/* {
  "責務": "空の候補と全除外の戻り値を検証する",
  "処理": ["候補が空なら no_candidates、全候補が強制負けの恐れなら all_excluded を確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "空候補は着手を返さない"
} */
void test_empty_and_all_excluded() {
    ResponseModel model(uniform_prior());
    const SelectionResult empty = select_safe_exploit(model, std::span<const ExploitCandidate>{});
    require(!empty.move_id.has_value(), "空候補では着手を返さない");
    require(empty.fallback == FallbackReason::no_candidates, "空候補の理由");

    std::vector<ExploitCandidate> all_forced = {make_candidate("p", 0.0, 0.0, 0.0, true)};
    const SelectionResult excluded = select_safe_exploit(model, all_forced);
    require(!excluded.move_id.has_value(), "全除外では着手を返さない");
    require(excluded.fallback == FallbackReason::all_excluded, "全除外の理由");
    require(excluded.excluded_count == 1, "全除外の除外数");
}

/* {
  "責務": "同点の決定規則（基準評価の高い方、さらに入力順の先）と再現性を検証する",
  "処理": ["同じ効用の候補で基準評価の高い方を選び、同じ入力で同じ結果になることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "seed や乱数に依存しない決定性"
} */
void test_tie_break_and_determinism() {
    ResponseModel model(uniform_prior());
    observe_times(model, "a", 60);
    // 信頼度は 60/80 = 0.75。両者の効用は同じ100。
    // low: 基準100、応手100で利得0。high: 基準110、応手102で利得-8、下振れ8で 110 - 0.75*8 - 0.5*8 = 100。
    std::vector<ExploitCandidate> candidates = {
        make_candidate("low", 100.0, 100.0, 100.0),
        make_candidate("high", 110.0, 102.0, 102.0),
    };
    const SelectionResult first = select_safe_exploit(model, candidates);
    const SelectionResult second = select_safe_exploit(model, candidates);
    require(first.move_id.has_value() && *first.move_id == "high", "同点では基準評価の高い手を選ぶ");
    require(first.move_id == second.move_id && first.utility_cp == second.utility_cp, "同じ入力で同じ結果");
}

/* {
  "責務": "非有限の評価値を入口で拒否することを検証する",
  "処理": ["NaN の基準評価を与え、std::invalid_argument が出ることを確認する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "例外が出ない場合は std::runtime_error",
  "補足": "評価値の比較を壊す値を止める"
} */
void test_non_finite_value_rejected() {
    ResponseModel model(uniform_prior());
    std::vector<ExploitCandidate> candidates = {
        make_candidate("x", std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0),
    };
    bool thrown = false;
    try {
        (void)select_safe_exploit(model, candidates);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "NaN の評価値は拒否する");
}

} // namespace

int main() {
    try {
        test_unknown_opponent_returns_prior();
        test_shrinkage_formula();
        test_observed_move_outside_prior();
        test_confidence_monotonic();
        test_invalid_inputs_throw();
        test_works_without_timing();
        test_low_confidence_falls_back_to_baseline();
        test_high_confidence_exploits();
        test_forced_loss_candidate_never_selected();
        test_robust_drop_excluded();
        test_downside_penalty();
        test_low_coverage_uses_robust_only();
        test_empty_and_all_excluded();
        test_tie_break_and_determinism();
        test_non_finite_value_rejected();
    } catch (const std::exception& error) {
        std::cerr << "opponent_model_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "opponent_model_test passed\n";
    return 0;
}
