#include "kadoka/hyper_fast/hyper_fast_bench.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>

namespace kadoka::shogi::hyper_fast::bench {

namespace {

constexpr int kMateScore = 30000;
constexpr double kRegretCap = 2000.0;
constexpr double kBlunderCp = 300.0;

/*
{
  "責務": { "pick_index": "[0, count) の一様な添字を返す（処理系依存の分布を避ける）" },
  "引数": { "engine": "乱数列", "count": "添字の個数（1 以上）" },
  "戻り値": { "index": "添字" }
}
*/
std::size_t pick_index(std::mt19937_64& engine, std::size_t count) {
    const std::uint64_t range = count;
    const std::uint64_t threshold = (0ULL - range) % range;
    while (true) {
        const std::uint64_t value = engine();
        if (value >= threshold) {
            return static_cast<std::size_t>(value % range);
        }
    }
}

/*
{
  "責務": { "percentile": "昇順に並べた値のパーセンタイルを返す" },
  "引数": { "sorted": "昇順の値", "q": "0..1" },
  "戻り値": { "value": "値。空なら 0" }
}
*/
double percentile(const std::vector<double>& sorted, double q) {
    if (sorted.empty()) {
        return 0.0;
    }
    const std::size_t index =
        std::min(sorted.size() - 1, static_cast<std::size_t>(std::ceil(q * sorted.size())) - (q > 0 ? 1 : 0));
    return sorted[index];
}

/*
{
  "責務": { "index_of": "合法手の中の着手の添字を返す" },
  "引数": { "moves": "合法手", "move": "探す着手" },
  "戻り値": { "index": "添字。無ければ -1" }
}
*/
int index_of(const std::vector<Move>& moves, const Move& move) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        const Move& m = moves[i];
        if (m.from == move.from && m.to == move.to && m.drop_piece == move.drop_piece && m.promote == move.promote) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace

/*
{
  "責務": { "generate_positions": "seed から決定的にランダム対局の局面を作る" },
  "引数": { "seed": "乱数の種", "count": "局面数", "min_ply": "最小手数", "max_ply": "最大手数" },
  "戻り値": { "positions": "終端でない局面の列" }
}
*/
std::vector<Position> generate_positions(std::uint64_t seed, std::size_t count, unsigned min_ply, unsigned max_ply) {
    std::mt19937_64 engine(seed);
    std::vector<Position> out;
    while (out.size() < count) {
        Position position = Position::startpos();
        const unsigned target = min_ply + static_cast<unsigned>(pick_index(engine, max_ply - min_ply + 1));
        bool ok = true;
        for (unsigned ply = 0; ply < target; ++ply) {
            const std::vector<Move> moves = generate_legal_moves(position);
            if (moves.empty()) {
                ok = false;
                break;
            }
            position = position.after_move(moves[pick_index(engine, moves.size())]);
        }
        if (ok && !generate_legal_moves(position).empty()) {
            out.push_back(position);
        }
    }
    return out;
}

/*
{
  "責務": { "make_teacher_entry": "各合法手の後を αβ で読んで teacher の評価値を作る" },
  "引数": { "position": "局面", "child_depth": "着手後の探索深さ" },
  "戻り値": { "entry": "teacher の全手評価" }
}
*/
TeacherEntry make_teacher_entry(const Position& position, int child_depth) {
    TeacherEntry entry;
    entry.position = position;
    entry.moves = generate_legal_moves(position);
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = child_depth;
    options.node_limit = 200000;
    bool first = true;
    for (const Move& move : entry.moves) {
        const Position child = position.after_move(move);
        int score = 0;
        if (adjudicate_terminal_position(child).status != TerminalPositionStatus::Ongoing) {
            score = kMateScore;
        } else {
            score = -searcher.search(child, options).score;
        }
        entry.scores.push_back(score);
        if (first || score > entry.best_score) {
            entry.best_score = score;
            first = false;
        }
    }
    entry.mate_available = entry.best_score >= kMateScore;
    return entry;
}

/*
{
  "責務": { "measure_quality": "選び手を全局面へ当てて、品質と遅延の指標を集計する" },
  "引数": { "entries": "teacher 付き局面", "chooser": "手の選び手" },
  "戻り値": { "metrics": "指標" }
}
*/
QualityMetrics measure_quality(const std::vector<TeacherEntry>& entries, const Chooser& chooser) {
    QualityMetrics m;
    m.positions = entries.size();
    std::vector<double> latencies;
    double regret_sum = 0;
    std::size_t top1 = 0;
    std::size_t top3 = 0;
    std::size_t blunders = 0;
    std::size_t mate_miss = 0;
    std::uint64_t probes = 0;
    std::uint64_t total_ns = 0;
    std::uint64_t churn = 0;
    for (const TeacherEntry& entry : entries) {
        const Choice choice = chooser(entry.position);
        latencies.push_back(static_cast<double>(choice.latency_ns) / 1e6);
        total_ns += choice.latency_ns;
        probes += choice.probes;
        churn += choice.best_changes;
        const int index = index_of(entry.moves, choice.move);
        const int score = index < 0
                              ? entry.scores.empty() ? 0 : *std::min_element(entry.scores.begin(), entry.scores.end())
                              : entry.scores[static_cast<std::size_t>(index)];
        const double regret = std::min<double>(kRegretCap, entry.best_score - score);
        regret_sum += regret;
        if (regret >= kBlunderCp) {
            ++blunders;
        }
        if (score >= entry.best_score) {
            ++top1;
        }
        std::size_t better = 0;
        for (const int other : entry.scores) {
            if (other > score) {
                ++better;
            }
        }
        if (better < 3) {
            ++top3;
        }
        if (entry.mate_available) {
            ++m.mate_positions;
            if (score < kMateScore) {
                ++mate_miss;
            }
        }
    }
    const double n = entries.empty() ? 1.0 : static_cast<double>(entries.size());
    std::sort(latencies.begin(), latencies.end());
    m.top1 = static_cast<double>(top1) / n;
    m.top3 = static_cast<double>(top3) / n;
    m.mean_regret_cp = regret_sum / n;
    m.blunder_rate = static_cast<double>(blunders) / n;
    m.mate_miss_rate =
        m.mate_positions == 0 ? 0.0 : static_cast<double>(mate_miss) / static_cast<double>(m.mate_positions);
    m.p50_ms = percentile(latencies, 0.50);
    m.p95_ms = percentile(latencies, 0.95);
    m.p99_ms = percentile(latencies, 0.99);
    m.probes_per_sec = total_ns == 0 ? 0.0 : static_cast<double>(probes) / (static_cast<double>(total_ns) / 1e9);
    m.best_churn = static_cast<double>(churn) / n;
    return m;
}

/*
{
  "責務": { "initial_topk_recall": "cheap scan 直後の上位 K に teacher best が入る割合を求める" },
  "引数": { "runner": "実行器", "entries": "局面", "k": "上位の件数" },
  "戻り値": { "recall": "0..1" }
}
*/
double initial_topk_recall(HyperFastRunner& runner, const std::vector<TeacherEntry>& entries, std::size_t k) {
    std::size_t hit = 0;
    for (const TeacherEntry& entry : entries) {
        hf_limits limits{};
        limits.max_work_units = entry.moves.size();
        const hf_snapshot snapshot = runner.run_prepared(entry.position, entry.moves, limits);
        for (std::size_t i = 0; i < std::min<std::size_t>(k, snapshot.top_count); ++i) {
            if (entry.scores[snapshot.top[i].index] >= entry.best_score) {
                ++hit;
                break;
            }
        }
    }
    return entries.empty() ? 0.0 : static_cast<double>(hit) / static_cast<double>(entries.size());
}

/*
{
  "責務": { "make_hyper_fast_chooser": "Hyper Fast を選び手にする" },
  "引数": { "runner": "実行器", "limits": "探索の上限" },
  "戻り値": { "chooser": "選び手" }
}
*/
Chooser make_hyper_fast_chooser(HyperFastRunner& runner, SearchLimits limits) {
    return [&runner, limits](const Position& position) {
        const Position single[1] = {position};
        const std::uint64_t start = hf_now_ns();
        const HyperFastOutcome outcome = runner.run(position, std::span<const Position>(single, 1), limits, nullptr);
        Choice choice;
        choice.latency_ns = hf_now_ns() - start;
        choice.move = outcome.result.best_move;
        choice.probes = outcome.snapshot.probes;
        choice.best_changes = outcome.snapshot.best_changes;
        return choice;
    };
}

/*
{
  "責務": { "make_alpha_beta_chooser": "時間制限つきの αβ を選び手にする" },
  "引数": { "time_limit_ms": "時間上限", "max_depth": "深さの上限" },
  "戻り値": { "chooser": "選び手" }
}
*/
Chooser make_alpha_beta_chooser(std::int64_t time_limit_ms, int max_depth) {
    return [time_limit_ms, max_depth](const Position& position) {
        const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
        const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = max_depth;
        options.time_limit_ms = time_limit_ms;
        const std::uint64_t start = hf_now_ns();
        const kadoka::alpha_beta::SearchResult found = searcher.search(position, options);
        Choice choice;
        choice.latency_ns = hf_now_ns() - start;
        // 時間内に深さ 1 も終わらなければ、合法手の先頭を返す
        choice.move = found.best_move.value_or(generate_legal_moves(position).front());
        choice.probes = found.nodes;
        return choice;
    };
}

/*
{
  "責務": { "make_greedy_chooser": "1 手先の駒得だけで選ぶ" },
  "戻り値": { "chooser": "選び手" }
}
*/
Chooser make_greedy_chooser() {
    return [](const Position& position) {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const std::uint64_t start = hf_now_ns();
        const std::vector<Move> moves = generate_legal_moves(position);
        std::size_t best = 0;
        int best_score = -1000000;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            const int score = -evaluator.evaluate(position.after_move(moves[i]));
            if (score > best_score) {
                best_score = score;
                best = i;
            }
        }
        Choice choice;
        choice.move = moves[best];
        choice.latency_ns = hf_now_ns() - start;
        return choice;
    };
}

/*
{
  "責務": { "make_random_chooser": "seed 付きの一様ランダムな合法手を選ぶ" },
  "引数": { "seed": "乱数の種" },
  "戻り値": { "chooser": "選び手" }
}
*/
Chooser make_random_chooser(std::uint64_t seed) {
    auto engine = std::make_shared<std::mt19937_64>(seed);
    return [engine](const Position& position) {
        const std::uint64_t start = hf_now_ns();
        const std::vector<Move> moves = generate_legal_moves(position);
        Choice choice;
        choice.move = moves[pick_index(*engine, moves.size())];
        choice.latency_ns = hf_now_ns() - start;
        return choice;
    };
}

/*
{
  "責務": { "mean_regret_at_work": "固定 work unit での平均 regret を求める" },
  "引数": { "entries": "局面", "params": "重み", "work_units": "固定 work unit" },
  "戻り値": { "regret": "平均 regret（cp）" }
}
*/
double mean_regret_at_work(const std::vector<TeacherEntry>& entries, const hf_params& params,
                           std::uint64_t work_units) {
    HyperFastRunner runner;
    runner.set_params(params);
    double sum = 0;
    for (const TeacherEntry& entry : entries) {
        hf_limits limits{};
        limits.max_work_units = work_units;
        const hf_snapshot snapshot = runner.run_prepared(entry.position, entry.moves, limits);
        const int index = snapshot.top_count > 0 ? snapshot.top[0].index : 0;
        sum += std::min<double>(kRegretCap, entry.best_score - entry.scores[static_cast<std::size_t>(index)]);
    }
    return entries.empty() ? 0.0 : sum / static_cast<double>(entries.size());
}

/*
{
  "責務": { "tune_params": "平均 regret が下がるよう、重みを座標降下で offline 調整する" },
  "処理": ["対象の重みを 1 つずつ増減し、regret が下がれば採用する", "周回を繰り返す"],
  "引数": { "entries": "学習用の局面", "base": "出発点", "options": "設定" },
  "戻り値": { "result": "学習後の重みと前後の regret" }
}
*/
TuneResult tune_params(const std::vector<TeacherEntry>& entries, const hf_params& base, const TuneOptions& options) {
    int32_t hf_params::*const fields[] = {&hf_params::w_capture,  &hf_params::w_promo,       &hf_params::w_check,
                                          &hf_params::w_hang,     &hf_params::w_king_danger, &hf_params::w_attack_delta,
                                          &hf_params::w_activity, &hf_params::w_locality,    &hf_params::w_king_move};
    TuneResult result;
    result.params = base;
    result.before_regret = mean_regret_at_work(entries, base, options.work_units);
    result.evaluations = 1;
    double best = result.before_regret;
    for (int round = 0; round < options.rounds; ++round) {
        for (int32_t hf_params::*field : fields) {
            for (const int step : options.steps) {
                hf_params trial = result.params;
                trial.*field = std::clamp(trial.*field + step, 0, 64);
                if (trial.*field == result.params.*field) {
                    continue;
                }
                const double regret = mean_regret_at_work(entries, trial, options.work_units);
                ++result.evaluations;
                if (regret < best) {
                    best = regret;
                    result.params = trial;
                }
            }
        }
    }
    result.params.preset_id = 1;
    result.after_regret = best;
    return result;
}

} // namespace kadoka::shogi::hyper_fast::bench
