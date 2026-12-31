#include "kadoka/hyper_fast/hyper_fast_bench.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::hyper_fast;
using namespace kadoka::shogi::hyper_fast::bench;

namespace {

/*
{
  "責務": { "print_row": "品質指標を Markdown の表の 1 行として出力する" },
  "引数": { "label": "行の名前", "m": "指標" }
}
*/
void print_row(const std::string& label, const QualityMetrics& m) {
    std::printf("| %-22s | %5.1f%% | %5.1f%% | %8.1f | %5.1f%% | %5.1f%% | %8.3f | %8.3f | %8.3f | %10.0f | %5.2f |\n",
                label.c_str(), m.top1 * 100, m.top3 * 100, m.mean_regret_cp, m.blunder_rate * 100,
                m.mate_miss_rate * 100, m.p50_ms, m.p95_ms, m.p99_ms, m.probes_per_sec, m.best_churn);
}

/*
{
  "責務": { "print_header": "品質指標の表の見出しを出力する" }
}
*/
void print_header() {
    std::printf(
        "| budget | top1 | top3 | regret cp | blunder | mate miss | p50 ms | p95 ms | p99 ms | probes/s | churn |\n");
    std::printf("|---|---|---|---|---|---|---|---|---|---|---|\n");
}

/*
{
  "責務": { "cpu_model": "/proc/cpuinfo からハードウェアの名前を得る（無ければ unknown）" },
  "戻り値": { "model": "CPU の名前" }
}
*/
std::string cpu_model() {
    std::ifstream in("/proc/cpuinfo");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("model name", 0) == 0) {
            const std::size_t colon = line.find(':');
            return colon == std::string::npos ? "unknown" : line.substr(colon + 2);
        }
    }
    return "unknown";
}

/*
{
  "責務": { "perf_report": "C コアの micro benchmark（ns 単位）を出力する" },
  "引数": { "entries": "ベンチ局面" }
}
*/
void perf_report(const std::vector<TeacherEntry>& entries) {
    HyperFastRunner runner;
    double convert_ns = 0;
    double begin_ns = 0;
    double scan_ns = 0;
    double update_ns = 0;
    double make_ns = 0;
    std::size_t scan_moves = 0;
    std::size_t updates = 0;
    std::vector<double> overshoot;
    for (const TeacherEntry& entry : entries) {
        const std::uint64_t t0 = hf_now_ns();
        hf_position pos{};
        for (int i = 0; i < 200; ++i) {
            pos = to_core_position(entry.position);
        }
        convert_ns += static_cast<double>(hf_now_ns() - t0) / 200.0;
        std::vector<hf_move> moves;
        for (const Move& m : entry.moves) {
            moves.push_back(to_core_move(m));
        }
        const std::uint64_t t1 = hf_now_ns();
        for (int i = 0; i < 100; ++i) {
            (void)hf_begin(runner.core(), &pos, moves.data(), static_cast<std::uint32_t>(moves.size()));
        }
        begin_ns += static_cast<double>(hf_now_ns() - t1) / 100.0;
        // cheap scan: begin してから全合法手を採点する時間
        const std::uint64_t t2 = hf_now_ns();
        for (int i = 0; i < 100; ++i) {
            (void)hf_begin(runner.core(), &pos, moves.data(), static_cast<std::uint32_t>(moves.size()));
            hf_limits limits{};
            limits.max_work_units = moves.size();
            (void)hf_run(runner.core(), &limits, nullptr);
        }
        const double with_scan = static_cast<double>(hf_now_ns() - t2) / 100.0;
        scan_ns += (with_scan - static_cast<double>(hf_now_ns() - t1) * 0.0);
        scan_moves += moves.size();
        // 候補更新: scan + narrow の後に 64 回更新する時間との差
        const std::uint64_t t3 = hf_now_ns();
        for (int i = 0; i < 100; ++i) {
            (void)hf_begin(runner.core(), &pos, moves.data(), static_cast<std::uint32_t>(moves.size()));
            hf_limits limits{};
            limits.max_work_units = moves.size() + 1 + 64;
            (void)hf_run(runner.core(), &limits, nullptr);
        }
        const double with_updates = static_cast<double>(hf_now_ns() - t3) / 100.0;
        update_ns += (with_updates - with_scan) / 64.0;
        updates += 1;
        const std::uint64_t t4 = hf_now_ns();
        (void)hf_bench_make_unmake(runner.core(), &pos, moves.front(), 20000);
        make_ns += static_cast<double>(hf_now_ns() - t4) / 20000.0;
        // deadline 超過: 1ms の期限での実測
        for (int i = 0; i < 10; ++i) {
            const Position single[1] = {entry.position};
            SearchLimits limits;
            limits.time_limit = std::chrono::milliseconds(1);
            const HyperFastOutcome outcome =
                runner.run(entry.position, std::span<const Position>(single, 1), limits, nullptr);
            overshoot.push_back(static_cast<double>(outcome.total_ns) / 1e6 - 1.0);
        }
    }
    std::sort(overshoot.begin(), overshoot.end());
    const double n = static_cast<double>(entries.size());
    std::printf("\n## C performance (ns)\n\n| 項目 | 値 |\n|---|---|\n");
    std::printf("| position conversion | %.0f ns/position |\n", convert_ns / n);
    std::printf("| legal moves -> candidate table (hf_begin) | %.0f ns/position |\n", begin_ns / n);
    std::printf("| cheap scan (begin + 全合法手の採点) | %.0f ns/move |\n", scan_ns / static_cast<double>(scan_moves));
    std::printf("| candidate update (stage 2 以降の平均) | %.0f ns/update |\n", update_ns / n);
    std::printf("| make/unmake | %.1f ns/round-trip |\n", make_ns / n);
    std::printf("| deadline overshoot p50 / p99 (1ms 期限, 局面生成込み) | %.3f / %.3f ms |\n",
                overshoot[overshoot.size() / 2],
                overshoot[std::min(overshoot.size() - 1, overshoot.size() * 99 / 100)]);
}

/*
{
  "責務": { "cache_report": "cache miss への感度を、温まった状態と追い出した状態の cheap scan 時間の差で出す（#503）" },
  "処理": [
    "各局面で hf_begin と全合法手の採点を 1 回温めてから測る",
    "最終段 cache より大きい 64MiB の領域を走査して追い出してから、同じ処理を測る"
  ],
  "引数": { "entries": "teacher 付き局面" },
  "戻り値": {}
}
*/
void cache_report(const std::vector<TeacherEntry>& entries) {
    HyperFastRunner runner;
    std::vector<unsigned char> evictor(64u * 1024u * 1024u, 1);
    volatile unsigned sink = 0;
    std::vector<double> warm;
    std::vector<double> cold;
    for (const TeacherEntry& entry : entries) {
        const hf_position pos = to_core_position(entry.position);
        std::vector<hf_move> moves;
        for (const Move& m : entry.moves) {
            moves.push_back(to_core_move(m));
        }
        const auto scan = [&]() {
            const std::uint64_t start = hf_now_ns();
            (void)hf_begin(runner.core(), &pos, moves.data(), static_cast<std::uint32_t>(moves.size()));
            hf_limits limits{};
            limits.max_work_units = moves.size();
            (void)hf_run(runner.core(), &limits, nullptr);
            return static_cast<double>(hf_now_ns() - start);
        };
        const double per_move = 1.0 / static_cast<double>(moves.size());
        (void)scan();
        warm.push_back(scan() * per_move);
        for (std::size_t i = 0; i < evictor.size(); i += 64) {
            evictor[i] = static_cast<unsigned char>(evictor[i] + 1);
            sink = sink + evictor[i];
        }
        cold.push_back(scan() * per_move);
    }
    std::sort(warm.begin(), warm.end());
    std::sort(cold.begin(), cold.end());
    std::printf("| cheap scan warm cache (中央値) | %.0f ns/move |\n", warm[warm.size() / 2]);
    std::printf("| cheap scan cold cache (64MiB 追い出し後、中央値) | %.0f ns/move |\n", cold[cold.size() / 2]);
}

} // namespace

/*
{
  "責務": { "main": "quality-latency benchmark と C 性能報告を Markdown で標準出力へ書く" },
  "引数": { "argc": "引数の数", "argv": "[局面数] [seed]" },
  "戻り値": { "exit_code": "0" }
}
*/
int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "tune") {
        // offline 学習: 学習用と検証用の局面は seed を分ける
        const std::size_t train_count = argc > 2 ? static_cast<std::size_t>(std::atoi(argv[2])) : 60;
        std::vector<TeacherEntry> train;
        std::vector<TeacherEntry> test;
        for (const Position& position : generate_positions(1001, train_count, 8, 90)) {
            train.push_back(make_teacher_entry(position, 2));
        }
        for (const Position& position : generate_positions(2002, 60, 8, 90)) {
            test.push_back(make_teacher_entry(position, 2));
        }
        hf_params base{};
        (void)hf_params_preset(&base, 0);
        const TuneResult tuned = tune_params(train, base, TuneOptions{});
        std::printf("train regret %.1f -> %.1f (%zu evaluations)\n", tuned.before_regret, tuned.after_regret,
                    tuned.evaluations);
        std::printf("test regret %.1f -> %.1f\n", mean_regret_at_work(test, base, 160),
                    mean_regret_at_work(test, tuned.params, 160));
        std::printf("w_capture=%d w_promo=%d w_check=%d w_hang=%d w_king_danger=%d w_attack_delta=%d w_activity=%d "
                    "w_locality=%d w_king_move=%d\n",
                    tuned.params.w_capture, tuned.params.w_promo, tuned.params.w_check, tuned.params.w_hang,
                    tuned.params.w_king_danger, tuned.params.w_attack_delta, tuned.params.w_activity,
                    tuned.params.w_locality, tuned.params.w_king_move);
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "perf") {
        // C の性能だけを測る（teacher を読まないため短時間で終わる。PGO の profile 収集にも使う）
        std::vector<TeacherEntry> entries;
        for (const Position& position : generate_positions(503, 60, 8, 90)) {
            TeacherEntry entry;
            entry.position = position;
            entry.moves = generate_legal_moves(position);
            entries.push_back(std::move(entry));
        }
        perf_report(entries);
        cache_report(entries);
        return 0;
    }
    const std::size_t count = argc > 1 ? static_cast<std::size_t>(std::atoi(argv[1])) : 40;
    const std::uint64_t seed = argc > 2 ? static_cast<std::uint64_t>(std::atoll(argv[2])) : 503;
    const std::vector<Position> positions = generate_positions(seed, count, 8, 90);
    std::vector<TeacherEntry> entries;
    for (const Position& position : positions) {
        entries.push_back(make_teacher_entry(position, 2));
    }
#if defined(__clang__)
    const char* compiler = "clang " __VERSION__;
#elif defined(__GNUC__)
    const char* compiler = "gcc " __VERSION__;
#else
    const char* compiler = "unknown";
#endif
    std::printf(
        "# Hyper Fast benchmark\n\n- core: %s (abi %u)\n- compiler: %s\n- cpu: %s\n- positions: %zu (seed %llu)\n",
        hf_core_version(), hf_abi_version(), compiler, cpu_model().c_str(), entries.size(),
        static_cast<unsigned long long>(seed));
    std::printf("- teacher: alpha-beta (KingSafety) depth 3 over every legal move\n");

    std::printf("\n## Quality vs fixed work units (deterministic)\n\n");
    print_header();
    HyperFastRunner runner;
    for (const std::uint64_t units : {16u, 64u, 128u, 256u, 1024u, 4096u, 16384u}) {
        SearchLimits limits;
        limits.node_limit = units;
        print_row("work=" + std::to_string(units), measure_quality(entries, make_hyper_fast_chooser(runner, limits)));
    }

    std::printf("\n## Quality vs wall-clock budget\n\n");
    print_header();
    for (const int ms : {0, 1, 5, 10, 50, 100, 500, 1000}) {
        SearchLimits limits;
        limits.time_limit = std::chrono::milliseconds(ms);
        print_row("hyper_fast " + std::to_string(ms) + "ms",
                  measure_quality(entries, make_hyper_fast_chooser(runner, limits)));
    }

    std::printf("\n## Baselines\n\n");
    print_header();
    for (const int ms : {1, 5, 10, 50}) {
        print_row("alpha_beta " + std::to_string(ms) + "ms", measure_quality(entries, make_alpha_beta_chooser(ms, 4)));
    }
    print_row("greedy 1-ply", measure_quality(entries, make_greedy_chooser()));
    print_row("random legal", measure_quality(entries, make_random_chooser(seed)));

    std::printf("\n## Initial Top-K recall (after cheap scan)\n\n");
    for (const std::size_t k : {1u, 3u, 8u}) {
        std::printf("- Top-%zu recall: %.1f%%\n", k, initial_topk_recall(runner, entries, k) * 100);
    }

    perf_report(entries);
    cache_report(entries);
    return 0;
}
