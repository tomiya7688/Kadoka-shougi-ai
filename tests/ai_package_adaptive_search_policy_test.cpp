#include "kadoka/ai_package/adaptive_search_policy.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <string>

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
    "capture_policy_error": "関数を実行し、投げられた適応探索の例外を値として取り出す"
  },
  "引数": {
    "fn": "実行する関数"
  },
  "戻り値": {
    "error": "投げられた例外（無ければ空）"
  }
}
*/
template <typename Fn> std::optional<AdaptiveSearchPolicyError> capture_policy_error(Fn fn) {
    try {
        fn();
    } catch (const AdaptiveSearchPolicyError& error) {
        return error;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "valid_convergence": "検査を通る収束の条件を作る（テスト用の値）"
  },
  "戻り値": {
    "config": "最小確信度0.8、評価値の変動10cp以内、連続2回"
  }
}
*/
ConvergenceConfig valid_convergence() {
    ConvergenceConfig config{};
    config.min_confidence = 0.8;
    config.max_score_delta_cp = 10;
    config.stable_iterations = 2;
    return config;
}

/*
{
  "責務": {
    "make_observation": "最善手・評価値・確信度つきの観測を作る"
  },
  "引数": {
    "move": "最善手",
    "score": "評価値（cp）",
    "confidence": "確信度"
  },
  "戻り値": {
    "observation": "観測"
  }
}
*/
ConvergenceObservation make_observation(const std::string& move, std::int32_t score, std::optional<double> confidence) {
    ConvergenceObservation observation{};
    observation.best_move = move;
    observation.score_cp = score;
    observation.confidence = confidence;
    return observation;
}

/*
{
  "責務": {
    "check_names": "停止モード・停止理由・失敗コードの英字の名前が安定していることを確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_names() {
    EXPECT(to_string(SearchStopMode::Time) == "time");
    EXPECT(to_string(SearchStopMode::Convergence) == "con");
    EXPECT(to_string(SearchStopMode::Full) == "inf");
    EXPECT(to_string(AdaptiveStopReason::None) == "none");
    EXPECT(to_string(AdaptiveStopReason::TimeLimit) == "time_limit");
    EXPECT(to_string(AdaptiveStopReason::Converged) == "converged");
    EXPECT(to_string(AdaptiveSearchPolicyErrorCode::NullClock) == "NullClock");
    EXPECT(to_string(AdaptiveSearchPolicyErrorCode::InvalidConfidence) == "InvalidConfidence");
}

/*
{
  "責務": {
    "check_default_is_full": "既定の停止モードがinf（Full）で、検査を通ることを確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_default_is_full() {
    const AdaptiveSearchPolicy policy{};
    EXPECT(policy.mode == SearchStopMode::Full);
    EXPECT(!policy.time_limit.has_value());
    EXPECT(!capture_policy_error([&] { validate_adaptive_search_policy(policy); }).has_value());
}

/*
{
  "責務": {
    "check_validation": "時間・収束・探索上限の組み合わせが仕様どおり拒否されるかを確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_validation() {
    AdaptiveSearchPolicy time_missing{};
    time_missing.mode = SearchStopMode::Time;
    time_missing.convergence = valid_convergence();
    auto error = capture_policy_error([&] { validate_adaptive_search_policy(time_missing); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::MissingTimeLimit);
    EXPECT(error.has_value() && error->field() == "time_limit");

    AdaptiveSearchPolicy time_zero = time_missing;
    time_zero.time_limit = std::chrono::milliseconds(0);
    error = capture_policy_error([&] { validate_adaptive_search_policy(time_zero); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::NonPositiveTimeLimit);

    AdaptiveSearchPolicy time_no_convergence = time_missing;
    time_no_convergence.time_limit = std::chrono::milliseconds(1000);
    time_no_convergence.convergence = ConvergenceConfig{};
    error = capture_policy_error([&] { validate_adaptive_search_policy(time_no_convergence); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::ZeroStableIterations);

    AdaptiveSearchPolicy time_ok = time_missing;
    time_ok.time_limit = std::chrono::milliseconds(1000);
    time_ok.node_limit = 100;
    EXPECT(!capture_policy_error([&] { validate_adaptive_search_policy(time_ok); }).has_value());

    AdaptiveSearchPolicy con_with_time{};
    con_with_time.mode = SearchStopMode::Convergence;
    con_with_time.convergence = valid_convergence();
    con_with_time.time_limit = std::chrono::milliseconds(1000);
    error = capture_policy_error([&] { validate_adaptive_search_policy(con_with_time); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::TimeLimitNotAllowed);

    AdaptiveSearchPolicy con_ok = con_with_time;
    con_ok.time_limit.reset();
    EXPECT(!capture_policy_error([&] { validate_adaptive_search_policy(con_ok); }).has_value());

    AdaptiveSearchPolicy con_nan = con_ok;
    con_nan.convergence.min_confidence = std::numeric_limits<double>::quiet_NaN();
    error = capture_policy_error([&] { validate_adaptive_search_policy(con_nan); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::InvalidMinConfidence);

    AdaptiveSearchPolicy con_range = con_ok;
    con_range.convergence.min_confidence = 1.5;
    error = capture_policy_error([&] { validate_adaptive_search_policy(con_range); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::InvalidMinConfidence);

    AdaptiveSearchPolicy con_delta = con_ok;
    con_delta.convergence.max_score_delta_cp = -1;
    error = capture_policy_error([&] { validate_adaptive_search_policy(con_delta); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::NegativeScoreDelta);

    AdaptiveSearchPolicy con_zero = con_ok;
    con_zero.convergence.stable_iterations = 0;
    error = capture_policy_error([&] { validate_adaptive_search_policy(con_zero); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::ZeroStableIterations);

    AdaptiveSearchPolicy full_with_time{};
    full_with_time.time_limit = std::chrono::milliseconds(1000);
    error = capture_policy_error([&] { validate_adaptive_search_policy(full_with_time); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::TimeLimitNotAllowed);

    AdaptiveSearchPolicy full_with_node{};
    full_with_node.node_limit = 1000;
    error = capture_policy_error([&] { validate_adaptive_search_policy(full_with_node); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::NodeOrDepthLimitInFull);

    AdaptiveSearchPolicy full_with_depth{};
    full_with_depth.depth_limit = 4U;
    error = capture_policy_error([&] { validate_adaptive_search_policy(full_with_depth); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::NodeOrDepthLimitInFull);
}

/*
{
  "責務": {
    "check_convergence_detector": "最善手・評価値・確信度の条件が連続して満たされた時だけ収束すると確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_convergence_detector() {
    ConvergenceDetector detector(valid_convergence());

    /* 初回は比較対象が無いので、収束しない */
    EXPECT(!detector.observe(make_observation("7g7f", 100, 0.9)));
    EXPECT(detector.stable_count() == 0);
    /* 1回目の連続安定 */
    EXPECT(!detector.observe(make_observation("7g7f", 105, 0.9)));
    EXPECT(detector.stable_count() == 1);
    /* 最善手が変わると、安定回数は0に戻る */
    EXPECT(!detector.observe(make_observation("2g2f", 105, 0.9)));
    EXPECT(detector.stable_count() == 0);
    /* 評価値の差が上限を超えると、安定回数は0に戻る */
    EXPECT(!detector.observe(make_observation("2g2f", 120, 0.9)));
    EXPECT(detector.stable_count() == 0);
    /* 確信度が下限未満だと、安定とみなさない */
    EXPECT(!detector.observe(make_observation("2g2f", 121, 0.5)));
    EXPECT(detector.stable_count() == 0);
    /* 確信度が無い観測も、安定とみなさない */
    EXPECT(!detector.observe(make_observation("2g2f", 121, std::nullopt)));
    EXPECT(detector.stable_count() == 0);
    /* 連続して2回満たすと収束する */
    EXPECT(!detector.observe(make_observation("2g2f", 121, 0.95)));
    EXPECT(detector.observe(make_observation("2g2f", 121, 0.95)));
    EXPECT(detector.stable_count() == 2);

    /* 評価値の差がちょうど上限なら安定とみなす */
    ConvergenceDetector boundary(valid_convergence());
    (void)boundary.observe(make_observation("7g7f", 0, 1.0));
    EXPECT(!boundary.observe(make_observation("7g7f", 10, 1.0)));
    EXPECT(boundary.stable_count() == 1);

    /* 確信度がNaNなら例外にし、状態を変えない */
    ConvergenceDetector invalid(valid_convergence());
    (void)invalid.observe(make_observation("7g7f", 0, 1.0));
    (void)invalid.observe(make_observation("7g7f", 0, 1.0));
    const auto error = capture_policy_error(
        [&] { (void)invalid.observe(make_observation("7g7f", 0, std::numeric_limits<double>::quiet_NaN())); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::InvalidConfidence);
    EXPECT(invalid.stable_count() == 1);
}

/*
{
  "責務": {
    "check_full_never_stops": "inf（Full）は、収束・確信度・探索量では止まらないと確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_full_never_stops() {
    AdaptiveSearchPolicy policy{};
    policy.convergence = valid_convergence();
    AdaptiveStopController controller(policy, MillisecondClock{});
    EXPECT(controller.mode() == SearchStopMode::Full);

    /* 同じ最善手・同じ評価値・確信度1.0で何度観測しても止まらない */
    bool stopped = false;
    for (int i = 0; i < 1000; ++i) {
        if (controller.observe(make_observation("7g7f", 0, 1.0)) != AdaptiveStopReason::None) {
            stopped = true;
        }
    }
    EXPECT(!stopped);
    EXPECT(controller.reason() == AdaptiveStopReason::None);
    EXPECT(controller.stable_count() == 0);
}

/*
{
  "責務": {
    "check_convergence_mode": "con は連続安定の条件を満たした時だけ停止し、時計を使わないと確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_convergence_mode() {
    AdaptiveSearchPolicy policy{};
    policy.mode = SearchStopMode::Convergence;
    policy.convergence = valid_convergence();
    AdaptiveStopController controller(policy, MillisecondClock{});

    EXPECT(controller.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::None);
    EXPECT(controller.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::None);
    EXPECT(controller.stable_count() == 1);
    EXPECT(controller.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::Converged);
    EXPECT(controller.reason() == AdaptiveStopReason::Converged);
    /* 停止後は状態を変えず、同じ理由を返す */
    EXPECT(controller.observe(make_observation("2g2f", 900, 0.0)) == AdaptiveStopReason::Converged);
    EXPECT(controller.stable_count() == 2);
}

/*
{
  "責務": {
    "check_time_mode": "time は時間上限で止まり、収束で早期終了でき、両方成立時は時間上限を優先すると確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_time_mode() {
    std::int64_t now_ms = 0;
    MillisecondClock clock = [&now_ms] { return std::chrono::milliseconds(now_ms); };

    /* 時間上限の手前では続行し、上限に達したら時間上限で止まる */
    AdaptiveSearchPolicy limit_policy{};
    limit_policy.mode = SearchStopMode::Time;
    limit_policy.time_limit = std::chrono::milliseconds(1000);
    limit_policy.convergence = valid_convergence();
    limit_policy.convergence.stable_iterations = 100;
    AdaptiveStopController limit(limit_policy, clock);
    now_ms = 999;
    EXPECT(limit.observe(make_observation("7g7f", 0, 0.1)) == AdaptiveStopReason::None);
    now_ms = 1000;
    EXPECT(limit.observe(make_observation("7g7f", 0, 0.1)) == AdaptiveStopReason::TimeLimit);
    /* 停止理由は保存され、以後は変わらない */
    now_ms = 1500;
    EXPECT(limit.observe(make_observation("7g7f", 0, 0.1)) == AdaptiveStopReason::TimeLimit);
    EXPECT(limit.reason() == AdaptiveStopReason::TimeLimit);

    /* 確信度が十分で収束すれば、上限の前に早期終了する */
    now_ms = 0;
    AdaptiveSearchPolicy early_policy = limit_policy;
    early_policy.convergence.stable_iterations = 2;
    AdaptiveStopController early(early_policy, clock);
    EXPECT(early.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::None);
    now_ms = 100;
    EXPECT(early.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::None);
    now_ms = 200;
    EXPECT(early.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::Converged);

    /* 時間上限と収束が同時に成立したら、時間上限を理由にする */
    now_ms = 0;
    AdaptiveStopController both(early_policy, clock);
    EXPECT(both.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::None);
    EXPECT(both.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::None);
    now_ms = 1000;
    EXPECT(both.observe(make_observation("7g7f", 0, 0.9)) == AdaptiveStopReason::TimeLimit);
    EXPECT(both.stable_count() == 2);

    /* 時計が無いtime モードは拒否する */
    const auto error = capture_policy_error([&] { AdaptiveStopController no_clock(limit_policy, MillisecondClock{}); });
    EXPECT(error.has_value() && error->code() == AdaptiveSearchPolicyErrorCode::NullClock);
}

/*
{
  "責務": {
    "check_misc": "評価値の差の計算が大きな値でも安全で、NaNの確信度が状態を変えないことを確かめる"
  },
  "副作用": {
    "検証": "EXPECTで結果を数える"
  }
}
*/
void check_misc() {
    ConvergenceConfig config{};
    config.min_confidence = 0.0;
    config.max_score_delta_cp = std::numeric_limits<std::int32_t>::max();
    config.stable_iterations = 1;
    ConvergenceDetector detector(config);
    (void)detector.observe(make_observation("7g7f", std::numeric_limits<std::int32_t>::min(), 0.5));
    EXPECT(!detector.observe(make_observation("7g7f", std::numeric_limits<std::int32_t>::max(), 0.5)));
    EXPECT(detector.stable_count() == 0);
}

/*
{
  "責務": "停止モードの方針から Engine 用の制限へ落とす変換が、時間・収束・フル探索の仕様どおりか検査する",
  "処理": [
    "1: Time は方針と対局時計の短い方を時間上限にする",
    "2: Convergence は対局時計があっても時間上限を持たない",
    "3: Full は全ての制限を空にし、ノード上限の指定は拒否する"
  ],
  "副作用": "標準出力と標準エラーへ検査結果を書く"
}
*/
void check_engine_limits() {
    using kadoka::shogi::SearchLimits;
    using std::chrono::milliseconds;
    ConvergenceConfig convergence{};
    convergence.min_confidence = 0.5;
    convergence.max_score_delta_cp = 10;
    convergence.stable_iterations = 2;

    SearchLimits clock_short{};
    clock_short.time_limit = milliseconds(3000);
    SearchLimits clock_long{};
    clock_long.time_limit = milliseconds(8000);
    SearchLimits no_clock{};

    AdaptiveSearchPolicy time_policy{};
    time_policy.mode = SearchStopMode::Time;
    time_policy.time_limit = milliseconds(5000);
    time_policy.convergence = convergence;
    EXPECT(to_engine_search_limits(time_policy, no_clock).time_limit == milliseconds(5000));
    EXPECT(to_engine_search_limits(time_policy, clock_short).time_limit == milliseconds(3000));
    EXPECT(to_engine_search_limits(time_policy, clock_long).time_limit == milliseconds(5000));

    AdaptiveSearchPolicy time_with_nodes = time_policy;
    time_with_nodes.node_limit = 100;
    time_with_nodes.depth_limit = 4;
    const SearchLimits mapped_nodes = to_engine_search_limits(time_with_nodes, no_clock);
    EXPECT(mapped_nodes.node_limit == std::optional<std::uint64_t>(100));
    EXPECT(mapped_nodes.depth_limit == std::optional<unsigned>(4));

    AdaptiveSearchPolicy con_policy{};
    con_policy.mode = SearchStopMode::Convergence;
    con_policy.convergence = convergence;
    con_policy.node_limit = 50;
    const SearchLimits mapped_con = to_engine_search_limits(con_policy, clock_short);
    EXPECT(!mapped_con.time_limit.has_value());
    EXPECT(mapped_con.node_limit == std::optional<std::uint64_t>(50));
    EXPECT(!mapped_con.depth_limit.has_value());

    AdaptiveSearchPolicy full_policy{};
    const SearchLimits mapped_full = to_engine_search_limits(full_policy, clock_short);
    EXPECT(!mapped_full.time_limit.has_value());
    EXPECT(!mapped_full.node_limit.has_value());
    EXPECT(!mapped_full.depth_limit.has_value());

    AdaptiveSearchPolicy full_with_nodes{};
    full_with_nodes.node_limit = 10;
    bool rejected = false;
    try {
        (void)to_engine_search_limits(full_with_nodes, no_clock);
    } catch (const AdaptiveSearchPolicyError& error) {
        rejected = error.code() == AdaptiveSearchPolicyErrorCode::NodeOrDepthLimitInFull;
    }
    EXPECT(rejected);
}

/* clang-format off */
}
/* clang-format on */

int main() {
    check_names();
    check_default_is_full();
    check_validation();
    check_convergence_detector();
    check_full_never_stops();
    check_convergence_mode();
    check_time_mode();
    check_misc();
    check_engine_limits();

    if (g_failures != 0) {
        std::cerr << "FAILED: " << g_failures << " of " << g_assertions << " checks\n";
        return 1;
    }
    std::cout << "PASS: " << g_assertions << " checks\n";
    return 0;
}
