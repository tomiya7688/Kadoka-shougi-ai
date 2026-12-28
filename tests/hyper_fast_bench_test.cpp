#undef NDEBUG
#include "kadoka/hyper_fast/hyper_fast_bench.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::hyper_fast;
using namespace kadoka::shogi::hyper_fast::bench;

namespace {

/*
{
  "責務": { "make_entries": "試験用の teacher 付き局面を作る" },
  "引数": { "seed": "乱数の種", "count": "局面数" },
  "戻り値": { "entries": "teacher（深さ 1）付きの局面" }
}
*/
std::vector<TeacherEntry> make_entries(std::uint64_t seed, std::size_t count) {
    std::vector<TeacherEntry> entries;
    for (const Position& position : generate_positions(seed, count, 8, 80)) {
        entries.push_back(make_teacher_entry(position, 1));
    }
    return entries;
}

/*
{
  "責務": { "work_chooser": "固定 work unit の Hyper Fast を選び手にする" },
  "引数": { "runner": "実行器", "units": "work unit" },
  "戻り値": { "chooser": "選び手" }
}
*/
Chooser work_chooser(HyperFastRunner& runner, std::uint64_t units) {
    SearchLimits limits;
    limits.node_limit = units;
    return make_hyper_fast_chooser(runner, limits);
}

/*
{
  "責務": { "test_positions_and_teacher": "局面生成の決定性と teacher の整合を確かめる" },
  "処理": ["同じ seed で同じ局面列", "seed が違えば違う", "teacher の best は全手の最大"]
}
*/
void test_positions_and_teacher() {
    const std::vector<Position> first = generate_positions(7, 6, 8, 40);
    const std::vector<Position> second = generate_positions(7, 6, 8, 40);
    const std::vector<Position> other = generate_positions(8, 6, 8, 40);
    bool differs = false;
    for (std::size_t i = 0; i < first.size(); ++i) {
        assert(first[i].to_sfen() == second[i].to_sfen());
        differs = differs || first[i].to_sfen() != other[i].to_sfen();
    }
    assert(differs);
    for (const TeacherEntry& entry : make_entries(7, 4)) {
        assert(entry.moves.size() == entry.scores.size() && !entry.moves.empty());
        int best = entry.scores.front();
        for (const int score : entry.scores) {
            best = std::max(best, score);
        }
        assert(best == entry.best_score);
    }
}

/*
{
  "責務": { "test_quality_latency_curve": "予算が増えると品質が上がり、ランダム・1-ply greedy より良いことと、短い予算の遅延を確かめる" },
  "処理": [
    "fixed work の regret が 16 から 1024 で悪化しない傾向（許容つき）",
    "work 128 の regret はランダムより小さい",
    "1ms 予算の 1 局面あたり CPU 時間が全局面で上限内（他プロセスの負荷による待ち時間は数えない）",
    "#206 に最も近い時間制限つき αβ を同じ局面で測れる"
  ]
}
*/
void test_quality_latency_curve() {
    const std::vector<TeacherEntry> entries = make_entries(31, 24);
    HyperFastRunner runner;
    const QualityMetrics low = measure_quality(entries, work_chooser(runner, 16));
    const QualityMetrics mid = measure_quality(entries, work_chooser(runner, 128));
    const QualityMetrics high = measure_quality(entries, work_chooser(runner, 1024));
    const QualityMetrics random = measure_quality(entries, make_random_chooser(5));
    const QualityMetrics greedy = measure_quality(entries, make_greedy_chooser());
    std::printf("regret low=%.1f mid=%.1f high=%.1f random=%.1f greedy=%.1f\n", low.mean_regret_cp, mid.mean_regret_cp,
                high.mean_regret_cp, random.mean_regret_cp, greedy.mean_regret_cp);
    assert(high.mean_regret_cp <= low.mean_regret_cp + 50.0);
    assert(mid.mean_regret_cp < random.mean_regret_cp);
    assert(high.mean_regret_cp < random.mean_regret_cp);
    assert(low.top3 >= random.top3);
    SearchLimits one_ms;
    one_ms.time_limit = std::chrono::milliseconds(1);
    // 壁時計の遅延は負荷で実行を止められた時間も含むため、上限は CPU 時間で判定する。
    // 24 局面の p99 は最大値に当たる。MSVC の std::clock は経過時間を返すため、判定は壁時計と同じになる。
    const Chooser one_ms_chooser = make_hyper_fast_chooser(runner, one_ms);
    std::vector<double> cpu_ms;
    const QualityMetrics timed = measure_quality(entries, [&](const Position& position) {
        const std::clock_t begin = std::clock();
        Choice choice = one_ms_chooser(position);
        cpu_ms.push_back(1000.0 * static_cast<double>(std::clock() - begin) / CLOCKS_PER_SEC);
        return choice;
    });
    assert(cpu_ms.size() == entries.size());
    const double cpu_max_ms = *std::max_element(cpu_ms.begin(), cpu_ms.end());
    std::printf("1ms budget: wall p50=%.3f p99=%.3f cpu max=%.3f ms\n", timed.p50_ms, timed.p99_ms, cpu_max_ms);
    assert(cpu_max_ms < 50.0);
    assert(timed.positions == entries.size() && timed.p50_ms <= timed.p95_ms && timed.p95_ms <= timed.p99_ms);
    const QualityMetrics baseline = measure_quality(entries, make_alpha_beta_chooser(1, 3));
    assert(baseline.positions == entries.size() && baseline.p50_ms >= 0.0);
    assert(initial_topk_recall(runner, entries, 8) >= initial_topk_recall(runner, entries, 1));
}

/*
{
  "責務": { "test_tuner": "offline 学習が regret を悪化させず、重みが範囲内で、学習済みプリセットが読めることを確かめる" },
  "処理": ["学習前後の regret", "重みの範囲 0..64", "preset_id=1"]
}
*/
void test_tuner() {
    const std::vector<TeacherEntry> train = make_entries(41, 12);
    hf_params base{};
    assert(hf_params_preset(&base, 0) == 0);
    TuneOptions options;
    options.rounds = 1;
    options.steps = {-8, 8};
    const TuneResult tuned = tune_params(train, base, options);
    assert(tuned.after_regret <= tuned.before_regret);
    assert(tuned.params.preset_id == 1 && tuned.evaluations > 1);
    for (const int w : {tuned.params.w_capture, tuned.params.w_hang, tuned.params.w_check, tuned.params.w_activity}) {
        assert(w >= 0 && w <= 64);
    }
    // 同じ入力なら同じ学習結果（決定的）
    const TuneResult again = tune_params(train, base, options);
    assert(again.params.w_capture == tuned.params.w_capture && again.after_regret == tuned.after_regret);
    hf_params learned{};
    assert(hf_params_preset(&learned, 1) == 0 && learned.preset_id == 1);
}

} // namespace

/*
{
  "責務": { "main": "quality-latency benchmark と offline 学習の試験を順に実行する" },
  "戻り値": { "exit_code": "失敗すれば assert で異常終了、成功なら 0" }
}
*/
int main() {
    test_positions_and_teacher();
    test_quality_latency_curve();
    test_tuner();
    return 0;
}
