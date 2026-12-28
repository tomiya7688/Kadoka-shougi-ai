#include "kadoka/ai_package/inference_stop_policy.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

using namespace kadoka::shogi::ai_package;

namespace {

int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "expect": "条件を1件の検証として数え、失敗を行番号つきで標準エラーへ出す"
  },
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void expect(bool condition, const char* text, int line) {
    ++g_assertions;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << text << "\n";
    }
}

#define EXPECT(condition) expect((condition), #condition, __LINE__)

/*
{
  "責務": {
    "capture_error": "関数を実行し、投げられた停止方針の例外を値として取り出す"
  },
  "処理": [
    "1: 関数を実行する",
    "2: InferenceStopPolicyErrorが投げられたら返す",
    "3: 投げられなければ空を返す"
  ],
  "引数": {
    "fn": "実行する関数（戻り値は捨てられる）"
  },
  "戻り値": {
    "error": "投げられた例外（無ければ空）"
  }
}
*/
template <typename Fn> std::optional<InferenceStopPolicyError> capture_error(Fn&& fn) {
    try {
        fn();
    } catch (const InferenceStopPolicyError& error) {
        return error;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "has_code": "取り出した例外が期待するコードを持つかを判定する"
  },
  "引数": {
    "error": "取り出した例外（空も可）",
    "code": "期待するコード"
  },
  "戻り値": {
    "matched": "一致すればtrue"
  }
}
*/
bool has_code(const std::optional<InferenceStopPolicyError>& error, InferenceStopPolicyErrorCode code) {
    return error.has_value() && error->code() == code;
}

/*
{
  "責務": {
    "make_clock": "決定的な時計と、その現在値を書き換える共有の箱を作る"
  },
  "戻り値": {
    "now": "現在値（ms）の共有の箱",
    "clock": "箱の値を返す時計"
  }
}
*/
std::pair<std::shared_ptr<std::int64_t>, MillisecondClock> make_clock() {
    auto now = std::make_shared<std::int64_t>(0);
    return {now, [now]() { return std::chrono::milliseconds{*now}; }};
}

/*
{
  "責務": {
    "budget_config": "予算と余裕だけを指定した時間停止の設定を作る"
  },
  "引数": {
    "budget_ms": "予算（ms）",
    "margin_ms": "安全余裕（ms）"
  },
  "戻り値": {
    "config": "時間停止だけ有効な設定"
  }
}
*/
StopPolicyConfig budget_config(std::int64_t budget_ms, std::int64_t margin_ms = 0) {
    StopPolicyConfig config;
    TimeStopConfig time;
    time.budget = std::chrono::milliseconds{budget_ms};
    time.margin = std::chrono::milliseconds{margin_ms};
    config.time = time;
    return config;
}

/*
{
  "責務": {
    "full_config": "3種類すべてを有効にした設定を作る"
  },
  "戻り値": {
    "config": "予算1000ms・余裕50ms・上限100回・閾値0.9・連続3回"
  }
}
*/
StopPolicyConfig full_config() {
    StopPolicyConfig config = budget_config(1000, 50);
    config.inference = InferenceCountStopConfig{100};
    config.confidence = ConfidenceStopConfig{0.9, 3};
    return config;
}

/*
{
  "責務": {
    "check_review_regressions": "レビューで見つかった境界の不具合（溢れ・設定の未検査・\\u の誤読）を回帰として固定する"
  }
}
*/
void check_review_regressions() {
    // 推論回数の評価器も上限0を生成時に拒否し、最初の判定で必ず停止しないこと
    {
        bool rejected = false;
        try {
            InferenceCountStopConfig zero;
            zero.max_inferences = 0;
            InferenceCountStopEvaluator evaluator(zero);
            (void)evaluator;
        } catch (const InferenceStopPolicyError& error) {
            rejected = error.code() == InferenceStopPolicyErrorCode::ZeroInferenceLimit;
        }
        EXPECT(rejected);
    }
    // 時計の値が最大付近でも、加算が溢れずに停止と判定すること
    {
        auto [now, clock] = make_clock();
        TimeStopEvaluator evaluator(
            TimeStopConfig{std::nullopt, std::chrono::milliseconds{5000}, std::chrono::milliseconds{100}}, clock);
        *now = std::numeric_limits<std::int64_t>::max() - 10;
        EXPECT(evaluator.evaluate().stop);
    }
    // 予算も期限も無い時間設定は、生成時に拒否すること
    {
        auto [now, clock] = make_clock();
        (void)now;
        EXPECT(capture_error([&] { TimeStopEvaluator evaluator(TimeStopConfig{}, clock); }).has_value());
    }
    // NaN の閾値は生成時に拒否すること
    EXPECT(capture_error([] { ConfidenceStopEvaluator evaluator(ConfidenceStopConfig{std::nan(""), 1}); }).has_value());
    // 上限を超える予算は拒否すること
    {
        auto [now, clock] = make_clock();
        (void)now;
        EXPECT(capture_error([&] {
                   TimeStopEvaluator evaluator(
                       TimeStopConfig{std::chrono::milliseconds{2'000'000'000'000LL}, std::nullopt, {}}, clock);
               }).has_value());
    }
}

/*
{
  "責務": {
    "check_time_stop": "時間停止の境界（予算・余裕・期限・開始時刻・時計の逆行・予算0）を確認する"
  }
}
*/
void check_time_stop() {
    {
        auto [now, clock] = make_clock();
        TimeStopEvaluator evaluator(TimeStopConfig{std::chrono::milliseconds{1000}, std::nullopt, {}}, clock);
        *now = 999;
        EXPECT(!evaluator.evaluate().stop);
        *now = 1000;
        const auto decision = evaluator.evaluate();
        EXPECT(decision.stop);
        EXPECT(decision.kind == StopKind::Time);
        EXPECT(decision.reason.find("時間停止") != std::string::npos);
    }
    {
        // 余裕100msを加えると、予算1000msに対して900msで停止する。
        auto [now, clock] = make_clock();
        TimeStopEvaluator evaluator(
            TimeStopConfig{std::chrono::milliseconds{1000}, std::nullopt, std::chrono::milliseconds{100}}, clock);
        *now = 899;
        EXPECT(!evaluator.evaluate().stop);
        *now = 900;
        EXPECT(evaluator.evaluate().stop);
    }
    {
        // 期限指定は絶対時刻と余裕の和で判定する。
        auto [now, clock] = make_clock();
        TimeStopEvaluator evaluator(
            TimeStopConfig{std::nullopt, std::chrono::milliseconds{500}, std::chrono::milliseconds{50}}, clock);
        *now = 449;
        EXPECT(!evaluator.evaluate().stop);
        *now = 450;
        EXPECT(evaluator.evaluate().stop);
    }
    {
        // 開始時刻は生成時の時計の値なので、途中から始めた予算もその時点が基準になる。
        auto [now, clock] = make_clock();
        *now = 5000;
        TimeStopEvaluator evaluator(TimeStopConfig{std::chrono::milliseconds{100}, std::nullopt, {}}, clock);
        *now = 5099;
        EXPECT(!evaluator.evaluate().stop);
        *now = 5100;
        EXPECT(evaluator.evaluate().stop);
    }
    {
        // 時計が開始より戻った場合、経過は0とみなして続行する。
        auto [now, clock] = make_clock();
        *now = 100;
        TimeStopEvaluator evaluator(TimeStopConfig{std::chrono::milliseconds{50}, std::nullopt, {}}, clock);
        *now = 10;
        EXPECT(!evaluator.evaluate().stop);
    }
    {
        // 予算0・余裕0は、生成直後の判定で停止する。
        auto [now, clock] = make_clock();
        TimeStopEvaluator evaluator(TimeStopConfig{std::chrono::milliseconds{0}, std::nullopt, {}}, clock);
        EXPECT(evaluator.evaluate().stop);
    }
}

/*
{
  "責務": {
    "check_inference_count_stop": "推論回数停止の境界と理由の文言を確認する"
  }
}
*/
void check_inference_count_stop() {
    const InferenceCountStopEvaluator evaluator(InferenceCountStopConfig{3});
    EXPECT(!evaluator.evaluate(0).stop);
    EXPECT(!evaluator.evaluate(2).stop);
    const auto decision = evaluator.evaluate(3);
    EXPECT(decision.stop);
    EXPECT(decision.kind == StopKind::InferenceCount);
    EXPECT(decision.reason.find("推論回数停止") != std::string::npos);
    EXPECT(evaluator.evaluate(4).stop);
}

/*
{
  "責務": {
    "check_confidence_stop": "確信度停止の連続性・閾値の境界・欠損・NaN・範囲外を確認する"
  }
}
*/
void check_confidence_stop() {
    {
        // 閾値0.9に等しい値も数え、閾値未満で連続が切れることを確かめる。
        ConfidenceStopEvaluator evaluator(ConfidenceStopConfig{0.9, 2});
        EXPECT(!evaluator.evaluate(0.95).stop);
        EXPECT(evaluator.streak() == 1);
        EXPECT(!evaluator.evaluate(0.5).stop);
        EXPECT(evaluator.streak() == 0);
        EXPECT(!evaluator.evaluate(0.9).stop);
        const auto decision = evaluator.evaluate(0.9);
        EXPECT(decision.stop);
        EXPECT(decision.kind == StopKind::Confidence);
    }
    {
        // 確信度が渡されない判定は連続を途切れさせる。
        ConfidenceStopEvaluator evaluator(ConfidenceStopConfig{0.5, 2});
        EXPECT(!evaluator.evaluate(0.8).stop);
        EXPECT(!evaluator.evaluate(std::nullopt).stop);
        EXPECT(evaluator.streak() == 0);
        EXPECT(!evaluator.evaluate(0.8).stop);
        EXPECT(evaluator.evaluate(0.8).stop);
    }
    {
        // 連続回数1なら1回で停止し、停止後も連続回数は必要回数を超えて増えない。
        ConfidenceStopEvaluator evaluator(ConfidenceStopConfig{0.0, 1});
        EXPECT(evaluator.evaluate(0.0).stop);
        EXPECT(evaluator.evaluate(1.0).stop);
        EXPECT(evaluator.streak() == 1);
    }
    {
        // NaNは例外にし、連続回数を変えない。
        ConfidenceStopEvaluator evaluator(ConfidenceStopConfig{0.5, 3});
        EXPECT(!evaluator.evaluate(0.8).stop);
        const auto error = capture_error([&]() { return evaluator.evaluate(std::nan("")); });
        EXPECT(has_code(error, InferenceStopPolicyErrorCode::NaNConfidence));
        EXPECT(evaluator.streak() == 1);
    }
    {
        // 0未満と1超過は範囲外として例外にする。
        ConfidenceStopEvaluator evaluator(ConfidenceStopConfig{0.5, 1});
        EXPECT(has_code(capture_error([&]() { return evaluator.evaluate(1.5); }),
                        InferenceStopPolicyErrorCode::ConfidenceOutOfRange));
        EXPECT(has_code(capture_error([&]() { return evaluator.evaluate(-0.1); }),
                        InferenceStopPolicyErrorCode::ConfidenceOutOfRange));
    }
}

/*
{
  "責務": {
    "check_combiner": "3種類の判定を固定の優先順位で結合することを確認する"
  }
}
*/
void check_combiner() {
    const auto none = StopDecision::continue_decision();
    const auto time = StopDecision::stop_decision(StopKind::Time, "t");
    const auto inference = StopDecision::stop_decision(StopKind::InferenceCount, "i");
    const auto confidence = StopDecision::stop_decision(StopKind::Confidence, "c");

    EXPECT(combine_stop_decisions(time, inference, confidence).kind == StopKind::Time);
    EXPECT(combine_stop_decisions(none, inference, confidence).kind == StopKind::InferenceCount);
    EXPECT(combine_stop_decisions(none, none, confidence).kind == StopKind::Confidence);
    EXPECT(!combine_stop_decisions(none, none, none).stop);
    EXPECT(combine_stop_decisions(none, none, none).kind == StopKind::None);
    EXPECT(combine_stop_decisions(none, none, none).reason.empty());
}

/*
{
  "責務": {
    "check_policy_behavior": "停止方針の独立性・確信度更新の継続・時計の扱いを確認する"
  }
}
*/
void check_policy_behavior() {
    {
        // 推論回数だけ有効なら、時計がどれだけ進んでも時間では止まらない。
        auto [now, clock] = make_clock();
        StopPolicyConfig config;
        config.inference = InferenceCountStopConfig{2};
        InferenceStopPolicy policy(config, clock);
        *now = 1000000000;
        StopObservation observation;
        observation.inference_count = 1;
        EXPECT(!policy.evaluate(observation).stop);
        observation.inference_count = 2;
        EXPECT(policy.evaluate(observation).kind == StopKind::InferenceCount);
    }
    {
        // 時間と確信度が同時に成立したら時間を返すが、確信度の連続回数は更新される。
        auto [now, clock] = make_clock();
        StopPolicyConfig config = budget_config(10);
        config.confidence = ConfidenceStopConfig{0.5, 5};
        InferenceStopPolicy policy(config, clock);
        *now = 10;
        StopObservation observation;
        observation.confidence = 0.9;
        EXPECT(policy.evaluate(observation).kind == StopKind::Time);
        EXPECT(policy.confidence_streak() == 1);
    }
    {
        // 推論回数と確信度が同時に成立したら、推論回数を返す。
        auto [now, clock] = make_clock();
        StopPolicyConfig config;
        config.inference = InferenceCountStopConfig{1};
        config.confidence = ConfidenceStopConfig{0.5, 1};
        InferenceStopPolicy policy(config, clock);
        StopObservation observation;
        observation.inference_count = 1;
        observation.confidence = 0.9;
        EXPECT(policy.evaluate(observation).kind == StopKind::InferenceCount);
    }
    {
        // 確信度停止が無効なら、連続回数は0のまま。
        auto [now, clock] = make_clock();
        InferenceStopPolicy policy(budget_config(100), clock);
        StopObservation observation;
        observation.confidence = 0.9;
        EXPECT(!policy.evaluate(observation).stop);
        EXPECT(policy.confidence_streak() == 0);
    }
    {
        // 予算内は続行し、予算に達した時点で停止する。
        auto [now, clock] = make_clock();
        InferenceStopPolicy policy(budget_config(100), clock);
        StopObservation observation;
        *now = 50;
        EXPECT(!policy.evaluate(observation).stop);
        *now = 100;
        EXPECT(policy.evaluate(observation).kind == StopKind::Time);
    }
}

/*
{
  "責務": {
    "check_validation": "設定の検査で不正入力を拒否し、コードと項目名が正しいことを確認する"
  }
}
*/
void check_validation() {
    EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(StopPolicyConfig{}); }),
                    InferenceStopPolicyErrorCode::NoStopKindEnabled));
    {
        const auto error = capture_error([&]() { validate_stop_policy_config(budget_config(-1)); });
        EXPECT(has_code(error, InferenceStopPolicyErrorCode::NegativeBudget));
        EXPECT(error.has_value() && error->field() == "time.budget_ms");
    }
    EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(budget_config(10, -5)); }),
                    InferenceStopPolicyErrorCode::NegativeMargin));
    EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(budget_config(10, 11)); }),
                    InferenceStopPolicyErrorCode::MarginExceedsBudget));
    {
        StopPolicyConfig both;
        TimeStopConfig time;
        time.budget = std::chrono::milliseconds{10};
        time.deadline = std::chrono::milliseconds{10};
        both.time = time;
        EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(both); }),
                        InferenceStopPolicyErrorCode::BudgetAndDeadlineConflict));

        StopPolicyConfig neither;
        neither.time = TimeStopConfig{};
        EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(neither); }),
                        InferenceStopPolicyErrorCode::MissingTimeLimit));
    }
    {
        StopPolicyConfig config;
        config.inference = InferenceCountStopConfig{0};
        EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(config); }),
                        InferenceStopPolicyErrorCode::ZeroInferenceLimit));
    }
    {
        StopPolicyConfig nan_threshold;
        nan_threshold.confidence = ConfidenceStopConfig{std::nan(""), 1};
        EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(nan_threshold); }),
                        InferenceStopPolicyErrorCode::InvalidThreshold));

        StopPolicyConfig high_threshold;
        high_threshold.confidence = ConfidenceStopConfig{1.5, 1};
        EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(high_threshold); }),
                        InferenceStopPolicyErrorCode::InvalidThreshold));

        StopPolicyConfig zero_checks;
        zero_checks.confidence = ConfidenceStopConfig{0.5, 0};
        EXPECT(has_code(capture_error([&]() { validate_stop_policy_config(zero_checks); }),
                        InferenceStopPolicyErrorCode::ZeroConsecutiveChecks));
    }
    // 時間停止が有効なのに時計が無い場合は、方針の生成を拒否する。
    EXPECT(has_code(capture_error([&]() { return InferenceStopPolicy(budget_config(10), MillisecondClock{}); }),
                    InferenceStopPolicyErrorCode::NullClock));
    EXPECT(!capture_error([&]() { validate_stop_policy_config(full_config()); }).has_value());
    EXPECT(!capture_error([&]() { validate_stop_policy_config(budget_config(0, 0)); }).has_value());
}

/*
{
  "責務": {
    "check_serialization": "直列化の完全一致・往復・期限指定・版数とschemaの拒否を確認する"
  }
}
*/
void check_serialization() {
    const std::string expected = "{\"schema\":\"kadoka.inference_stop_policy\",\"version\":1,"
                                 "\"time\":{\"budget_ms\":1000,\"margin_ms\":50},"
                                 "\"inference\":{\"max_inferences\":100},"
                                 "\"confidence\":{\"threshold\":0.9,\"consecutive_checks\":3}}";
    EXPECT(serialize_inference_stop_policy(full_config()) == expected);

    {
        const auto parsed = parse_inference_stop_policy(serialize_inference_stop_policy(full_config()));
        EXPECT(parsed.time && parsed.time->budget && parsed.time->budget->count() == 1000);
        EXPECT(parsed.time && parsed.time->margin.count() == 50);
        EXPECT(parsed.inference && parsed.inference->max_inferences == 100);
        EXPECT(parsed.confidence && parsed.confidence->threshold == 0.9);
        EXPECT(parsed.confidence && parsed.confidence->consecutive_checks == 3);
    }
    {
        StopPolicyConfig config;
        TimeStopConfig time;
        time.deadline = std::chrono::milliseconds{-7};
        config.time = time;
        const auto text = serialize_inference_stop_policy(config);
        EXPECT(text.find("\"deadline_ms\":-7") != std::string::npos);
        const auto parsed = parse_inference_stop_policy(text);
        EXPECT(parsed.time && parsed.time->deadline && parsed.time->deadline->count() == -7);
        EXPECT(parsed.time && !parsed.time->budget);
    }
    EXPECT(has_code(capture_error([&]() { return serialize_inference_stop_policy(StopPolicyConfig{}); }),
                    InferenceStopPolicyErrorCode::NoStopKindEnabled));
    {
        StopPolicyConfig config;
        config.confidence = ConfidenceStopConfig{0.1, 1};
        EXPECT(serialize_inference_stop_policy(config).find("\"threshold\":0.1,") != std::string::npos);
    }
    EXPECT(has_code(capture_error([&]() {
                        return parse_inference_stop_policy(
                            "{\"schema\":\"kadoka.inference_stop_policy\",\"version\":2}");
                    }),
                    InferenceStopPolicyErrorCode::UnsupportedVersion));
    EXPECT(
        has_code(capture_error([&]() { return parse_inference_stop_policy("{\"schema\":\"other\",\"version\":1}"); }),
                 InferenceStopPolicyErrorCode::SchemaMismatch));
    EXPECT(has_code(capture_error([&]() { return parse_inference_stop_policy("{\"version\":1}"); }),
                    InferenceStopPolicyErrorCode::SchemaMismatch));
    // 先頭に0を付けた整数は文法違反として拒否する（"0" と "-0" と "0.5" は受理）
    EXPECT(has_code(capture_error([&]() {
                        return parse_inference_stop_policy(
                            "{\"schema\":\"kadoka.inference_stop_policy\",\"version\":01}");
                    }),
                    InferenceStopPolicyErrorCode::MalformedJson));
    EXPECT(has_code(capture_error([&]() {
                        return parse_inference_stop_policy("{\"schema\":\"kadoka.inference_stop_policy\",\"version\":1,"
                                                           "\"inference\":{\"max_inferences\":-01}}");
                    }),
                    InferenceStopPolicyErrorCode::MalformedJson));
    EXPECT(parse_inference_stop_policy("{\"schema\":\"kadoka.inference_stop_policy\",\"version\":1,"
                                       "\"confidence\":{\"threshold\":0.5,\"consecutive_checks\":1}}")
               .confidence.has_value());
    EXPECT(has_code(capture_error([&]() {
                        return parse_inference_stop_policy("{\"schema\":\"kadoka.inference_stop_policy\",\"version\":1,"
                                                           "\"inference\":{\"max_inferences\":1},\"extra\":1}");
                    }),
                    InferenceStopPolicyErrorCode::UnknownField));
}

/*
{
  "責務": {
    "check_parse_rejections": "JSONの構文・型・値の不正を、対応するコードで拒否することを確認する"
  }
}
*/
void check_parse_rejections() {
    const std::string header = "\"schema\":\"kadoka.inference_stop_policy\",\"version\":1";
    auto parse_with = [](const std::string& body) {
        return capture_error([&]() { return parse_inference_stop_policy(body); });
    };

    EXPECT(has_code(parse_with("{\"schema\":"), InferenceStopPolicyErrorCode::MalformedJson));
    EXPECT(has_code(parse_with("{" + header + "} x"), InferenceStopPolicyErrorCode::MalformedJson));
    EXPECT(has_code(parse_with("{" + header + ",\"version\":1}"), InferenceStopPolicyErrorCode::MalformedJson));
    EXPECT(has_code(parse_with("{" + header + ",\"time\":{\"budget_ms\":1.5}}"),
                    InferenceStopPolicyErrorCode::InvalidField));
    EXPECT(has_code(parse_with("{" + header + ",\"confidence\":{\"threshold\":\"0.9\"}}"),
                    InferenceStopPolicyErrorCode::InvalidField));
    EXPECT(has_code(parse_with("{" + header + ",\"inference\":{\"max_inferences\":0}}"),
                    InferenceStopPolicyErrorCode::ZeroInferenceLimit));
    EXPECT(has_code(parse_with("{" + header + ",\"inference\":{\"max_inferences\":-1}}"),
                    InferenceStopPolicyErrorCode::InvalidField));
    EXPECT(has_code(parse_with("{\"schema\":\"kadoka.inference_stop_policy\"}"),
                    InferenceStopPolicyErrorCode::InvalidField));
    EXPECT(has_code(parse_with("[]"), InferenceStopPolicyErrorCode::InvalidField));
    EXPECT(has_code(parse_with("{\"schema\":\"\\u3042\"}"), InferenceStopPolicyErrorCode::MalformedJson));
    {
        // 入れ子が上限を超える入力は、構文エラーとして拒否する。
        std::string deep = "{" + header + ",\"x\":";
        for (int i = 0; i < 10; ++i) {
            deep += "{\"x\":";
        }
        deep += "1";
        for (int i = 0; i < 11; ++i) {
            deep += "}";
        }
        EXPECT(has_code(parse_with(deep), InferenceStopPolicyErrorCode::MalformedJson));
    }
}

/*
{
  "責務": {
    "check_parse_limits": "解析の入力サイズ上限と、大きなオブジェクトのキー重複検査を確認する"
  },
  "処理": [
    "1: 上限ちょうどの入力は受理し、上限を1バイト超える入力は読まずに InputTooLarge で拒否する",
    "2: 多数のキーを持つオブジェクトでも、重複は MalformedJson、重複が無ければ未知の項目として扱う"
  ]
}
*/
void check_parse_limits() {
    const std::string header = "\"schema\":\"kadoka.inference_stop_policy\",\"version\":1";
    // 停止条件を1つ持つ有効な入力（条件が無いと NoStopKindEnabled で拒否される）
    const std::string valid = "{" + header + ",\"inference\":{\"max_inferences\":10}}";
    constexpr std::size_t kLimit = 1024 * 1024;

    // 1. 上限ちょうどは受理し、1バイト超えは InputTooLarge で拒否する
    EXPECT(!capture_error([&]() {
                return parse_inference_stop_policy(valid + std::string(kLimit - valid.size(), ' '));
            }).has_value());
    EXPECT(has_code(capture_error([&]() {
                        return parse_inference_stop_policy(valid + std::string(kLimit - valid.size() + 1, ' '));
                    }),
                    InferenceStopPolicyErrorCode::InputTooLarge));

    // 2. キーが多いオブジェクト：重複があれば MalformedJson、無ければ未知の項目として UnknownField
    std::string many = "{" + header + ",\"inference\":{\"max_inferences\":10}";
    for (int i = 0; i < 20000; ++i) {
        many += ",\"k" + std::to_string(i) + "\":0";
    }
    EXPECT(has_code(capture_error([&]() { return parse_inference_stop_policy(many + "}"); }),
                    InferenceStopPolicyErrorCode::UnknownField));
    EXPECT(has_code(capture_error([&]() { return parse_inference_stop_policy(many + ",\"k19999\":1}"); }),
                    InferenceStopPolicyErrorCode::MalformedJson));
}

/*
{
  "責務": {
    "check_misc": "指数表記と空白の受理、文字列名の安定性、例外の型、本番時計の単調性を確認する"
  }
}
*/
void check_misc() {
    {
        const auto parsed =
            parse_inference_stop_policy("{ \"schema\" : \"kadoka.inference_stop_policy\" , \"version\" : 1 ,\n"
                                        "  \"confidence\" : { \"threshold\" : 9e-1 , \"consecutive_checks\" : 2 } }");
        EXPECT(parsed.confidence && parsed.confidence->threshold == 0.9);
        EXPECT(parsed.confidence && parsed.confidence->consecutive_checks == 2);
    }
    EXPECT(to_string(StopKind::None) == "none");
    EXPECT(to_string(StopKind::Time) == "time");
    EXPECT(to_string(StopKind::InferenceCount) == "inference_count");
    EXPECT(to_string(StopKind::Confidence) == "confidence");
    EXPECT(to_string(StopKind::Cancelled) == "cancelled");
    EXPECT(to_string(InferenceStopPolicyErrorCode::NaNConfidence) == "NaNConfidence");
    EXPECT(to_string(InferenceStopPolicyErrorCode::UnsupportedVersion) == "UnsupportedVersion");
    {
        bool caught = false;
        try {
            validate_stop_policy_config(StopPolicyConfig{});
        } catch (const std::invalid_argument&) {
            caught = true;
        }
        EXPECT(caught);
    }
    {
        const auto clock = steady_millisecond_clock();
        const auto first = clock();
        const auto second = clock();
        EXPECT(second >= first);
    }
}

/*
{
  "責務": {
    "check_cancellation": "取消要求が最優先で停止させ、連続回数の更新を止めず、旗が一度立つと戻らないことを確認する"
  },
  "処理": [
    "1: 旗の初期値と立て方を確かめる",
    "2: 他の条件が全部成立しても取消が優先されることを確かめる",
    "3: 取消が無ければ停止しないことを確かめる",
    "4: 取消でも確信度の連続回数が進むことを確かめる"
  ]
}
*/
void check_cancellation() {
    {
        CancellationFlag flag;
        EXPECT(!flag.requested());
        flag.request();
        EXPECT(flag.requested());
        flag.request();
        EXPECT(flag.requested());
    }
    {
        // 時間・推論回数・確信度が全部成立していても、取消が優先される。
        auto [now, clock] = make_clock();
        StopPolicyConfig config = budget_config(10);
        config.inference = InferenceCountStopConfig{1};
        config.confidence = ConfidenceStopConfig{0.5, 1};
        InferenceStopPolicy policy(config, clock);
        *now = 10;
        StopObservation observation;
        observation.inference_count = 1;
        observation.confidence = 0.9;
        observation.cancelled = true;
        const StopDecision decision = policy.evaluate(observation);
        EXPECT(decision.stop);
        EXPECT(decision.kind == StopKind::Cancelled);
        EXPECT(!decision.reason.empty());
    }
    {
        // 取消が無ければ、取消の経路は停止を起こさない。
        auto [now, clock] = make_clock();
        InferenceStopPolicy policy(budget_config(100), clock);
        StopObservation observation;
        observation.cancelled = false;
        EXPECT(!policy.evaluate(observation).stop);
    }
    {
        // 取消のあった判定でも、確信度の連続回数は更新される。
        auto [now, clock] = make_clock();
        StopPolicyConfig config = budget_config(100);
        config.confidence = ConfidenceStopConfig{0.5, 5};
        InferenceStopPolicy policy(config, clock);
        StopObservation observation;
        observation.confidence = 0.9;
        observation.cancelled = true;
        EXPECT(policy.evaluate(observation).kind == StopKind::Cancelled);
        EXPECT(policy.confidence_streak() == 1);
    }
}

/*
{
  "責務": {
    "check_three_modes": "時間・収束（確信度）・推論回数の上限の3モードを、それぞれ単独で設定しても動くことを確認する"
  },
  "処理": [
    "1: 時間だけ有効なら時間で止まり、推論回数と確信度では止まらない",
    "2: 確信度だけ有効なら連続成立で止まり、時計と推論回数では止まらない",
    "3: 推論回数だけ有効なら上限で止まり、時計と確信度では止まらない"
  ]
}
*/
void check_three_modes() {
    {
        auto [now, clock] = make_clock();
        InferenceStopPolicy policy(budget_config(100), clock);
        StopObservation observation;
        observation.inference_count = 1000000;
        observation.confidence = 1.0;
        *now = 99;
        EXPECT(!policy.evaluate(observation).stop);
        *now = 100;
        EXPECT(policy.evaluate(observation).kind == StopKind::Time);
    }
    {
        auto [now, clock] = make_clock();
        StopPolicyConfig config;
        config.confidence = ConfidenceStopConfig{0.8, 2};
        InferenceStopPolicy policy(config, clock);
        *now = 1000000000;
        StopObservation observation;
        observation.inference_count = 1000000;
        observation.confidence = 0.9;
        EXPECT(!policy.evaluate(observation).stop);
        EXPECT(policy.evaluate(observation).kind == StopKind::Confidence);
    }
    {
        auto [now, clock] = make_clock();
        StopPolicyConfig config;
        config.inference = InferenceCountStopConfig{3};
        InferenceStopPolicy policy(config, clock);
        *now = 1000000000;
        StopObservation observation;
        observation.inference_count = 2;
        observation.confidence = 1.0;
        EXPECT(!policy.evaluate(observation).stop);
        observation.inference_count = 3;
        EXPECT(policy.evaluate(observation).kind == StopKind::InferenceCount);
    }
}

/*
{
  "責務": {
    "check_inf_mode": "inf モードは収束では止まらず、実装上の上限と取消でだけ止まり、JSONへ往復できることを確認する #56"
  },
  "処理": [
    "1: 設定は時間と確信度を持たず、推論回数の上限が実装上の上限になることを確かめる",
    "2: 確信度1.0が何度続いても、上限に達するまで止まらないことを確かめる",
    "3: 上限の1つ手前では止まらず、上限到達で推論回数停止になることを確かめる",
    "4: 取消要求は最優先で止めることを確かめる",
    "5: JSONへ書いて読み直しても同じ設定になることを確かめる"
  ]
}
*/
void check_inf_mode() {
    const StopPolicyConfig config = make_inf_mode_config();
    EXPECT(!config.time.has_value());
    EXPECT(!config.confidence.has_value());
    EXPECT(config.inference.has_value());
    EXPECT(config.inference->max_inferences == kImplementationInferenceLimit);
    {
        auto [now, clock] = make_clock();
        *now = 1000000000;
        InferenceStopPolicy policy(config, clock);
        StopObservation observation;
        observation.confidence = 1.0;
        for (std::uint64_t i = 0; i < 100; ++i) {
            observation.inference_count = i;
            EXPECT(!policy.evaluate(observation).stop);
        }
        observation.inference_count = kImplementationInferenceLimit - 1;
        EXPECT(!policy.evaluate(observation).stop);
        observation.inference_count = kImplementationInferenceLimit;
        EXPECT(policy.evaluate(observation).kind == StopKind::InferenceCount);
    }
    {
        auto [now, clock] = make_clock();
        InferenceStopPolicy policy(config, clock);
        StopObservation observation;
        observation.cancelled = true;
        EXPECT(policy.evaluate(observation).kind == StopKind::Cancelled);
    }
    {
        const std::string json = serialize_inference_stop_policy(config);
        const StopPolicyConfig parsed = parse_inference_stop_policy(json);
        EXPECT(!parsed.time.has_value());
        EXPECT(!parsed.confidence.has_value());
        EXPECT(parsed.inference.has_value());
        EXPECT(parsed.inference->max_inferences == kImplementationInferenceLimit);
        EXPECT(serialize_inference_stop_policy(parsed) == json);
    }
}

/*
{
  "責務": {
    "check_policy_interface":"共通インターフェース経由でも判定と取消が同じように動くことを確認する"
  },
  "処理": [
    "1: StopPolicy の参照から評価し、結果を確かめる",
    "2: 取消要求は共通インターフェース経由でも最優先になることを確かめる"
  ]
}
*/
void check_policy_interface() {
    auto [now, clock] = make_clock();
    InferenceStopPolicy concrete(budget_config(10), clock);
    StopPolicy& policy = concrete;
    StopObservation observation;
    *now = 5;
    EXPECT(!policy.evaluate(observation).stop);
    observation.cancelled = true;
    EXPECT(policy.evaluate(observation).kind == StopKind::Cancelled);
}

} // namespace

/*
{
  "責務": {
    "check_time_and_con_modes": "time と con のモード生成が条件を混同せず、不正値を拒否することを確認する"
  },
  "処理": [
    "1: time は時間だけを持つことを確かめる",
    "2: con は確信度と実装上の上限を持ち、時間を持たないことを確かめる",
    "3: 不正な設定が例外になることを確かめる"
  ]
}
*/
void check_time_and_con_modes() {
    TimeStopConfig time;
    time.budget = std::chrono::milliseconds{100};
    const StopPolicyConfig time_mode = make_time_mode_config(time);
    EXPECT(time_mode.time.has_value());
    EXPECT(!time_mode.inference.has_value());
    EXPECT(!time_mode.confidence.has_value());

    const StopPolicyConfig con_mode = make_con_mode_config(ConfidenceStopConfig{0.5, 2});
    EXPECT(!con_mode.time.has_value());
    EXPECT(con_mode.confidence.has_value());
    EXPECT(con_mode.inference->max_inferences == kImplementationInferenceLimit);

    bool time_rejected = false;
    try {
        static_cast<void>(make_time_mode_config(TimeStopConfig{}));
    } catch (const InferenceStopPolicyError& error) {
        time_rejected = error.code() == InferenceStopPolicyErrorCode::MissingTimeLimit;
    }
    EXPECT(time_rejected);

    bool con_rejected = false;
    try {
        static_cast<void>(make_con_mode_config(ConfidenceStopConfig{2.0, 1}));
    } catch (const InferenceStopPolicyError& error) {
        con_rejected = error.code() == InferenceStopPolicyErrorCode::InvalidThreshold;
    }
    EXPECT(con_rejected);
}

/*
{
  "責務": {
    "check_convergence_hook": "収束hookの呼び出し回数、停止種別、優先順位を確認する"
  },
  "処理": [
    "1: hookが真になった判定でConvergence停止になることを確かめる",
    "2: 取消と推論回数の上限がhookより優先し、hookは毎回呼ばれることを確かめる",
    "3: hookだけの設定は拒否することを確かめる"
  ]
}
*/
void check_convergence_hook() {
    int calls = 0;
    const ConvergenceHook hook = [&calls](const StopObservation& observation) {
        ++calls;
        return observation.inference_count >= 3;
    };
    StopPolicyConfig config;
    config.inference = InferenceCountStopConfig{5};
    InferenceStopPolicy policy(config, MillisecondClock{}, hook);
    StopObservation observation;
    observation.inference_count = 2;
    EXPECT(!policy.evaluate(observation).stop);
    observation.inference_count = 3;
    EXPECT(policy.evaluate(observation).kind == StopKind::Convergence);
    observation.inference_count = 5;
    EXPECT(policy.evaluate(observation).kind == StopKind::InferenceCount);
    observation.cancelled = true;
    EXPECT(policy.evaluate(observation).kind == StopKind::Cancelled);
    EXPECT(calls == 4);
    EXPECT(to_string(StopKind::Convergence) == "convergence");

    bool rejected = false;
    try {
        InferenceStopPolicy bare(StopPolicyConfig{}, MillisecondClock{}, hook);
    } catch (const InferenceStopPolicyError& error) {
        rejected = error.code() == InferenceStopPolicyErrorCode::NoStopKindEnabled;
    }
    EXPECT(rejected);
}

/*
    {
      "責務": {
        "main": "全検査群を実行し、失敗があれば終了コード1を返す"
      },
      "処理": [
        "1: 検査群を順に実行する",
        "2: 失敗件数に応じて結果行を出す"
      ],
      "戻り値": {
        "exit_code": "0は成功、1は失敗"
      },
      "副作用": {
        "標準出力・標準エラー": "結果行を書く"
      }
    }
*/
int main() {
    check_review_regressions();
    check_time_stop();
    check_inference_count_stop();
    check_confidence_stop();
    check_combiner();
    check_policy_behavior();
    check_validation();
    check_serialization();
    check_parse_rejections();
    check_parse_limits();
    check_misc();
    check_cancellation();
    check_three_modes();
    check_inf_mode();
    check_time_and_con_modes();
    check_convergence_hook();
    check_policy_interface();

    if (g_failures != 0) {
        std::cerr << "FAILED: " << g_failures << " of " << g_assertions << " checks\n";
        return 1;
    }
    std::cout << "PASS: " << g_assertions << " checks\n";
    return 0;
}
