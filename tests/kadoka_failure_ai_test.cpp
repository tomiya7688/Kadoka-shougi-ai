#include "kadoka/failure_ai/failure_ai.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::failure_ai::FailureAiConfig;
using kadoka::failure_ai::FailureObservation;
using kadoka::failure_ai::FailureTally;
using kadoka::failure_ai::make_failure_ai_config;
using kadoka::failure_ai::tally_failures;
using kadoka::failure_ai::validate_failure_ai_config;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "1: 条件が偽なら例外を送出する",
  "引数": "condition: 期待条件、message: 失敗理由",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "なし"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "require_throws: 関数が invalid_argument を送出することを確認する",
  "処理": "1: 関数を呼び、invalid_argument の送出を確認する",
  "引数": "fn: 呼び出す関数、message: 失敗理由",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "送出されない、または別の例外なら runtime_error を送出する",
  "補足": "なし"
} */
void require_throws(const std::function<void()>& fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "obs: 観測を1件作る補助",
  "処理": "1: 識別子・負けの有無・特徴量を詰める",
  "引数": "key: 局面の識別子、lost: 負けたか、features: 特徴量",
  "戻り値": "観測1件",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
FailureObservation obs(const std::string& key, const bool lost, const std::vector<double>& features) {
    return FailureObservation{key, lost, features};
}

/* {
  "責務": "test_tally_counts_only_losses: 負けた観測だけを数え、最小回数で絞り、多い順と上限件数を守ることを検証する",
  "処理": "1: 観測を作る 2: 集計して件数と順序を確認する 3: 上限で切れることを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "なし"
} */
void test_tally_counts_only_losses() {
    const std::vector<FailureObservation> observations = {
        obs("B", true, {1.0, 0.0}), obs("B", true, {1.0, 0.0}),  obs("B", false, {1.0, 0.0}),
        obs("A", true, {0.0, 1.0}), obs("A", true, {0.0, 1.0}),  obs("A", true, {0.0, 1.0}),
        obs("C", true, {0.5, 0.5}), obs("D", false, {0.2, 0.2}), obs("D", false, {0.2, 0.2}),
    };
    const auto tallies = tally_failures(observations);
    // C は負け1回で最小回数未満、D は負けなしなので除かれる。
    require(tallies.size() == 2, "tally size must be 2");
    require(tallies[0].position_key == "A" && tallies[0].failures == 3, "A must come first with 3 failures");
    require(tallies[1].position_key == "B" && tallies[1].failures == 2, "B must come second with 2 failures");

    const auto capped = tally_failures(observations, 1, 1);
    require(capped.size() == 1 && capped[0].position_key == "A", "cap must keep the highest failure position");

    const std::vector<FailureObservation> ties = {
        obs("Z", true, {1.0}),
        obs("Z", true, {1.0}),
        obs("Y", true, {1.0}),
        obs("Y", true, {1.0}),
    };
    const auto tie_result = tally_failures(ties);
    require(tie_result.size() == 2 && tie_result[0].position_key == "Y", "ties must be sorted by key");
}

/* {
  "責務": "test_tally_rejects_invalid_input: 不正な入力を拒否することを検証する",
  "処理": "1: 上限0・最小回数0・空の識別子・負や非有限の特徴量・長さ不一致・特徴量の食い違いを順に確認する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "なし"
} */
void test_tally_rejects_invalid_input() {
    const std::vector<FailureObservation> valid = {obs("A", true, {1.0})};
    require_throws([&] { tally_failures(valid, 0, 1); }, "max_positions 0 must be rejected");
    require_throws([&] { tally_failures(valid, 1, 0); }, "min_failures 0 must be rejected");
    require_throws([] { tally_failures(std::vector<FailureObservation>{obs("", true, {1.0})}); },
                   "empty key must be rejected");
    require_throws([] { tally_failures(std::vector<FailureObservation>{obs("A", true, {-1.0})}); },
                   "negative feature must be rejected");
    require_throws(
        [] {
            tally_failures(std::vector<FailureObservation>{obs("A", true, {std::numeric_limits<double>::quiet_NaN()})});
        },
        "NaN feature must be rejected");
    require_throws(
        [] { tally_failures(std::vector<FailureObservation>{obs("A", true, {1.0}), obs("B", true, {1.0, 2.0})}); },
        "size mismatch must be rejected");
    require_throws(
        [] { tally_failures(std::vector<FailureObservation>{obs("A", true, {1.0}), obs("A", true, {2.0})}); },
        "same key with different features must be rejected");
}

/* {
  "責務": "test_make_config_weights: 失敗回数で重み付けし、非負で合計1の重みになることを検証する",
  "処理": "1: 2局面の集計を作る 2: 重みが失敗回数比（3:1）になることを確認する 3: 合計が1であることを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "なし"
} */
void test_make_config_weights() {
    const std::vector<FailureTally> tallies = {
        FailureTally{"A", 3, {1.0, 0.0}},
        FailureTally{"B", 1, {0.0, 1.0}},
    };
    const FailureAiConfig config = make_failure_ai_config(tallies, {"f0", "f1"});
    require(config.weights.size() == 2, "weights size must be 2");
    require(std::abs(config.weights[0] - 0.75) < 1e-12, "weight of f0 must be 3/4");
    require(std::abs(config.weights[1] - 0.25) < 1e-12, "weight of f1 must be 1/4");
    require(config.source_positions == 2 && config.total_failures == 4, "counts must be recorded");
    validate_failure_ai_config(config);
}

/* {
  "責務": "test_make_config_rejects_invalid_input: 空の入力・名前の不一致・特徴量が全て0の場合を拒否することを検証する",
  "処理": "1: 空の局面一覧・空の名前・長さ不一致・全て0の特徴量を順に確認する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "なし"
} */
void test_make_config_rejects_invalid_input() {
    const std::vector<FailureTally> empty;
    require_throws([&] { make_failure_ai_config(empty, {"f0"}); }, "empty tallies must be rejected");
    const std::vector<FailureTally> one = {FailureTally{"A", 1, {1.0}}};
    require_throws([&] { make_failure_ai_config(one, {}); }, "empty names must be rejected");
    require_throws([&] { make_failure_ai_config(one, {"f0", "f1"}); }, "name size mismatch must be rejected");
    const std::vector<FailureTally> zero = {FailureTally{"A", 2, {0.0, 0.0}}};
    require_throws([&] { make_failure_ai_config(zero, {"f0", "f1"}); }, "zero feature mass must be rejected");
}

/* {
  "責務": "test_validate_config: 設定の重みの範囲・合計・空の検査を検証する",
  "処理": "1: 正しい設定を通すことを確認する 2: 空・負・1超・非有限・合計ずれ・名前の不一致を拒否することを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "なし"
} */
void test_validate_config() {
    const FailureAiConfig good{{"f0", "f1"}, {0.5, 0.5}, 2, 4};
    validate_failure_ai_config(good);
    require_throws([] { validate_failure_ai_config(FailureAiConfig{{}, {}, 1, 1}); }, "empty weights must be rejected");
    require_throws([] { validate_failure_ai_config(FailureAiConfig{{"f0", "f1"}, {1.5, -0.5}, 1, 1}); },
                   "out of range weight must be rejected");
    require_throws(
        [] { validate_failure_ai_config(FailureAiConfig{{"f0"}, {std::numeric_limits<double>::infinity()}, 1, 1}); },
        "non-finite weight must be rejected");
    require_throws([] { validate_failure_ai_config(FailureAiConfig{{"f0", "f1"}, {0.5, 0.4}, 1, 1}); },
                   "weights that do not sum to 1 must be rejected");
    require_throws([] { validate_failure_ai_config(FailureAiConfig{{"f0"}, {1.0, 0.0}, 1, 1}); },
                   "name size mismatch must be rejected");
    require_throws([] { validate_failure_ai_config(FailureAiConfig{{"f0"}, {1.0}, 0, 1}); },
                   "zero source positions must be rejected");
}

/* {
  "責務": "test_split_held_out: 未見評価用の分割が決定的で、重複せず全局面を覆い、不正な割合を拒否することを確認する",
  "処理": "1: 同じ入力を2回分けて結果が同じか確認する 2: 両側の合計が元の件数と一致し、局面が重複しないことを確認する 3: 割合が範囲外なら拒否されることを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "割合0.2で多数の局面を分けると両側に局面が入ることも確認する。"
} */
void test_split_held_out() {
    std::vector<FailureTally> tallies;
    for (int i = 0; i < 200; ++i)
        tallies.push_back(FailureTally{"pos" + std::to_string(i), 2, {1.0}});

    const auto first = kadoka::failure_ai::split_held_out(tallies, 0.2);
    const auto second = kadoka::failure_ai::split_held_out(tallies, 0.2);
    require(first.train.size() == second.train.size() && first.held_out.size() == second.held_out.size(),
            "split must be deterministic");
    require(first.train.size() + first.held_out.size() == tallies.size(), "split must cover all positions");
    require(!first.train.empty() && !first.held_out.empty(), "split of 200 positions must fill both sides");
    for (const FailureTally& held : first.held_out) {
        for (const FailureTally& train : first.train)
            require(held.position_key != train.position_key, "split must not overlap");
    }
    require_throws([&] { kadoka::failure_ai::split_held_out(tallies, 0.0); }, "ratio 0 must be rejected");
    require_throws([&] { kadoka::failure_ai::split_held_out(tallies, 1.0); }, "ratio 1 must be rejected");
    require_throws([&] { kadoka::failure_ai::split_held_out(tallies, std::numeric_limits<double>::quiet_NaN()); },
                   "NaN ratio must be rejected");
    require_throws(
        [] {
            const std::vector<FailureTally> empty_key{FailureTally{"", 2, {1.0}}};
            kadoka::failure_ai::split_held_out(empty_key, 0.2);
        },
        "empty position_key must be rejected");
}

/* {
  "責務": "test_judge_promotion: 昇格判定が既定の条件でリーグ送りだけを返し、自動昇格を返さないことを確認する",
  "処理": "1: 全条件を満たす時だけリーグ送りになることを確認する 2: 対局数・改善量・一般局面の低下のそれぞれが足りない時は残すことを確認する 3: 不正な負け率や引数を拒否することを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error を送出する",
  "補足": "判定の戻り値は kKeepOutOfLeague か kEligibleForLeagueChallenge のみである。"
} */
void test_judge_promotion() {
    using kadoka::failure_ai::CandidateEvaluation;
    using kadoka::failure_ai::judge_promotion;
    using kadoka::failure_ai::PromotionDecision;

    const CandidateEvaluation good{300, 0.50, 0.40, -0.01};
    require(judge_promotion(good) == PromotionDecision::kEligibleForLeagueChallenge,
            "a candidate meeting all defaults must be eligible for the league challenge");
    require(judge_promotion(CandidateEvaluation{199, 0.50, 0.40, 0.0}) == PromotionDecision::kKeepOutOfLeague,
            "too few held-out games must be kept out");
    require(judge_promotion(CandidateEvaluation{300, 0.50, 0.48, 0.0}) == PromotionDecision::kKeepOutOfLeague,
            "too small improvement must be kept out");
    require(judge_promotion(CandidateEvaluation{300, 0.50, 0.40, -0.03}) == PromotionDecision::kKeepOutOfLeague,
            "large baseline drop must be kept out");
    require(judge_promotion(CandidateEvaluation{300, 0.50, 0.40, -0.02}) ==
                PromotionDecision::kEligibleForLeagueChallenge,
            "a drop equal to the tolerance must be allowed");
    require_throws([] { judge_promotion(CandidateEvaluation{300, -0.1, 0.4, 0.0}); },
                   "negative loss rate must be rejected");
    require_throws([] { judge_promotion(CandidateEvaluation{300, 0.5, 1.1, 0.0}); },
                   "loss rate above 1 must be rejected");
    require_throws([] { judge_promotion(CandidateEvaluation{300, 0.5, 0.4, std::numeric_limits<double>::infinity()}); },
                   "infinite baseline delta must be rejected");
    require_throws([&] { judge_promotion(good, 0); }, "min_games 0 must be rejected");
    require_throws([&] { judge_promotion(good, 200, 1.5); }, "min_improvement above 1 must be rejected");
    require_throws([&] { judge_promotion(good, 200, 0.05, -0.1); }, "negative max_baseline_drop must be rejected");
}

} // namespace

/* {
  "責務": "main: 失敗局面の集計・重み作成・設定検査の回帰条件を実行する",
  "処理": "1: 各検査を順に実行する 2: 失敗したら理由を表示して 1 を返す",
  "引数": "なし",
  "戻り値": "exit_code: 全て成功なら0",
  "副作用": "失敗時に標準エラーへ理由を出力する",
  "エラー": "検査の失敗は runtime_error として捕まえ、終了コード1で返す",
  "補足": "なし"
} */
int main() {
    try {
        test_tally_counts_only_losses();
        test_tally_rejects_invalid_input();
        test_make_config_weights();
        test_make_config_rejects_invalid_input();
        test_validate_config();
        test_split_held_out();
        test_judge_promotion();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_failure_ai_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
