#undef NDEBUG
#include "kadoka/skill_check/skill_check.hpp"
#include "kadoka/skill_check/skill_check_metrics.hpp"

#include <cassert>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace kadoka::shogi::skill_check;

namespace {

/*
{
  "責務": { "near": "2 つの実数が誤差 1e-9 以内で等しいかを返す" },
  "引数": { "lhs": "比較する一方", "rhs": "比較するもう一方" },
  "戻り値": { "equal": "誤差以内なら true" }
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

/*
{
  "責務": { "make_check": "テスト用の判定記録を作る" },
  "引数": { "skill": "技能 id", "outcome": "判定区分" },
  "戻り値": { "result": "判定の記録" }
}
*/
CheckResult make_check(const std::string& skill, CheckOutcome outcome) {
    return CheckResult{skill, Difficulty::Normal, 50, 10, outcome};
}

/*
{
  "責務": { "test_failure_kind_names": "失敗の種類 14 件の名前が Issue の表記どおりで、重複しないことを検証する" }
}
*/
void test_failure_kind_names() {
    assert(failure_kind_name(FailureKind::BadLuckStreak) == "BAD_LUCK_STREAK");
    assert(failure_kind_name(FailureKind::ComputeSpikeCritical) == "COMPUTE_SPIKE_CRITICAL");
    assert(failure_kind_name(FailureKind::CharacterBuildOverfit) == "CHARACTER_BUILD_OVERFIT");

    std::set<std::string_view> names;
    for (int value = 0; value <= static_cast<int>(FailureKind::CharacterBuildOverfit); ++value) {
        const std::string_view name = failure_kind_name(static_cast<FailureKind>(value));
        assert(!name.empty());
        names.insert(name);
    }
    assert(names.size() == 14);
}

/*
{
  "責務": { "test_outcome_rates": "区分別件数と率を検証し、件数 0 の率が nullopt になることを確かめる" }
}
*/
void test_outcome_rates() {
    SkillOutcomeCounts empty;
    assert(empty.total() == 0);
    assert(!empty.succeeded_rate().has_value());
    assert(!empty.critical_rate().has_value());
    assert(!empty.fumble_rate().has_value());

    SkillOutcomeCounts counts;
    counts.add(CheckOutcome::Success);
    counts.add(CheckOutcome::Critical);
    counts.add(CheckOutcome::Failure);
    counts.add(CheckOutcome::Fumble);
    assert(counts.total() == 4);
    assert(near(*counts.succeeded_rate(), 0.5));
    assert(near(*counts.critical_rate(), 0.25));
    assert(near(*counts.fumble_rate(), 0.25));
}

/*
{
  "責務": { "test_metrics_aggregation": "判定と手の集計、技能別の件数、1 手あたりの判定数を検証する" }
}
*/
void test_metrics_aggregation() {
    SkillCheckMetrics metrics;
    assert(!metrics.checks_per_move().has_value());
    assert(metrics.moves() == 0);
    assert(!metrics.counts_for("deep_read").has_value());

    metrics.record_check(make_check("deep_read", CheckOutcome::Success));
    metrics.record_check(make_check("deep_read", CheckOutcome::Critical));
    metrics.record_check(make_check("deep_read", CheckOutcome::Failure));
    metrics.record_check(make_check("deep_read", CheckOutcome::Fumble));
    metrics.record_check(make_check("evaluation", CheckOutcome::Failure));

    const auto deep = metrics.counts_for("deep_read");
    assert(deep.has_value());
    assert(deep->total() == 4);
    assert(deep->success == 1 && deep->critical == 1 && deep->failure == 1 && deep->fumble == 1);
    assert(metrics.per_skill().size() == 2);
    assert(metrics.counts_for("evaluation")->total() == 1);

    metrics.record_move(2);
    metrics.record_move(4);
    metrics.record_move(0);
    assert(metrics.moves() == 3);
    assert(near(*metrics.checks_per_move(), 2.0));
}

/*
{
  "責務": { "test_label_entropy": "ラベル分布のエントロピーを検証する（1 種類は 0、等分布は ln(種類数)）" }
}
*/
void test_label_entropy() {
    LabelDistribution empty;
    assert(!empty.entropy_nats().has_value());
    assert(empty.total() == 0);
    assert(empty.distinct() == 0);

    LabelDistribution single;
    single.add("7g7f");
    single.add("7g7f");
    assert(single.total() == 2);
    assert(single.distinct() == 1);
    assert(near(*single.entropy_nats(), 0.0));

    LabelDistribution even;
    for (const char* label : {"a", "b"}) {
        even.add(label);
    }
    assert(near(*even.entropy_nats(), std::log(2.0)));

    LabelDistribution four;
    for (const char* label : {"a", "b", "c", "d"}) {
        four.add(label);
    }
    assert(near(*four.entropy_nats(), std::log(4.0)));

    LabelDistribution skewed;
    for (int i = 0; i < 3; ++i) {
        skewed.add("a");
    }
    skewed.add("b");
    const double expected = -(0.75 * std::log(0.75) + 0.25 * std::log(0.25));
    assert(near(*skewed.entropy_nats(), expected));
    assert(skewed.counts().at("a") == 3);
}

/*
{
  "責務": { "test_seed_spread_and_results": "複数 seed の得点の平均・標本分散、対局結果の得点化、番狂わせの割合を検証する（Issue #335 の Luck vs Skill）" },
  "処理": [
    "空・1 件では分散が無いことを確かめる",
    "既知の値 1, 2, 3, 4 の平均 2.5 と標本分散 5/3 を確かめる",
    "対局結果の得点と定義外の結果名の例外を確かめる",
    "番狂わせの割合と勝敗なしの場合を確かめる"
  ]
}
*/
void test_seed_spread_and_results() {
    const SeedSpread empty = summarize_seed_scores({});
    assert(empty.count == 0);
    assert(!empty.mean.has_value());
    assert(!empty.variance.has_value());

    const SeedSpread one = summarize_seed_scores({0.5});
    assert(one.count == 1);
    assert(near(*one.mean, 0.5));
    assert(!one.variance.has_value());

    const SeedSpread four = summarize_seed_scores({1.0, 2.0, 3.0, 4.0});
    assert(four.count == 4);
    assert(near(*four.mean, 2.5));
    assert(near(*four.variance, 5.0 / 3.0));

    const SeedSpread same = summarize_seed_scores({1.0, 1.0, 1.0});
    assert(near(*same.variance, 0.0));

    assert(near(game_score_for_black("black_win"), 1.0));
    assert(near(game_score_for_black("draw"), 0.5));
    assert(near(game_score_for_black("white_win"), 0.0));
    bool thrown = false;
    try {
        (void)game_score_for_black("unknown");
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    assert(near(*upset_rate(1, 4), 0.25));
    assert(near(*upset_rate(0, 3), 0.0));
    assert(!upset_rate(0, 0).has_value());
}

/*
{
  "責務": { "test_catastrophic_loss": "大敗の判定（閾値の境界・既定値・不正入力）と大敗率を検証する" },
  "処理": ["閾値ちょうどは大敗、閾値未満は非大敗を確かめる", "負の値と NaN は例外にする", "負けが 0 件なら率を作らない"]
}
*/
void test_catastrophic_loss() {
    const CatastrophicRule rule{};
    assert(near(rule.deficit_threshold, 8.0));
    assert(is_catastrophic_loss(8.0, rule));
    assert(is_catastrophic_loss(12.0, rule));
    assert(!is_catastrophic_loss(7.5, rule));
    assert(!is_catastrophic_loss(0.0, rule));

    bool thrown = false;
    try {
        (void)is_catastrophic_loss(-1.0, rule);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    thrown = false;
    try {
        (void)is_catastrophic_loss(std::nan(""), rule);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    assert(near(*catastrophic_loss_rate(1, 4), 0.25));
    assert(!catastrophic_loss_rate(0, 0).has_value());
}

/*
{
  "責務": { "test_check_granularity": "判定の粒度ごとの判定点（Fine・Medium・Coarse）と名前を検証する" },
  "処理": ["Medium は既存の 3 段階を判定する", "Coarse は実行の段階だけにする", "Fine は候補ごとの判定を加える"]
}
*/
void test_check_granularity() {
    const CheckPlan medium = check_plan_for(CheckGranularity::Medium);
    assert(medium.evaluation && medium.deep_read && medium.execution && !medium.per_candidate);
    assert(checkpoint_count(medium) == 3);

    const CheckPlan coarse = check_plan_for(CheckGranularity::Coarse);
    assert(!coarse.evaluation && !coarse.deep_read && coarse.execution && !coarse.per_candidate);
    assert(checkpoint_count(coarse) == 1);

    const CheckPlan fine = check_plan_for(CheckGranularity::Fine);
    assert(fine.evaluation && fine.deep_read && fine.execution && fine.per_candidate);
    assert(checkpoint_count(fine) == 3);

    assert(granularity_name(CheckGranularity::Fine) == "fine");
    assert(granularity_name(CheckGranularity::Medium) == "medium");
    assert(granularity_name(CheckGranularity::Coarse) == "coarse");
}

} /* namespace */

int main() {
    test_failure_kind_names();
    test_outcome_rates();
    test_metrics_aggregation();
    test_label_entropy();
    test_seed_spread_and_results();
    test_catastrophic_loss();
    test_check_granularity();
    return 0;
}
