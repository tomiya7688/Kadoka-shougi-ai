#include "kadoka/dormant/dormant_library.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using kadoka::dormant::DormantConfig;
using kadoka::dormant::DormantLibrary;
using kadoka::dormant::ReplayReservoir;
using kadoka::dormant::Sample;

/*
{
  "責務": { "check": "条件が偽ならテストを失敗させる" },
  "処理": ["条件が偽なら std::runtime_error を投げる"],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": {}
}
*/
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_invalid": "処理が std::invalid_argument を投げることを検証する" },
  "処理": ["関数を呼び、invalid_argument が出なければ失敗させる"],
  "引数": {
    "action": "検証する処理",
    "message": "失敗理由"
  },
  "戻り値": {}
}
*/
template <typename Action> void expect_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "make_samples": "y = 2x0 - x1 + 0.5 の決定的な学習例を作る" },
  "処理": ["[-1,1] の格子点を用いて、指定の世代の例を count 件作る。先頭2成分だけを教師値に使う"],
  "引数": {
    "count": "件数",
    "generation": "所属世代",
    "scale": "教師値の倍率（世代ごとに異なる関数を作るため）",
    "dimension": "特徴量の次元。2 以上"
  },
  "戻り値": { "samples": "学習例の列" }
}
*/
std::vector<Sample> make_samples(std::size_t count, std::uint32_t generation, double scale, std::size_t dimension = 2) {
    std::vector<Sample> samples;
    for (std::size_t k = 0; k < count; ++k) {
        Sample sample;
        for (std::size_t j = 0; j < dimension; ++j) {
            sample.features.push_back(-1.0 + 2.0 * static_cast<double>((k * (j + 3)) % 17) / 16.0);
        }
        const double x0 = sample.features[0];
        const double x1 = sample.features[1];
        sample.target = scale * (2.0 * x0 - x1 + 0.5);
        sample.generation = generation;
        samples.push_back(sample);
    }
    return samples;
}

/*
{
  "責務": { "test_reservoir": "標本庫の容量・件数・再現性を検証する" },
  "処理": [
    "容量 0 は拒否する",
    "100件を入れても保持は容量までで、件数は100になる",
    "同じ seed と同じ入力順なら同じ標本が残る"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_reservoir() {
    expect_invalid([] { ReplayReservoir bad(0, 1); }, "容量 0 を拒否しない");

    const auto fill = [](std::uint64_t seed) {
        ReplayReservoir reservoir(4, seed);
        for (std::size_t k = 0; k < 100; ++k) {
            Sample sample;
            sample.features = {static_cast<double>(k)};
            sample.target = static_cast<double>(k);
            sample.generation = 1;
            reservoir.offer(sample);
        }
        return reservoir;
    };
    const ReplayReservoir first = fill(7);
    const ReplayReservoir second = fill(7);
    check(first.samples().size() == 4, "保持件数が容量と一致しない");
    check(first.seen() == 100, "offer 件数が一致しない");
    check(first.capacity() == 4, "容量が一致しない");
    for (std::size_t i = 0; i < first.samples().size(); ++i) {
        check(first.samples()[i].target == second.samples()[i].target, "同じ seed で標本が再現しない");
    }
}

/*
{
  "責務": { "test_config_validation": "設定の範囲外の値を拒否する" },
  "処理": ["次元 0、学習率 0、負の蒸留重み、epochs 0 を拒否する"],
  "引数": {},
  "戻り値": {}
}
*/
void test_config_validation() {
    DormantConfig config;
    config.dimension = 0;
    expect_invalid([&] { DormantLibrary library(config); }, "次元 0 を拒否しない");

    config = DormantConfig{};
    config.learning_rate = 0.0;
    expect_invalid([&] { DormantLibrary library(config); }, "学習率 0 を拒否しない");

    config = DormantConfig{};
    config.distill_weight = -1.0;
    expect_invalid([&] { DormantLibrary library(config); }, "負の蒸留重みを拒否しない");

    config = DormantConfig{};
    config.epochs = 0;
    expect_invalid([&] { DormantLibrary library(config); }, "epochs 0 を拒否しない");
}

/*
{
  "責務": { "test_learning": "新世代の学習で教師への誤差が減ることを検証する" },
  "処理": ["学習前後で同じ学習例の平均二乗誤差を比べ、大きく減ることを確かめる"],
  "引数": {},
  "戻り値": {}
}
*/
void test_learning() {
    DormantConfig config;
    config.dimension = 2;
    config.learning_rate = 0.05;
    config.epochs = 20;
    config.distill_weight = 0.0;
    DormantLibrary library(config);
    const std::vector<Sample> data = make_samples(200, 1, 1.0);
    library.begin_generation(1, 0);
    const double before = library.mse(data);
    library.train_generation(data);
    const double after = library.mse(data);
    check(after < before * 0.1, "学習で誤差が十分に減らない");
    check(library.replay_size() == data.size(), "学習後の標本庫の件数が一致しない");
    library.end_generation();
    check(library.replay_size() == data.size(), "凍結後に標本庫の件数が変わった");
}

/*
{
  "責務": { "test_default_config_learns": "既定の設定（学習率 0.01・epochs 5）でも、新世代の学習で誤差が減ることを検証する（#557）" },
  "処理": [
    "既定の設定で、線形の教師を持つ例を1世代ぶん学習する",
    "学習前より学習後の平均二乗誤差が小さいことを確かめる"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_default_config_learns() {
    DormantConfig config;
    config.dimension = 2;
    DormantLibrary library(config);
    const std::vector<Sample> data = make_samples(200, 1, 1.0);
    library.begin_generation(1, 2);
    const double before = library.mse(data);
    library.train_generation(data);
    const double after = library.mse(data);
    check(after < before, "既定の設定で誤差が減らない");
}

/*
{
  "責務": { "test_ablation_config": "除去実験の設定が、対象の手法だけを外し、検証を通ることを検証する（#557）" },
  "処理": [
    "kFull は既定の設定と同じになる",
    "kNoReplay は再生バッチだけを 0 にする",
    "kNoDistill は蒸留の重みだけを 0 にする",
    "除去実験の設定で DormantLibrary を作れる"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_ablation_config() {
    const DormantConfig base;
    const DormantConfig full = kadoka::dormant::apply_ablation(base, kadoka::dormant::Ablation::kFull);
    check(full.replay_batch_size == base.replay_batch_size && full.distill_weight == base.distill_weight,
          "kFull が設定を変えた");

    const DormantConfig no_replay = kadoka::dormant::apply_ablation(base, kadoka::dormant::Ablation::kNoReplay);
    check(no_replay.replay_batch_size == 0, "kNoReplay が再生バッチを 0 にしない");
    check(no_replay.distill_weight == base.distill_weight, "kNoReplay が蒸留の重みを変えた");

    const DormantConfig no_distill = kadoka::dormant::apply_ablation(base, kadoka::dormant::Ablation::kNoDistill);
    check(no_distill.distill_weight == 0.0, "kNoDistill が蒸留の重みを 0 にしない");
    check(no_distill.replay_batch_size == base.replay_batch_size, "kNoDistill が再生バッチを変えた");

    // 除去実験の設定は検証を通り、そのまま学習器を作れること（#557）
    DormantLibrary library_no_replay(no_replay);
    DormantLibrary library_no_distill(no_distill);
    check(library_no_replay.weights().size() == base.dimension + 1, "除去実験の学習器の重み数が違う");
}

/*
{
  "責務": { "test_isolation": "凍結した世代の所有重みが、以後の学習で変わらないことを検証する" },
  "処理": [
    "世代1が重み2つを所有し、凍結する",
    "世代2は未所有の重みだけを所有して学習する",
    "世代1の所有重みと切片以外の値は、世代2の学習で変化しない"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_isolation() {
    DormantConfig config;
    config.dimension = 6;
    config.learning_rate = 0.05;
    config.epochs = 5;
    DormantLibrary library(config);

    library.begin_generation(1, 2);
    check(library.owner(0) == 1 && library.owner(1) == 1, "世代1の所有が一致しない");
    library.train_generation(make_samples(50, 1, 1.0, 6));
    library.end_generation();
    const std::vector<double> frozen = library.weights();

    expect_invalid([&] { library.begin_generation(2, 5); }, "未所有数を超える割り当てを拒否しない");
    library.begin_generation(2, 4);
    // 全添字の所有を確かめる。添字 6 は切片で、所有の対象外のため未所有（0）のままです。
    const std::vector<std::uint32_t> expected_owner = {1, 1, 2, 2, 2, 2, 0};
    check(library.owner(expected_owner.size() - 1) == 0, "切片が所有されている");
    for (std::size_t i = 0; i < expected_owner.size(); ++i) {
        check(library.owner(i) == expected_owner[i], "全添字の所有が一致しない");
    }
    library.train_generation(make_samples(50, 2, -1.0, 6));
    library.end_generation();

    const std::vector<double> after = library.weights();
    check(after.size() == frozen.size(), "重みの件数が変わった");
    // 全添字を調べ、世代1が所有する添字の重みが変わっていないことを確かめる。
    for (std::size_t i = 0; i < frozen.size(); ++i) {
        if (expected_owner[i] == 1) {
            check(after[i] == frozen[i], "凍結した世代1の重みが変化した");
        }
    }
}

/*
{
  "責務": { "test_distillation_reduces_forgetting": "蒸留項がある場合、共有重みでも旧世代の忘却が小さいことを検証する" },
  "処理": [
    "世代1と世代2の教師を異なる倍率で作り、共有重み（所有なし）で学習する",
    "蒸留の重み 0 と 2 で、世代1 holdout の忘却量を比べる"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_distillation_reduces_forgetting() {
    const auto run = [](double distill_weight) {
        DormantConfig config;
        config.dimension = 2;
        config.learning_rate = 0.05;
        config.epochs = 10;
        config.replay_batch_size = 8;
        config.distill_weight = distill_weight;
        DormantLibrary library(config);
        const std::vector<Sample> old_data = make_samples(120, 1, 1.0);
        const std::vector<Sample> holdout = make_samples(60, 1, 1.0);
        library.begin_generation(1, 0);
        library.train_generation(old_data);
        library.end_generation();
        const double before = library.mse(holdout);
        library.begin_generation(2, 0);
        library.train_generation(make_samples(120, 2, -1.0));
        library.end_generation();
        return kadoka::dormant::forgetting_amount(before, library.mse(holdout));
    };
    const double without = run(0.0);
    const double with = run(2.0);
    check(with < without, "蒸留ありの忘却量が蒸留なしより小さくない");
}

/*
{
  "責務": { "test_time_and_cancel": "取り消しと時間制限で学習が途中で止まり、状態が整合したまま再開できることを検証する（#557）" },
  "処理": [
    "取り消し済みの指定と、過去の期限の指定では、例を1つも更新せず completed=false を返す",
    "止まった後も重み・標本庫が変わらず、学習中の世代のままで、別の学習の開始は拒否される",
    "取り消しを解除して再度呼ぶと、全例 × epochs を更新して完了し、標本庫へ一度だけ入る"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_time_and_cancel() {
    DormantConfig config;
    config.dimension = 2;
    config.epochs = 3;
    DormantLibrary library(config);
    const std::vector<Sample> data = make_samples(10, 1, 1.0);
    library.begin_generation(1, 0);
    const std::vector<double> before = library.weights();

    std::atomic<bool> cancel{true};
    kadoka::dormant::TrainControl cancelled;
    cancelled.cancel = &cancel;
    const kadoka::dormant::TrainResult stopped = library.train_generation(data, cancelled);
    check(!stopped.completed && stopped.examples_processed == 0, "取り消し済みなのに学習が進んだ");
    check(library.weights() == before, "取り消しで重みが変わった");
    check(library.replay_size() == 0, "取り消しで標本庫へ例が入った");
    expect_invalid([&] { library.begin_generation(2, 0); }, "途中で止まった学習中の世代が残っていない");

    kadoka::dormant::TrainControl expired;
    expired.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    const kadoka::dormant::TrainResult timed_out = library.train_generation(data, expired);
    check(!timed_out.completed && timed_out.examples_processed == 0, "期限切れなのに学習が進んだ");
    check(library.weights() == before, "期限切れで重みが変わった");

    cancel.store(false);
    const kadoka::dormant::TrainResult full = library.train_generation(data, cancelled);
    check(full.completed && full.examples_processed == data.size() * config.epochs,
          "取り消しを解除した再実行が全例を更新しない");
    check(library.replay_size() == data.size(), "再実行後の標本庫の件数が一致しない");
    library.end_generation();
}

/*
{
  "責務": { "test_invalid_usage": "状態の順序違い・次元違い・不正な値を拒否する" },
  "処理": [
    "学習中でない世代への学習・凍結を拒否する",
    "世代の二重開始、番号の逆行、世代不一致の学習例を拒否する",
    "次元違い、空データの mse、負の誤差の忘却量を拒否する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_model_version() {
    DormantConfig config;
    config.dimension = 2;
    config.replay_batch_size = 2;
    config.epochs = 3;
    const std::vector<Sample> data = {
        Sample{{1.0, 0.0}, 1.0, 1},
        Sample{{0.0, 1.0}, -1.0, 1},
    };

    DormantLibrary first(config);
    DormantLibrary second(config);
    const std::uint64_t initial = first.model_version();
    check(initial == second.model_version(), "同じ設定の初期版番号が一致しない");
    check(first.model_version() == initial, "版番号の取得で版番号が変わった");

    DormantConfig other_seed = config;
    other_seed.seed = config.seed + 1;
    check(DormantLibrary(other_seed).model_version() != initial, "seed が違うのに版番号が同じ");

    first.begin_generation(1, 1);
    check(first.model_version() != initial, "世代の開始で版番号が変わらない");
    second.begin_generation(1, 1);
    check(first.model_version() == second.model_version(), "同じ入力順の世代開始で版番号が一致しない");

    const std::uint64_t started = first.model_version();
    (void)first.train_generation(data);
    check(first.model_version() != started, "学習で版番号が変わらない");
    (void)second.train_generation(data);
    check(first.model_version() == second.model_version(), "同じ入力順の学習で版番号が一致しない");

    const std::uint64_t trained = first.model_version();
    first.end_generation();
    check(first.model_version() != trained, "凍結で版番号が変わらない");
}

void test_invalid_usage() {
    DormantConfig config;
    config.dimension = 2;
    DormantLibrary library(config);
    const std::vector<Sample> data = make_samples(4, 1, 1.0);
    expect_invalid([&] { library.train_generation(data); }, "学習中でないのに学習できる");
    expect_invalid([&] { library.end_generation(); }, "学習中でないのに凍結できる");
    expect_invalid([&] { library.begin_generation(0, 0); }, "世代 0 を拒否しない");
    library.begin_generation(1, 0);
    expect_invalid([&] { library.begin_generation(2, 0); }, "学習中の二重開始を拒否しない");
    expect_invalid([&] { library.train_generation(make_samples(2, 3, 1.0)); }, "世代不一致を拒否しない");
    expect_invalid([&] { (void)library.predict({1.0}); }, "次元違いの予測を拒否しない");
    expect_invalid([&] { (void)library.mse({}); }, "空データの mse を拒否しない");
    expect_invalid([] { (void)kadoka::dormant::forgetting_amount(-1.0, 0.0); }, "負の誤差を拒否しない");
    library.end_generation();
    expect_invalid([&] { library.begin_generation(1, 0); }, "凍結済みの番号の再利用を拒否しない");
}

/*
{
  "責務": { "test_allocation_failure_keeps_state": "標本庫の確保に失敗した begin_generation が、学習中の世代や最後に開始した番号を変えないことを検証する" },
  "処理": [
    "replay_capacity_per_generation を確保が必ず失敗する巨大な値にして begin_generation を呼び、std::length_error を確かめる（#557）",
    "失敗後は学習中の世代が無いので、凍結と学習が invalid_argument で拒否されることを確かめる",
    "同じ世代番号での再開始も、番号の拒否ではなく確保の失敗で止まることを確かめる"
  ],
  "エラー": { "std::runtime_error": "期待する例外が出ない場合" }
}
*/
void test_allocation_failure_keeps_state() {
    DormantConfig config;
    config.dimension = 2;
    /* 確保が必ず失敗する巨大な容量。SIZE_MAX / 2 は vector の最大要素数を超えるため std::length_error になる（#557） */
    config.replay_capacity_per_generation = std::numeric_limits<std::size_t>::max() / 2;
    DormantLibrary library(config);
    bool allocation_failed = false;
    try {
        library.begin_generation(1, 2);
    } catch (const std::length_error&) {
        allocation_failed = true;
    }
    check(allocation_failed, "巨大な容量の確保が失敗しない");
    expect_invalid([&] { library.end_generation(); }, "確保の失敗後に学習中の世代が残っている");
    const std::vector<Sample> none;
    expect_invalid([&] { library.train_generation(none); }, "確保の失敗後に学習中の世代が残っている");
    allocation_failed = false;
    try {
        library.begin_generation(1, 2);
    } catch (const std::length_error&) {
        allocation_failed = true;
    }
    check(allocation_failed, "確保の失敗後の再開始が確保以外の理由で拒否された");
}

/*
{
  "責務": { "test_unseen_split": "未見相手の分割が相手の集合で正しく振り分け、不正入力を拒否することを検証する" },
  "処理": ["学習に使った相手と使わない相手の例を作って分割し、件数と順序、不正入力の拒否を確かめる"],
  "引数": {},
  "戻り値": {}
}
*/
void test_unseen_split() {
    const std::vector<kadoka::dormant::OpponentRecord> records = {
        {Sample{{0.1}, 1.0, 1}, 10},
        {Sample{{0.2}, 2.0, 1}, 20},
        {Sample{{0.3}, 3.0, 1}, 10},
        {Sample{{0.4}, 4.0, 1}, 30},
    };
    const auto split = kadoka::dormant::split_unseen_opponents(records, {10});
    check(split.seen.size() == 2, "学習に使った相手の例は 2 件であること");
    check(split.unseen.size() == 2, "未見相手の例は 2 件であること");
    check(split.seen[0].target == 1.0 && split.seen[1].target == 3.0, "seen は入力順を保つこと");
    check(split.unseen[0].target == 2.0 && split.unseen[1].target == 4.0, "unseen は入力順を保つこと");

    const auto all_unseen = kadoka::dormant::split_unseen_opponents(records, {});
    check(all_unseen.seen.empty() && all_unseen.unseen.size() == 4, "空の集合なら全例が unseen であること");

    const std::vector<kadoka::dormant::OpponentRecord> ragged = {
        {Sample{{0.1}, 1.0, 1}, 10},
        {Sample{{0.1, 0.2}, 1.0, 1}, 10},
    };
    expect_invalid([&] { (void)kadoka::dormant::split_unseen_opponents(ragged, {10}); },
                   "特徴量の長さが揃っていない入力を拒否すること");
    const std::vector<kadoka::dormant::OpponentRecord> nan_input = {
        {Sample{{std::numeric_limits<double>::quiet_NaN()}, 1.0, 1}, 10},
    };
    expect_invalid([&] { (void)kadoka::dormant::split_unseen_opponents(nan_input, {10}); },
                   "値が有限でない入力を拒否すること");
}

int main() {
    try {
        test_reservoir();
        test_config_validation();
        test_learning();
        test_default_config_learns();
        test_ablation_config();
        test_isolation();
        test_distillation_reduces_forgetting();
        test_time_and_cancel();
        test_invalid_usage();
        test_allocation_failure_keeps_state();
        test_unseen_split();
        test_model_version();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_dormant_library_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_dormant_library_test passed\n";
    return 0;
}
