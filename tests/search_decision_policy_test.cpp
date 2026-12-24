#include "kadoka/search_decision/search_decision_policy.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::search_decision::action_name;
using kadoka::search_decision::CandidateFeatures;
using kadoka::search_decision::DecisionResult;
using kadoka::search_decision::feature_vector;
using kadoka::search_decision::OutcomeVerdict;
using kadoka::search_decision::PolicyConfig;
using kadoka::search_decision::SearchAction;
using kadoka::search_decision::SearchDecisionPolicy;

/* {
  "責務": "[require: 期待条件が偽なら失敗理由を報告する]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[quiet: 捕獲・成り・打ち・王手のない静かな手の特徴を作る]",
  "処理": "[1: 手の番号と残り深さを入れた特徴を返す]",
  "引数": "[move_index: 手の番号] [remaining_depth: 残り深さ]",
  "戻り値": "[features: 静かな手の特徴]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
CandidateFeatures quiet(const int move_index, const int remaining_depth) {
    CandidateFeatures features;
    features.move_index = move_index;
    features.remaining_depth = remaining_depth;
    return features;
}

/* {
  "責務": "[test_feature_vector: 特徴ベクトルの各成分と範囲の検査を確認する]",
  "処理": "[1: 静かな手・捕獲・後ろの手順の頭打ちを確認する] [2: 負の入力が例外になることを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_feature_vector() {
    const auto v = feature_vector(quiet(0, 3));
    require(v[0] == 1.0 && v[1] == 0.0 && v[5] == 0.0 && v[6] == 0.0, "静かな手の特徴が期待と違う");
    require(feature_vector(quiet(40, 1))[5] == 1.0, "後ろの手順は20で頭打ちになるべき");
    require(feature_vector(quiet(40, 1))[6] == 1.0, "残り深さ1は浅い");
    CandidateFeatures capture = quiet(0, 2);
    capture.is_capture = true;
    require(feature_vector(capture)[1] == 1.0, "捕獲の成分が1でない");
    bool threw = false;
    try {
        feature_vector(quiet(-1, 2));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "move_index が負で例外にならない");
    threw = false;
    try {
        feature_vector(quiet(0, -1));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "remaining_depth が負で例外にならない");
}

/* {
  "責務": "[test_default_decisions: 学習前の既定の重みで、静かな手は通常、後ろで浅い静かな手は確信度を満たす時だけ削減になることを確認する]",
  "処理": "[1: 早い静かな手が通常になることを確認する] [2: 後ろで浅い手の削減と、確信度不足時の通常への戻りを確認する] [3: 確率の合計が1になることを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_default_decisions() {
    const SearchDecisionPolicy policy;
    const DecisionResult early = policy.decide(quiet(0, 3));
    require(early.action == SearchAction::Normal, "早い静かな手は通常であるべき");
    require(!early.fallback, "確信度が足りた時に fallback は立たないべき");

    // 後ろで浅い静かな手は、削減の確率が確信度の下限を超えるので削減になる。
    const DecisionResult late = policy.decide(quiet(20, 1));
    require(late.action == SearchAction::Reduce, "後ろで浅い静かな手は削減であるべき");
    require(!late.fallback, "確信度が足りている時に fallback が立っている");
    // 残り深さが3の同じ手は確信度が下限に届かないので、通常へ戻る。
    const DecisionResult deep = policy.decide(quiet(20, 3));
    require(deep.action == SearchAction::Normal && deep.fallback, "確信度不足の削減は通常へ戻るべき");
    double sum = 0.0;
    for (const double p : late.probabilities) {
        require(p >= 0.0, "確率が負");
        sum += p;
    }
    require(std::abs(sum - 1.0) < 1e-9, "確率の合計が1でない");
    require(late.confidence == late.probabilities[static_cast<std::size_t>(SearchAction::Reduce)],
            "確信度は採用した行動の確率と一致すべき");
}

/* {
  "責務": "[test_hard_rules: 王手・捕獲・成り・打ちの手は、重みと確率に関係なく削減と剪定を選ばないことを、全組み合わせで確認する]",
  "処理": "[1: 剪定を有効にした方策で全ての特徴の組み合わせを判定する] [2: 禁止の規則が破られないことを確認する] [3: 既定では剪定が選ばれないことを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[規則が破られれば runtime_error]"
} */
void test_hard_rules() {
    PolicyConfig config;
    config.prune_enabled = true;
    config.min_confidence = 1e-12;
    const SearchDecisionPolicy enabled(config);
    const SearchDecisionPolicy disabled;
    for (int mask = 0; mask < 16; ++mask) {
        for (const int index : {0, 5, 30}) {
            for (const int depth : {0, 1, 3}) {
                CandidateFeatures f;
                f.is_capture = (mask & 1) != 0;
                f.is_promotion = (mask & 2) != 0;
                f.is_drop = (mask & 4) != 0;
                f.in_check = (mask & 8) != 0;
                f.move_index = index;
                f.remaining_depth = depth;
                const bool sharp = f.is_capture || f.is_promotion || f.is_drop || f.in_check;
                const DecisionResult e = enabled.decide(f);
                if (f.is_capture || f.is_promotion || f.in_check) {
                    require(e.action != SearchAction::Reduce, "捕獲・成り・王手で削減が選ばれた");
                    require(e.probabilities[static_cast<std::size_t>(SearchAction::Reduce)] == 0.0,
                            "禁止された削減に確率が割り当てられた");
                }
                if (sharp)
                    require(e.action != SearchAction::Prune, "捕獲・成り・打ち・王手で剪定が選ばれた");
                require(disabled.decide(f).action != SearchAction::Prune, "剪定が無効の時に剪定が選ばれた");
            }
        }
    }
}

/* {
  "責務": "[test_low_confidence_fallback: 確信度が下限未満なら通常へ戻すことを確認する]",
  "処理": "[1: 下限を1に近づけて判断し、通常に戻り fallback が立つことを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_low_confidence_fallback() {
    PolicyConfig config;
    config.min_confidence = 0.99;
    const SearchDecisionPolicy policy(config);
    const DecisionResult result = policy.decide(quiet(20, 3));
    require(result.action == SearchAction::Normal, "確信度不足で通常に戻っていない");
    require(result.fallback, "確信度不足で fallback が立っていない");
    require(result.confidence < 0.99, "確信度が下限以上になっている");
}

/* {
  "責務": "[test_refutation_adjusts_weights: 削減の誤りが重みを下げ、通常の重みを上げ、確信を変えることを確認する]",
  "処理": "[1: 削減の誤りを繰り返し記録する] [2: 削減の重みが下がり通常の重みが上がることを確認する] [3: 上限を超えないことを確認する] [4: 削減の判断が通常に変わることを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_refutation_adjusts_weights() {
    const SearchDecisionPolicy base;
    const auto before = base.weights();
    SearchDecisionPolicy policy;
    const auto reduce = static_cast<std::size_t>(SearchAction::Reduce);
    const auto normal = static_cast<std::size_t>(SearchAction::Normal);
    const CandidateFeatures f = quiet(20, 3);
    policy.record_outcome(f, SearchAction::Reduce, OutcomeVerdict::Refuted);
    const auto& after = policy.weights();
    require(after[reduce][5] < before[reduce][5], "削減の後ろの手順の重みが下がっていない");
    require(after[normal][0] > before[normal][0], "通常の bias の重みが上がっていない");
    require(policy.prune_refutations() == 0, "削減の誤りは剪定の誤りに数えないべき");

    for (int i = 0; i < 1000; ++i)
        policy.record_outcome(f, SearchAction::Reduce, OutcomeVerdict::Refuted);
    for (const auto& row : policy.weights()) {
        for (const double w : row)
            require(std::abs(w) <= 5.0 + 1e-12, "重みが上限を超えた");
    }
    require(policy.decide(f).action == SearchAction::Normal, "誤りを重ねた後に通常へ変わっていない");
}

/* {
  "責務": "[test_confirmation_and_prune_limit: 肯定の更新は小さく、剪定の誤りは上限で剪定を止めることを確認する]",
  "処理": "[1: 肯定で延長の重みが学習率の半分だけ上がることを確認する] [2: 剪定の誤りを上限まで記録し、以後は剪定が選ばれないことを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_confirmation_and_prune_limit() {
    PolicyConfig config;
    config.prune_enabled = true;
    config.max_prune_refutations = 2;
    SearchDecisionPolicy policy(config);
    const auto extend = static_cast<std::size_t>(SearchAction::Extend);
    const double before = policy.weights()[extend][1];
    CandidateFeatures capture = quiet(0, 2);
    capture.is_capture = true;
    policy.record_outcome(capture, SearchAction::Extend, OutcomeVerdict::Confirmed);
    require(std::abs(policy.weights()[extend][1] - (before + 0.5 * 0.05)) < 1e-12, "肯定の更新量が期待と違う");

    const CandidateFeatures f = quiet(40, 1);
    policy.record_outcome(f, SearchAction::Prune, OutcomeVerdict::Refuted);
    policy.record_outcome(f, SearchAction::Prune, OutcomeVerdict::Refuted);
    require(policy.prune_refutations() == 2, "剪定の誤りが数えられていない");
    for (int i = 0; i < 20; ++i)
        require(policy.decide(f).action != SearchAction::Prune, "剪定の上限の後に剪定が選ばれた");
}

/* {
  "責務": "[test_invalid_configuration: 設定と行動の範囲外を例外として拒否することを確認する]",
  "処理": "[1: 学習率・確信度・重みの上限・剪定の上限の範囲外を例外にすることを確認する] [2: 範囲外の行動の名前と更新を例外にすることを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_invalid_configuration() {
    const auto throws_config = [](PolicyConfig config) {
        try {
            const SearchDecisionPolicy policy(config);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    PolicyConfig rate;
    rate.learning_rate = 0.0;
    require(throws_config(rate), "学習率0が拒否されない");
    PolicyConfig confidence;
    confidence.min_confidence = 1.5;
    require(throws_config(confidence), "確信度1.5が拒否されない");
    PolicyConfig limit;
    limit.weight_limit = 0.0;
    require(throws_config(limit), "重みの上限0が拒否されない");
    PolicyConfig prune;
    prune.max_prune_refutations = -1;
    require(throws_config(prune), "剪定の上限-1が拒否されない");

    require(std::string(action_name(SearchAction::Prune)) == "Prune", "行動の機械名が違う");
    bool threw = false;
    try {
        SearchDecisionPolicy policy;
        policy.record_outcome(quiet(0, 1), static_cast<SearchAction>(9), OutcomeVerdict::Refuted);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "範囲外の行動が例外にならない");
}

/* {
  "責務": "[throws_invalid: 関数が invalid_argument を送出するかを調べる]",
  "処理": "[1: 関数を呼び、invalid_argument が出たら真を返す]",
  "引数": "[action: 呼び出す処理]",
  "戻り値": "[threw: invalid_argument が出たら真]",
  "副作用": "[処理の副作用をそのまま起こす]",
  "エラー": "[invalid_argument 以外の例外は呼び出し元へ送出する]"
} */
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": "[training_samples: 学習データを作る。後ろで浅い静かな手は削減、早い静かな手は通常を正解とする]",
  "処理": "[1: 早い静かな手（通常）を複数件作る] [2: 後ろで浅い静かな手（削減）を複数件作る] [3: 2つを連結する]",
  "引数": "[なし]",
  "戻り値": "[samples: 学習データ]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::vector<kadoka::search_decision::TrainingSample> training_samples() {
    using kadoka::search_decision::TrainingSample;
    std::vector<TrainingSample> samples;
    for (int i = 0; i < 4; ++i) {
        samples.push_back(TrainingSample{quiet(i, 3), SearchAction::Normal});
        samples.push_back(TrainingSample{quiet(30 + i, 1), SearchAction::Reduce});
    }
    return samples;
}

/* {
  "責務": "[test_fit_weights: 学習データから求めた重みが正解の傾向を再現し、決定的で、上限内に収まることを確認する]",
  "処理": "[1: 学習データから重みを求める] [2: 同じ入力から同じ重みになることを確認する] [3: 重みが上限内か確認する] [4: 後ろで浅い手の削減の確率が通常より高く、早い手は通常が高いことを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_fit_weights() {
    using kadoka::search_decision::fit_weights;
    using kadoka::search_decision::TrainingOptions;
    const PolicyConfig config{};
    TrainingOptions options;
    options.epochs = 400;
    options.learning_rate = 0.5;
    const auto samples = training_samples();

    const auto first = fit_weights(samples, config, options);
    const auto second = fit_weights(samples, config, options);
    require(first == second, "同じ入力から同じ重みにならない");
    for (const auto& row : first) {
        for (const double w : row)
            require(std::abs(w) <= config.weight_limit, "学習後の重みが上限を超えている");
    }

    const SearchDecisionPolicy policy(config, first);
    const auto late = policy.decide(quiet(30, 1));
    const auto early = policy.decide(quiet(0, 3));
    const auto reduce = static_cast<std::size_t>(SearchAction::Reduce);
    const auto normal = static_cast<std::size_t>(SearchAction::Normal);
    require(late.probabilities[reduce] > late.probabilities[normal], "後ろで浅い手の削減が通常より高くない");
    require(early.probabilities[normal] > early.probabilities[reduce], "早い手の通常が削減より高くない");
}

/* {
  "責務": "[test_fit_weights_rejects_invalid: 学習データと条件の不正を例外にすることを確認する]",
  "処理": "[1: 空の学習データ・反復0・学習率0・負の正則化・範囲外の正解を拒否する] [2: 固定規則で禁止される正解（捕獲の削減）を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_fit_weights_rejects_invalid() {
    using kadoka::search_decision::fit_weights;
    using kadoka::search_decision::TrainingOptions;
    using kadoka::search_decision::TrainingSample;
    const PolicyConfig config{};
    const auto samples = training_samples();
    require(throws_invalid([&] { fit_weights({}, config, TrainingOptions{}); }), "空の学習データが拒否されない");

    TrainingOptions no_epochs;
    no_epochs.epochs = 0;
    require(throws_invalid([&] { fit_weights(samples, config, no_epochs); }), "反復0が拒否されない");

    TrainingOptions no_rate;
    no_rate.learning_rate = 0.0;
    require(throws_invalid([&] { fit_weights(samples, config, no_rate); }), "学習率0が拒否されない");

    TrainingOptions negative_l2;
    negative_l2.l2 = -1.0;
    require(throws_invalid([&] { fit_weights(samples, config, negative_l2); }), "負の正則化が拒否されない");

    const std::vector<TrainingSample> out_of_range{TrainingSample{quiet(0, 3), static_cast<SearchAction>(9)}};
    require(throws_invalid([&] { fit_weights(out_of_range, config, TrainingOptions{}); }),
            "範囲外の正解が拒否されない");

    CandidateFeatures capture = quiet(30, 1);
    capture.is_capture = true;
    const std::vector<TrainingSample> forbidden{TrainingSample{capture, SearchAction::Reduce}};
    require(throws_invalid([&] { fit_weights(forbidden, config, TrainingOptions{}); }),
            "固定規則で禁止される正解（捕獲の削減）が拒否されない");
}

/* {
  "責務": "[test_weight_constructor: 学習済みの重みを受け取る構築の検査を確認する]",
  "処理": "[1: 有限でない重みと上限を超える重みを拒否する] [2: 上限内の重みは受け入れる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_weight_constructor() {
    using kadoka::search_decision::FeatureVector;
    using kadoka::search_decision::kActionCount;
    const PolicyConfig config{};
    std::array<FeatureVector, kActionCount> weights{};
    require(!throws_invalid([&] { SearchDecisionPolicy(config, weights); }), "零の重みが拒否された");

    auto nan_weights = weights;
    nan_weights[1][0] = std::nan("");
    require(throws_invalid([&] { SearchDecisionPolicy(config, nan_weights); }), "NaN の重みが拒否されない");

    auto large_weights = weights;
    large_weights[2][5] = config.weight_limit + 1.0;
    require(throws_invalid([&] { SearchDecisionPolicy(config, large_weights); }), "上限を超える重みが拒否されない");
}

} /* namespace */

/* {
  "責務": "[main: 探索の方策の特徴・固定規則・確信度の下限・結果による調整・剪定の上限・不正入力を検証する]",
  "処理": "[1: 各検査を実行する] [2: 失敗があれば理由を表示して1を返す]",
  "引数": "[なし]",
  "戻り値": "[exit_code: 全て成功なら0]",
  "副作用": "[失敗理由を標準エラーへ出す]",
  "エラー": "[検査の失敗は終了コード1]"
} */
int main() {
    try {
        test_feature_vector();
        test_default_decisions();
        test_hard_rules();
        test_low_confidence_fallback();
        test_refutation_adjusts_weights();
        test_confirmation_and_prune_limit();
        test_invalid_configuration();
        test_fit_weights();
        test_fit_weights_rejects_invalid();
        test_weight_constructor();
    } catch (const std::exception& error) {
        std::cerr << "search_decision_policy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "search_decision_policy_test passed\n";
    return 0;
}
