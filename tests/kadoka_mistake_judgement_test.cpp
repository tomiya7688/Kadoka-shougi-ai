#include "kadoka/mining/judgement_adapter.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::mining;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_sample: badness と評価の下落量を指定して合成の1手を作る],
//   処理: [1: 出所と予測を設定する] [2: 着手後の評価値を下落量だけ下げる],
//   引数: [id: サンプルID] [badness: 予測の悪さ] [drop_cp: 後続の評価の下落量],
//   戻り値: [sample: 予測と観測の組]
// }
JudgedMoveSample make_sample(const std::string& id, const double badness, const double drop_cp) {
    JudgedMoveSample sample;
    sample.provenance = {"synthetic", "r1", id};
    sample.predicted.badness = badness;
    sample.observed.eval_after_cp = -drop_cp;
    sample.observed.confidence = 0.95;
    return sample;
}

// {
//   責務: [expect_invalid: 処理が不正入力として拒否されることを確認する],
//   処理: [1: 処理を実行し invalid_argument を期待する],
//   引数: [action: 検査する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [拒否されない場合はruntime_error]
// }
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_collect_and_record: 予測と観測から収集し、記録するまでを境界値込みで検証する],
//   処理: [1: 一致・false negative・false positive を作る] [2: 収集して JSONL を確認する],
//   引数: [],
//   戻り値: []
// }
void test_collect_and_record() {
    const std::vector<JudgedMoveSample> samples{
        make_sample("fn", 0.49, 300.0), // 閾値直下は安全予測、下落300cpは危険
        make_sample("fp", 0.5, 299.0),  // 閾値ちょうどは危険予測、下落299cpは安全
        make_sample("ok", 0.1, 0.0),
    };
    const auto result = collect_mistakes(make_judgement_cases(samples, {}), {});
    require(result.agreed == 1 && result.mistakes.size() == 2, "one agreement and two mistakes");
    require(serialize_mistakes_jsonl(result.mistakes) ==
                "{\"schema\":\"kadoka.mistake\",\"schema_version\":1,\"dataset_id\":\"synthetic\","
                "\"dataset_revision\":\"r1\",\"sample_id\":\"fn\",\"kind\":\"false_negative\","
                "\"priority\":\"high\",\"observed_confidence\":0.95}\n"
                "{\"schema\":\"kadoka.mistake\",\"schema_version\":1,\"dataset_id\":\"synthetic\","
                "\"dataset_revision\":\"r1\",\"sample_id\":\"fp\",\"kind\":\"false_positive\","
                "\"priority\":\"normal\",\"observed_confidence\":0.95}\n",
            "record format");
    require(serialize_mistakes_jsonl({}).empty(), "no mistakes, no lines");
}

// {
//   責務: [test_escape_and_invalid_inputs: 文字列のエスケープと不正入力の拒否を検証する],
//   処理: [1: 特殊文字を含む出所を直列化する] [2: 範囲外の閾値・badness・観測・記録を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_escape_and_invalid_inputs() {
    CollectedMistake mistake{{"a\"b", "c\\d", "e\nf"}, MistakeKind::false_negative, MistakePriority::normal, 1.0};
    const std::string line = serialize_mistakes_jsonl(std::vector<CollectedMistake>{mistake});
    require(line.find(R"("a\"b")") != std::string::npos && line.find(R"("c\\d")") != std::string::npos &&
                line.find(R"("e\u000af")") != std::string::npos,
            "strings must be escaped");
    mistake.kind = MistakeKind::none;
    expect_invalid([&] { serialize_mistakes_jsonl(std::vector<CollectedMistake>{mistake}); }, "kind none");

    const double nan = std::numeric_limits<double>::quiet_NaN();
    VerdictThresholds bad;
    bad.unsafe_badness = nan;
    expect_invalid([&] { make_judgement_cases({}, bad); }, "NaN badness threshold");
    bad = {};
    bad.observed.eval_drop_threshold_cp = -1.0;
    expect_invalid([&] { make_judgement_cases({}, bad); }, "negative observed threshold");
    const std::vector<JudgedMoveSample> bad_badness{make_sample("a", 1.5, 0.0)};
    expect_invalid([&] { make_judgement_cases(bad_badness, {}); }, "badness out of range");
    const std::vector<JudgedMoveSample> bad_observed{make_sample("a", 0.5, nan)};
    expect_invalid([&] { make_judgement_cases(bad_observed, {}); }, "NaN observation");
}

} // namespace

int main() {
    try {
        test_collect_and_record();
        test_escape_and_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_mistake_judgement_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
