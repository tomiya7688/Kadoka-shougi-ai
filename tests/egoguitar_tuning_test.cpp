#undef NDEBUG
#include "kadoka/egoguitar/tuning.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::egoguitar;

namespace {

// {
//   責務: [expect_invalid: std::invalid_argument が投げられることを確かめる],
//   引数: [body: 試す処理],
//   戻り値: [なし。投げられなければ assert で落ちる]
// }
template <typename Fn> void expect_invalid(Fn body) {
    bool thrown = false;
    try {
        body();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

// {
//   責務: [near: 2 つの実数がほぼ等しいかを確かめる],
//   引数: [lhs: 一方の値] [rhs: もう一方の値] [tolerance: 許容差],
//   戻り値: [差が許容差以内なら true]
// }
bool near(double lhs, double rhs, double tolerance) {
    return std::fabs(lhs - rhs) <= tolerance;
}

// {
//   責務: [tally_of: 勝ち・引き分け・負けの件数から集計を作る],
//   引数: [wins: 勝ち] [draws: 引き分け] [losses: 負け],
//   戻り値: [集計]
// }
LeagueTally tally_of(std::uint64_t wins, std::uint64_t draws, std::uint64_t losses) {
    LeagueTally tally;
    tally.wins = wins;
    tally.draws = draws;
    tally.losses = losses;
    return tally;
}

// {
//   責務: [test_candidate_rules: 世代番号ごとの固定規則が仕様どおりに候補を作ることを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_candidate_rules() {
    const TunableNumbers current; // initial 16, rollout 64, c_visit 50, c_scale 1.0
    assert(candidate_for_generation(current, 0).initial_candidates == 18);
    assert(candidate_for_generation(current, 1).initial_candidates == 14);
    assert(candidate_for_generation(current, 2).rollout_cap == 80);
    assert(candidate_for_generation(current, 3).rollout_cap == 48);
    assert(near(candidate_for_generation(current, 4).c_visit, 60.0, 1e-12));
    assert(near(candidate_for_generation(current, 5).c_visit, 40.0, 1e-12));
    assert(near(candidate_for_generation(current, 6).c_scale, 1.25, 1e-12));
    assert(near(candidate_for_generation(current, 7).c_scale, 0.8, 1e-12));
    // 8 世代ごとに同じ規則へ戻る（乱数を使わない）
    assert(candidate_for_generation(current, 8).initial_candidates == 18);

    // 範囲の下限で切り取る。切り取りで変わらない候補もありうる
    TunableNumbers small;
    small.initial_candidates = 1;
    assert(candidate_for_generation(small, 1).initial_candidates == 1);
    TunableNumbers low_rollout;
    low_rollout.rollout_cap = 1;
    assert(candidate_for_generation(low_rollout, 3).rollout_cap == 1);

    TunableNumbers broken;
    broken.c_scale = 0.0;
    expect_invalid([&] { (void)candidate_for_generation(broken, 0); });
}

// {
//   責務: [test_adoption_gate: 信頼区間の下限で採用を決め、点推定だけでは採用しないことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_adoption_gate() {
    const TuningOptions options; // games 200
    // 130 勝 70 敗: 平均 0.65、下限およそ 0.58 で採用
    const AdoptionDecision strong = decide_adoption(tally_of(130, 0, 70), options);
    assert(strong.adopted);
    assert(strong.reason == "adopted");
    assert(strong.lower_bound > 0.5);
    // 110 勝 90 敗: 点推定は 0.55 だが、下限はおよそ 0.48 で採用しない
    const AdoptionDecision weak = decide_adoption(tally_of(110, 0, 90), options);
    assert(!weak.adopted);
    assert(near(weak.mean, 0.55, 1e-12));
    assert(weak.lower_bound < 0.5);
    assert(weak.reason == "below_threshold");
    // 千日手・手数上限は 0.5 点: 全部引き分けなら平均 0.5、下限 0.5 で採用しない（超えないため）
    const AdoptionDecision draws = decide_adoption(tally_of(0, 200, 0), options);
    assert(near(draws.mean, 0.5, 1e-12));
    assert(!draws.adopted);
    // 全勝は標準誤差 0 で下限 1 となり採用する
    assert(decide_adoption(tally_of(200, 0, 0), options).adopted);
    // 有効局が N 局に届かない世代は採用しない
    const AdoptionDecision short_run = decide_adoption(tally_of(100, 0, 0), options);
    assert(!short_run.adopted);
    assert(short_run.reason == "insufficient_games");
    assert(short_run.valid_games == 100);

    TuningOptions bad = options;
    bad.games = 1;
    expect_invalid([&] { (void)decide_adoption(tally_of(1, 0, 0), bad); });
}

// {
//   責務: [test_generation_counts_only_valid_games: 違法手と例外を結果に数えず件数だけ残し、採用と世代を更新することを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_generation_counts_only_valid_games() {
    TuningCheckpoint current;
    current.generation = 4;
    const TuningOptions options; // games 200
    std::uint64_t calls = 0;
    std::uint64_t last_index = 0;
    // 10 局ごとに違法手、5 局ごとに例外、それ以外は勝ち
    const GamePlayer play = [&](const TunableNumbers&, const TunableNumbers&, std::uint64_t index) {
        ++calls;
        last_index = index;
        if (index % 10 == 9) {
            return GameKind::illegal_move;
        }
        if (index % 5 == 4) {
            throw std::runtime_error("engine failure");
        }
        return GameKind::win;
    };
    const GenerationReport report = run_tuning_generation(current, options, play);
    assert(report.tally.valid_games() == 200);
    assert(report.tally.illegal_moves > 0);
    assert(report.tally.exceptions > 0);
    assert(calls == 200 + report.tally.illegal_moves + report.tally.exceptions);
    assert(last_index + 1 == calls);
    assert(report.decision.adopted);
    assert(report.next.numbers.initial_candidates == report.candidate.initial_candidates);
    assert(report.next.generation == 5);
    assert(near(report.candidate.c_visit, 60.0, 1e-12)); // 世代 4 の規則は mod 8 = 4 で c_visit を増やす
}

// {
//   責務: [test_generation_keeps_numbers_when_rejected: 採用されない世代は数値を保ち、世代番号だけ増やすことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_generation_keeps_numbers_when_rejected() {
    TuningCheckpoint current;
    current.generation = 0;
    const TuningOptions options;
    // 全部違法手: 有効局が 0 で採用しない。試行は 2 × N で止まる
    std::uint64_t calls = 0;
    const GamePlayer illegal = [&](const TunableNumbers&, const TunableNumbers&, std::uint64_t) {
        ++calls;
        return GameKind::illegal_move;
    };
    const GenerationReport report = run_tuning_generation(current, options, illegal);
    assert(calls == 2 * options.games);
    assert(report.tally.valid_games() == 0);
    assert(report.tally.illegal_moves == 2 * options.games);
    assert(!report.decision.adopted);
    assert(report.decision.reason == "insufficient_games");
    assert(report.next.numbers.initial_candidates == current.numbers.initial_candidates);
    assert(report.next.numbers.c_visit == current.numbers.c_visit);
    assert(report.next.generation == 1);

    // 例外だけでも同じ扱い
    const GenerationReport thrown = run_tuning_generation(
        current, options, [](const TunableNumbers&, const TunableNumbers&, std::uint64_t) -> GameKind {
            throw std::runtime_error("broken");
        });
    assert(thrown.tally.exceptions == 2 * options.games);
    assert(!thrown.decision.adopted);

    // 勝ち負けが五分（点推定 0.5）なら採用しない
    const GenerationReport even =
        run_tuning_generation(current, options, [](const TunableNumbers&, const TunableNumbers&, std::uint64_t index) {
            return index % 2 == 0 ? GameKind::win : GameKind::loss;
        });
    assert(!even.decision.adopted);
    assert(even.next.numbers.rollout_cap == current.numbers.rollout_cap);
}

// {
//   責務: [test_checkpoint_round_trip: チェックポイントの保存と読込が往復で同じ値になり、読めない版を拒否することを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_checkpoint_round_trip() {
    TuningCheckpoint checkpoint;
    checkpoint.generation = 17;
    checkpoint.numbers.initial_candidates = 22;
    checkpoint.numbers.rollout_cap = 96;
    checkpoint.numbers.c_visit = 60.5;
    checkpoint.numbers.c_scale = 1.0 / 1.25;
    const std::string text = serialize_tuning_checkpoint(checkpoint);
    assert(text.rfind("kadoka.egoguitar_checkpoint 1\n", 0) == 0);
    const TuningCheckpoint loaded = deserialize_tuning_checkpoint(text);
    assert(loaded.generation == 17);
    assert(loaded.numbers.initial_candidates == 22);
    assert(loaded.numbers.rollout_cap == 96);
    assert(loaded.numbers.c_visit == 60.5);
    assert(loaded.numbers.c_scale == 1.0 / 1.25);

    // 未知の版は読まない
    const std::string future = "kadoka.egoguitar_checkpoint 2\n" + text.substr(text.find('\n') + 1);
    expect_invalid([&] { (void)deserialize_tuning_checkpoint(future); });
    // 版番号の行がない、形式名が違う
    expect_invalid([&] { (void)deserialize_tuning_checkpoint(text.substr(text.find('\n') + 1)); });
    expect_invalid([&] { (void)deserialize_tuning_checkpoint("other.format 1\n" + text.substr(text.find('\n') + 1)); });
    // 項目が欠ける、余分な行がある
    expect_invalid([&] { (void)deserialize_tuning_checkpoint("kadoka.egoguitar_checkpoint 1\ngeneration 1\n"); });
    expect_invalid([&] { (void)deserialize_tuning_checkpoint(text + "extra 1\n"); });
    // 数値が読めない、範囲外
    std::string broken_number = text;
    broken_number.replace(broken_number.find("22"), 2, "2x");
    expect_invalid([&] { (void)deserialize_tuning_checkpoint(broken_number); });
    expect_invalid([&] {
        (void)deserialize_tuning_checkpoint("kadoka.egoguitar_checkpoint 1\ngeneration 1\ninitial_candidates 0\n"
                                            "rollout_cap 64\nc_visit 50\nc_scale 1\n");
    });
    expect_invalid([&] {
        (void)deserialize_tuning_checkpoint("kadoka.egoguitar_checkpoint 1\ngeneration 1\ninitial_candidates 16\n"
                                            "rollout_cap 64\nc_visit 50\nc_scale -1\n");
    });
}

// {
//   責務: [test_apply_tuning_keeps_fixed_fields: 自動調整の反映で seed と budget が変わらないことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_apply_tuning_keeps_fixed_fields() {
    EgoGuitarConfig base;
    base.seed = 7;
    base.budget = 99;
    base.score_scale_cp = 500;
    TunableNumbers numbers;
    numbers.initial_candidates = 8;
    numbers.rollout_cap = 32;
    numbers.c_visit = 20.0;
    numbers.c_scale = 2.0;
    const EgoGuitarConfig config = apply_tuning(base, numbers);
    assert(config.seed == 7);
    assert(config.budget == 99);
    assert(config.score_scale_cp == 500);
    assert(config.initial_candidates == 8);
    assert(config.rollout_cap == 32);
    assert(near(config.c_visit, 20.0, 1e-12));
    assert(near(config.c_scale, 2.0, 1e-12));
}

// {
//   責務: [test_visit_teacher_and_cross_entropy: 訪問分布の教師と交差エントロピーの値を確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_visit_teacher_and_cross_entropy() {
    GumbelOutcome outcome;
    outcome.arms.resize(3);
    outcome.arms[0].visits = 0;
    outcome.arms[1].visits = 3;
    outcome.arms[2].visits = 1;
    const std::vector<double> teacher = visit_teacher(outcome);
    assert(teacher.size() == 3);
    assert(near(teacher[1], 0.75, 1e-12));
    assert(near(teacher[2], 0.25, 1e-12));

    GumbelOutcome empty;
    empty.arms.resize(2);
    assert(visit_teacher(empty).empty());

    // 一様な logit と一様な教師の交差エントロピーは ln 2
    const std::vector<double> logits{0.0, 0.0};
    const std::vector<double> half{0.5, 0.5};
    assert(near(visit_cross_entropy(logits, half), std::log(2.0), 1e-12));
    // 教師の合計が 1 でなければ拒否する
    const std::vector<double> bad{0.5, 0.2};
    expect_invalid([&] { (void)visit_cross_entropy(logits, bad); });
    const std::vector<double> short_logits{0.0};
    expect_invalid([&] { (void)visit_cross_entropy(short_logits, half); });
}

// {
//   責務: [test_prior_training_reduces_loss: 訪問分布へ近づくことと、同じ seed で同じ重みになることを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_prior_training_reduces_loss() {
    // 3 手の局面を、手ごとの one-hot の素性で表す
    const std::vector<std::vector<double>> features{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    PriorSample sample;
    sample.features = features;
    sample.teacher = {0.7, 0.2, 0.1};
    // 教師が空の局面は学習に使わない（素性の長さが合わなくても拒否しない）
    PriorSample unused;
    unused.features = {{1.0}};
    const std::vector<PriorSample> samples{sample, unused};
    PriorTrainOptions options;
    options.epochs = 300;
    options.learning_rate = 1.0;
    const PriorTrainResult first = train_prior_by_visits(samples, 3, options);
    assert(first.loss_after < first.loss_before);
    // 学習後の softmax は教師へ近づく
    const std::vector<double> logits{first.weights[0], first.weights[1], first.weights[2]};
    const std::vector<double> probabilities = [&] {
        double total = 0.0;
        std::vector<double> values;
        for (const double logit : logits) {
            values.push_back(std::exp(logit));
            total += values.back();
        }
        for (double& value : values) {
            value /= total;
        }
        return values;
    }();
    assert(near(probabilities[0], 0.7, 0.05));
    assert(near(probabilities[1], 0.2, 0.05));
    assert(near(probabilities[2], 0.1, 0.05));

    // 同じ入力と seed なら、重みが完全に一致する
    const PriorTrainResult second = train_prior_by_visits(samples, 3, options);
    assert(first.weights == second.weights);
    assert(first.loss_after == second.loss_after);

    // 次元と素性の長さの不一致、学習率が正でない場合は拒否する
    PriorSample wrong;
    wrong.features = {{1.0, 0.0}, {0.0, 1.0}};
    wrong.teacher = {0.5, 0.5};
    const std::vector<PriorSample> wrong_samples{wrong};
    expect_invalid([&] { (void)train_prior_by_visits(wrong_samples, 3, options); });
    PriorTrainOptions stopped = options;
    stopped.learning_rate = 0.0;
    expect_invalid([&] { (void)train_prior_by_visits(samples, 3, stopped); });
}

// {
//   責務: [test_search_teacher_training: 根探索の訪問分布を教師にして学習でき、同じ入力で同じ結果になることを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_search_teacher_training() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const SearchLimits limits{std::nullopt, 96, std::nullopt};
    const GumbelOutcome outcome = run_gumbel_root(start, history, limits, EgoGuitarConfig{}, cancel);
    const std::vector<double> teacher = visit_teacher(outcome);
    assert(teacher.size() == outcome.arms.size());
    double total = 0.0;
    for (const double probability : teacher) {
        total += probability;
    }
    assert(near(total, 1.0, 1e-9));

    // 手ごとの one-hot の素性で表の事前分布を学習する
    const std::size_t count = teacher.size();
    PriorSample sample;
    for (std::size_t index = 0; index < count; ++index) {
        std::vector<double> row(count, 0.0);
        row[index] = 1.0;
        sample.features.push_back(row);
    }
    sample.teacher = teacher;
    const std::vector<PriorSample> samples{sample};
    PriorTrainOptions options;
    options.epochs = 50;
    options.learning_rate = 0.5;
    const PriorTrainResult first = train_prior_by_visits(samples, count, options);
    assert(first.loss_after <= first.loss_before);
    const PriorTrainResult second = train_prior_by_visits(samples, count, options);
    assert(first.weights == second.weights);
}

} // namespace

int main() {
    test_candidate_rules();
    test_adoption_gate();
    test_generation_counts_only_valid_games();
    test_generation_keeps_numbers_when_rejected();
    test_checkpoint_round_trip();
    test_apply_tuning_keeps_fixed_fields();
    test_visit_teacher_and_cross_entropy();
    test_prior_training_reduces_loss();
    test_search_teacher_training();
    return 0;
}
