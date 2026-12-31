#include "kadoka/hypernet_adapter/hypernet_adapter.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::hypernet_adapter::AdapterConfig;
using kadoka::hypernet_adapter::compare_memory_and_speed;
using kadoka::hypernet_adapter::ComparisonReport;
using kadoka::hypernet_adapter::ConditionVector;
using kadoka::hypernet_adapter::deserialize_adapter;
using kadoka::hypernet_adapter::FullModelRouter;
using kadoka::hypernet_adapter::HypernetAdapter;
using kadoka::hypernet_adapter::StrengthReport;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "エラー": { "runtime_error": "期待条件が偽の時" },
  "処理": ["条件が偽なら試験を失敗させる"],
  "戻り値": "なし"
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの浮動小数が許容誤差内で等しいかを判定する" },
  "引数": { "left": "左の値", "right": "右の値", "tolerance": "許容誤差" },
  "戻り値": { "equal": "許容誤差内なら true" },
  "処理": ["許容誤差内かを比較する"]
}
*/
bool near(const double left, const double right, const double tolerance) {
    return std::fabs(left - right) <= tolerance;
}

/*
{
  "責務": { "make_condition": "テスト用の条件を作る" },
  "引数": {
    "opponent": "相手埋め込み",
    "phase": "局面段階",
    "family": "定跡系統",
    "risk": "リスク選好",
    "budget": "計算予算"
  },
  "戻り値": { "condition": "作った条件" },
  "処理": ["試験用の条件を組み立てる"]
}
*/
ConditionVector make_condition(std::vector<double> opponent, const double phase, const std::size_t family,
                               const double risk, const double budget) {
    ConditionVector condition;
    condition.opponent_embedding = std::move(opponent);
    condition.game_phase = phase;
    condition.opening_family = family;
    condition.risk_profile = risk;
    condition.compute_budget = budget;
    return condition;
}

/*
{
  "責務": { "test_feature_layout": "特徴量の並びと長さが設計どおりかを確かめる" },
  "処理": ["条件を特徴量へ変換する", "one-hot と定数1の位置を確かめる"],
  "エラー": { "runtime_error": "並びが違う時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_feature_layout() {
    const HypernetAdapter adapter(AdapterConfig{2, 3, 4});
    require(adapter.feature_dim() == 9, "feature dimension must be opponent + 1 + family + 3");
    const auto features = adapter.encode(make_condition({0.5, -0.5}, 0.25, 1, 0.75, 0.1));
    const std::vector<double> expected{0.5, -0.5, 0.25, 0.0, 1.0, 0.0, 0.75, 0.1, 1.0};
    require(features.size() == expected.size(), "encoded length mismatch");
    for (std::size_t i = 0; i < expected.size(); ++i)
        require(near(features[i], expected[i], 1e-12), "encoded feature mismatch");
}

/*
{
  "責務": { "test_zero_initial_adapter": "初期の adapter が0で、基盤モデルと同じ挙動になることを確かめる" },
  "処理": ["生成した adapter が全部0か確かめる", "スコアが基盤の内積と一致するか確かめる"],
  "エラー": { "runtime_error": "初期値が0でない時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_zero_initial_adapter() {
    const HypernetAdapter adapter(AdapterConfig{2, 3, 4});
    const auto condition = make_condition({0.1, 0.2}, 0.5, 2, 0.5, 0.5);
    for (const double value : adapter.generate(condition))
        require(value == 0.0, "initial adapter must be zero");
    const std::vector<double> base{1.0, -2.0, 0.5, 3.0};
    const std::vector<double> move{0.5, 1.0, 2.0, -1.0};
    const double expected = 1.0 * 0.5 + (-2.0) * 1.0 + 0.5 * 2.0 + 3.0 * (-1.0);
    require(near(adapter.score(condition, base, move), expected, 1e-12), "initial score must equal base score");
}

/*
{
  "責務": { "test_invalid_inputs": "不正な条件・次元・学習率が invalid_argument で拒否されることを確かめる" },
  "処理": ["次元0を拒否する", "範囲外・長さ違い・有限でない値を拒否する", "負の学習率を拒否する"],
  "エラー": { "runtime_error": "拒否されるべき入力が通った時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_invalid_inputs() {
    bool rejected = false;
    try {
        const HypernetAdapter bad(AdapterConfig{0, 3, 4});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero dimension must be rejected");

    HypernetAdapter adapter(AdapterConfig{2, 3, 4});
    const std::vector<double> base(4, 0.0);
    const std::vector<double> move(4, 1.0);
    const std::vector<ConditionVector> bad_conditions{
        make_condition({0.1, 0.2}, 1.5, 0, 0.5, 0.5),  make_condition({0.1, 0.2}, 0.5, 3, 0.5, 0.5),
        make_condition({0.1}, 0.5, 0, 0.5, 0.5),       make_condition({0.1, 0.2}, 0.5, 0, std::nan(""), 0.5),
        make_condition({0.1, 0.2}, 0.5, 0, 0.5, -0.1),
    };
    for (const auto& condition : bad_conditions) {
        rejected = false;
        try {
            (void)adapter.score(condition, base, move);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid condition must be rejected");
    }

    const std::vector<double> short_move(3, 1.0);
    rejected = false;
    try {
        (void)adapter.score(make_condition({0.1, 0.2}, 0.5, 0, 0.5, 0.5), base, short_move);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "move feature length mismatch must be rejected");

    rejected = false;
    try {
        adapter.update(make_condition({0.1, 0.2}, 0.5, 0, 0.5, 0.5), base, move, 1.0, -0.1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative learning rate must be rejected");
}

/*
{
  "責務": { "test_update_shrinks_error": "1回の更新で、同じ局面の誤差が (1 - 学習率) 倍に縮むことを確かめる" },
  "処理": ["更新前の誤差を取る", "学習率0.5で1回更新する", "更新後の誤差が半分になるか確かめる"],
  "エラー": { "runtime_error": "誤差が期待どおりに縮まない時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_update_shrinks_error() {
    HypernetAdapter adapter(AdapterConfig{2, 3, 4});
    const auto condition = make_condition({0.3, -0.4}, 0.6, 1, 0.2, 0.9);
    const std::vector<double> base{0.1, 0.2, -0.3, 0.4};
    const std::vector<double> move{1.0, -2.0, 0.5, 1.5};
    const double target = 2.0;
    const double before = adapter.score(condition, base, move) - target;
    const double reported = adapter.update(condition, base, move, target, 0.5);
    require(near(reported, before, 1e-12), "update must return the error before the step");
    const double after = adapter.score(condition, base, move) - target;
    require(near(after, 0.5 * before, 1e-9), "error must shrink by (1 - learning rate)");
}

/*
{
  "責務": { "test_conditions_learn_distinct_behaviour": "条件ごとの目標値へ、同じ基盤と候補手から別々に収束することを確かめる" },
  "処理": [
    "線形の正解写像から条件ごとの目標値を作る",
    "条件と候補手の組を巡回して正規化LMSで更新する",
    "全組の誤差が許容内に入り、条件ごとの adapter が異なることを確かめる"
  ],
  "エラー": { "runtime_error": "収束しない、または条件ごとの違いが無い時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_conditions_learn_distinct_behaviour() {
    const AdapterConfig config{2, 3, 4};
    HypernetAdapter adapter(config);
    const std::size_t feature_dim = adapter.feature_dim();

    /* 正解の写像: 行 i、列 j の要素を決まった値にする（既知の線形写像）。 */
    std::vector<double> truth(config.target_dim * feature_dim);
    for (std::size_t row = 0; row < config.target_dim; ++row)
        for (std::size_t column = 0; column < feature_dim; ++column)
            truth[row * feature_dim + column] = 0.1 * static_cast<double>((row * 7 + column * 3) % 5) - 0.2;

    const std::vector<ConditionVector> conditions{
        make_condition({0.9, 0.1}, 0.1, 0, 0.2, 0.3),
        make_condition({0.2, 0.8}, 0.5, 1, 0.6, 0.4),
        make_condition({0.5, 0.5}, 0.8, 2, 0.9, 0.7),
        make_condition({0.1, 0.4}, 0.9, 0, 0.1, 0.8),
    };
    const std::vector<std::vector<double>> moves{
        {1.0, 0.0, 0.5, -1.0},
        {0.2, 1.0, -0.5, 0.7},
    };
    const std::vector<double> base(config.target_dim, 0.0);

    struct Sample {
        ConditionVector condition;
        std::vector<double> move;
        double target;
    };
    std::vector<Sample> samples;
    for (const auto& condition : conditions) {
        const auto features = adapter.encode(condition);
        for (const auto& move : moves) {
            double target = 0.0;
            for (std::size_t row = 0; row < config.target_dim; ++row) {
                double generated = 0.0;
                for (std::size_t column = 0; column < feature_dim; ++column)
                    generated += truth[row * feature_dim + column] * features[column];
                target += generated * move[row];
            }
            samples.push_back(Sample{condition, move, target});
        }
    }

    for (int sweep = 0; sweep < 500; ++sweep)
        for (const auto& sample : samples)
            adapter.update(sample.condition, base, sample.move, sample.target);

    for (const auto& sample : samples)
        require(near(adapter.score(sample.condition, base, sample.move), sample.target, 1e-6),
                "learned score must reach the target for every condition");

    const auto first = adapter.generate(conditions[0]);
    const auto second = adapter.generate(conditions[1]);
    double difference = 0.0;
    for (std::size_t i = 0; i < first.size(); ++i)
        difference += std::fabs(first[i] - second[i]);
    require(difference > 1e-3, "different conditions must produce different adapters");
}

/*
{
  "責務": { "test_memory_accounting": "生成行列のメモリ量が target_dim × feature_dim × double になることを確かめる" },
  "処理": ["要素数を確かめる", "バイト数を確かめる"],
  "エラー": { "runtime_error": "数が合わない時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_memory_accounting() {
    const HypernetAdapter adapter(AdapterConfig{2, 3, 4});
    require(adapter.parameter_count() == 36, "parameter count must be target_dim × feature_dim");
    require(adapter.memory_bytes() == 36 * sizeof(double), "memory bytes must match parameter count");
}

/*
{
  "責務": { "test_router_selects_nearest_model": "完全モデル routing が最も近い代表条件のモデルを選ぶことを確かめる" },
  "処理": [
    "近い条件が正しいモデルへ向くか確かめる",
    "距離が同じ代表条件では先のモデルを選ぶか確かめる",
    "メモリ量が全モデル分になるか確かめる"
  ],
  "エラー": { "runtime_error": "選択やメモリ量が期待と違う時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_router_selects_nearest_model() {
    const AdapterConfig config{2, 3, 4};
    const FullModelRouter router(
        config, {make_condition({0.0, 0.0}, 0.0, 0, 0.0, 0.0), make_condition({1.0, 1.0}, 1.0, 2, 1.0, 1.0)},
        {std::vector<double>(4, 1.0), std::vector<double>(4, 2.0)});
    const std::vector<double> move(4, 1.0);
    require(router.route(make_condition({0.1, 0.0}, 0.1, 0, 0.0, 0.1)) == 0, "near condition must select model 0");
    require(router.route(make_condition({0.9, 1.0}, 0.9, 2, 1.0, 0.9)) == 1, "near condition must select model 1");
    require(near(router.score(make_condition({0.9, 1.0}, 0.9, 2, 1.0, 0.9), move), 8.0, 1e-12),
            "score must use the selected full model");
    require(router.memory_bytes() == 2 * 4 * sizeof(double), "routing memory must count every full model");

    const FullModelRouter tied(
        config, {make_condition({0.0, 0.0}, 0.0, 0, 0.0, 0.0), make_condition({0.0, 0.0}, 0.0, 0, 0.0, 0.0)},
        {std::vector<double>(4, 1.0), std::vector<double>(4, 2.0)});
    require(tied.route(make_condition({0.0, 0.0}, 0.0, 0, 0.0, 0.0)) == 0, "tie must select the earlier model");
}

/*
{
  "責務": { "test_comparison_report": "メモリ量と時間の比較が出ることを確かめる" },
  "処理": ["報告のメモリ量を確かめる", "時間が有限の非負値か確かめる", "空の条件を拒否するか確かめる"],
  "エラー": { "runtime_error": "報告が期待と違う時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_comparison_report() {
    const AdapterConfig config{2, 3, 4};
    const HypernetAdapter adapter(config);
    const FullModelRouter router(
        config, {make_condition({0.0, 0.0}, 0.0, 0, 0.0, 0.0), make_condition({1.0, 1.0}, 1.0, 2, 1.0, 1.0)},
        {std::vector<double>(4, 1.0), std::vector<double>(4, 2.0)});
    const std::vector<double> base(4, 0.0);
    const std::vector<double> move(4, 1.0);
    const std::vector<ConditionVector> conditions{
        make_condition({0.0, 0.0}, 0.0, 0, 0.0, 0.0),
        make_condition({1.0, 1.0}, 1.0, 2, 1.0, 1.0),
    };
    const ComparisonReport report = compare_memory_and_speed(adapter, router, base, move, conditions, 3);
    require(report.adapter_bytes == adapter.memory_bytes(), "adapter bytes must be reported");
    require(report.routing_bytes == router.memory_bytes(), "routing bytes must be reported");
    require(std::isfinite(report.adapter_ns_per_score) && report.adapter_ns_per_score >= 0.0,
            "adapter time must be finite and non-negative");
    require(std::isfinite(report.routing_ns_per_score) && report.routing_ns_per_score >= 0.0,
            "routing time must be finite and non-negative");

    bool rejected = false;
    try {
        (void)compare_memory_and_speed(adapter, router, base, move, std::vector<ConditionVector>{}, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty conditions must be rejected");
}

/*
{
  "責務": { "test_strength_comparison": "対局結果の件数から得点率と差が正しく求まり、対局数0を拒否することを確かめる" },
  "処理": [
    "勝ち3・引き分け1・負け0と勝ち1・引き分け0・負け3の得点率と差を確かめる",
    "同じ件数の比較で差が0になることを確かめる",
    "どちらかの対局数が0の時に例外になることを確かめる"
  ],
  "エラー": { "runtime_error": "期待と違う時" },
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_strength_comparison() {
    using kadoka::hypernet_adapter::compare_strength;
    using kadoka::hypernet_adapter::StrengthTally;

    const StrengthReport report = compare_strength(StrengthTally{3, 1, 0}, StrengthTally{1, 0, 3});
    require(report.adapter_games == 4 && report.routing_games == 4, "game counts must be reported");
    require(near(report.adapter_score_rate, 0.875, 1e-12), "adapter score rate must be (3 + 0.5) / 4");
    require(near(report.routing_score_rate, 0.25, 1e-12), "routing score rate must be 1 / 4");
    require(near(report.score_rate_difference, 0.625, 1e-12), "difference must be adapter minus routing");

    const StrengthReport even = compare_strength(StrengthTally{2, 2, 2}, StrengthTally{2, 2, 2});
    require(near(even.score_rate_difference, 0.0, 1e-12), "equal tallies must give zero difference");

    bool rejected = false;
    try {
        (void)kadoka::hypernet_adapter::compare_strength(kadoka::hypernet_adapter::StrengthTally{},
                                                         kadoka::hypernet_adapter::StrengthTally{1, 0, 0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a side without games must be rejected");
}

/*
{
  "責務": { "expect_rejected": "deserialize_adapter が入力を拒否することを確かめる" },
  "引数": { "text": "拒否されるべきテキスト", "message": "失敗時の理由" },
  "エラー": { "runtime_error": "拒否されなかった時" },
  "処理": ["保存テキストの復元が拒否されることを確かめる"],
  "戻り値": "なし"
}
*/
void expect_rejected(const std::string& text, const std::string& message) {
    bool rejected = false;
    try {
        (void)deserialize_adapter(text);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, message);
}

/*
{
  "責務": { "test_serialization_round_trip": "保存と読込で次元・生成行列・スコアが完全に一致し、不正な形式を拒否することを確かめる" },
  "処理": [
    "学習で0でない生成行列を作り、保存して読み直す",
    "要素・スコア・再保存のテキストが一致することを確かめる",
    "ヘッダー・要素数・値・末尾の不正を拒否することを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_serialization_round_trip() {
    HypernetAdapter adapter(AdapterConfig{2, 3, 4});
    const std::vector<double> base{0.1, -0.2, 0.3, 0.4};
    const std::vector<double> move{1.0, 0.5, -0.25, 2.0};
    const ConditionVector condition = make_condition({0.5, -1.0}, 0.25, 2, 0.75, 0.5);
    for (int step = 0; step < 3; ++step)
        (void)adapter.update(condition, base, move, 1.0 + step, 0.5);

    const std::string text = kadoka::hypernet_adapter::serialize_adapter(adapter);
    const HypernetAdapter restored = deserialize_adapter(text);

    require(restored.config().opponent_dim == 2 && restored.config().opening_family_count == 3 &&
                restored.config().target_dim == 4,
            "restored dimensions must match");
    require(restored.parameter_count() == adapter.parameter_count(), "restored parameter count must match");
    for (std::size_t i = 0; i < adapter.parameter_count(); ++i)
        require(restored.parameters()[i] == adapter.parameters()[i], "restored parameters must be bitwise equal");
    require(restored.score(condition, base, move) == adapter.score(condition, base, move),
            "restored score must be equal");
    require(kadoka::hypernet_adapter::serialize_adapter(restored) == text,
            "re-serializing must reproduce the same text");

    /* 生成行列が0でない時、保存テキストが 16 進表記の値を含む */
    require(text.find("0x") != std::string::npos, "values must be written in hexadecimal notation");

    HypernetAdapter target(AdapterConfig{2, 3, 4});
    const std::vector<double> wrong_size(adapter.parameter_count() - 1, 0.0);
    bool rejected = false;
    try {
        target.load_parameters(wrong_size);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "load_parameters must reject a wrong size");
    const HypernetAdapter fresh(AdapterConfig{2, 3, 4});
    require(target.score(condition, base, move) == fresh.score(condition, base, move),
            "a rejected load must leave the parameters unchanged");

    std::vector<double> with_nan(adapter.parameter_count(), 0.0);
    with_nan[1] = std::numeric_limits<double>::quiet_NaN();
    rejected = false;
    try {
        target.load_parameters(with_nan);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "load_parameters must reject NaN");

    /* 1行を書き換えた時の拒否 */
    /* after_count は最初の要素行の先頭、first_line はその行の終端の次 */
    const std::size_t after_count = text.find('\n', text.find("parameter_count=")) + 1;
    const std::size_t first_line = text.find('\n', after_count) + 1;
    expect_rejected("kadoka.hypernet_adapter.v0\n" + text.substr(text.find('\n') + 1),
                    "unknown header must be rejected");
    expect_rejected(text + "0x1p0\n", "trailing data must be rejected");
    expect_rejected(text.substr(0, text.size() - 1), "a line without LF must be rejected");
    expect_rejected(text.substr(0, text.rfind('\n', text.size() - 2)), "a truncated text must be rejected");
    expect_rejected(std::string(text).replace(text.find("target_dim=4"), 12, "target_dim=5"),
                    "a dimension mismatch must be rejected");
    expect_rejected(std::string(text).replace(after_count, first_line - after_count, "nan\n"),
                    "a NaN value must be rejected");
    expect_rejected(std::string(text).replace(after_count, first_line - after_count, "inf\n"),
                    "an infinite value must be rejected");
    expect_rejected(std::string(text).replace(after_count, first_line - after_count, " 0x0p+0\n"),
                    "a value with a leading space must be rejected");
    const auto max_dimension = std::to_string(std::numeric_limits<std::size_t>::max());
    expect_rejected("kadoka.hypernet_adapter.v1\nopponent_dim=" + max_dimension +
                        "\nopening_family_count=1\ntarget_dim=1\nparameter_count=0\n",
                    "overflowing feature dimensions must be rejected");
    expect_rejected("kadoka.hypernet_adapter.v1\nopponent_dim=1\nopening_family_count=1\ntarget_dim=" + max_dimension +
                        "\nparameter_count=0\n",
                    "overflowing parameter dimensions must be rejected");
    bool overflow_rejected = false;
    try {
        const HypernetAdapter oversized(AdapterConfig{std::numeric_limits<std::size_t>::max(), 1, 1});
    } catch (const std::invalid_argument&) {
        overflow_rejected = true;
    }
    require(overflow_rejected, "constructor must reject overflowing dimensions");

    expect_rejected(std::string(text).replace(text.find("opponent_dim=2"), 14, "opponent_dim=0"),
                    "a zero dimension must be rejected");
}

/*
{
  "責務": { "test_numeric_boundaries": "極端な有限値と不正な保存形式を検査する" },
  "処理": ["更新・経路選択・対局数の境界を検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_numeric_boundaries() {
    const AdapterConfig config{1, 1, 1};
    const ConditionVector condition = make_condition({0.0}, 0.0, 0, 0.0, 0.0);
    const std::vector<double> base{0.0};
    for (const double magnitude : {1e-155, 1e155}) {
        HypernetAdapter adapter(config);
        const std::vector<double> move{magnitude};
        (void)adapter.update(condition, base, move, 1.0, 0.5);
        require(std::abs(adapter.score(condition, base, move) - 0.5) < 1e-12,
                "scaled updates must remain finite and effective");
    }
    const auto far = make_condition({2e155}, 0.0, 0, 0.0, 0.0);
    const auto near = make_condition({1e155}, 0.0, 0, 0.0, 0.0);
    FullModelRouter router(config, {far, near}, {{1.0}, {2.0}});
    require(router.route(condition) == 1, "routing must compare large distances");
    bool rejected = false;
    try {
        (void)kadoka::hypernet_adapter::compare_strength(
            kadoka::hypernet_adapter::StrengthTally{std::numeric_limits<std::size_t>::max(), 0, 2},
            kadoka::hypernet_adapter::StrengthTally{1, 0, 0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "overflowing game counts must be rejected");
    HypernetAdapter adapter(config);
    const auto text = kadoka::hypernet_adapter::serialize_adapter(adapter);
    const auto start = text.find('\n', text.find("parameter_count=")) + 1;
    const auto end = text.find('\n', start) + 1;
    expect_rejected(std::string(text).replace(start, end - start, "1.5\n"), "decimal values must be rejected");
    expect_rejected(std::string(text).replace(start, end - start, "0x1p-99999\n"), "underflow must be rejected");
}

} /* namespace */

/*
{
  "責務": { "main": "hypernetwork adapter の試験を実行する" },
  "処理": ["各試験を実行し、例外を失敗として報告する"],
  "引数": "なし",
  "戻り値": "成功時0、失敗時1"
}
*/
int main() {
    try {
        test_feature_layout();
        test_zero_initial_adapter();
        test_invalid_inputs();
        test_update_shrinks_error();
        test_conditions_learn_distinct_behaviour();
        test_memory_accounting();
        test_router_selects_nearest_model();
        test_comparison_report();
        test_strength_comparison();
        test_serialization_round_trip();
        test_numeric_boundaries();
    } catch (const std::exception& error) {
        std::cerr << "hypernet_adapter_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "hypernet_adapter_test passed\n";
    return 0;
}
