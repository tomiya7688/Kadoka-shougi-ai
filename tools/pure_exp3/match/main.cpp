// {
//   責務: [kadoka_pure_exp3_match: 固定seedの開始局面から、EXP3 個体と同予算の flat Monte Carlo 対照を色を入れ替えて対局させ、勝敗・悪手率・計算量・時間・再現性を表示する],
//   依存: [kadoka_shogi_pure_exp3] [kadoka_shogi_runtime]
// }

#include "kadoka/engine.hpp"
#include "kadoka/exp3/exp3_engine.hpp"
#include "kadoka/exp3/exp3_rollout.hpp"
#include "kadoka/exp3/exp3_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::exp3;
using namespace kadoka::shogi::runtime;

namespace {

// 対局の条件（#489）。時間上限は両者同一、rollout 数の上限は既定値、最大手数は #488 と同じ
constexpr std::uint64_t kOpeningCount = 30;   // 仮の値（#489）
constexpr std::uint32_t kOpeningPlies = 4;    // 仮の値（#489）
constexpr int kMaxPlies = 160;                // 仮の値（#489）
constexpr std::int64_t kTimeLimitMs = 20;     // 仮の値（#489）
constexpr std::uint64_t kReproNodeLimit = 200; // 仮の値（#489）

/* {
  "責務": "same_move: Move に等値比較が無いため、全フィールドを比べる",
  "引数": ["lhs: 比較する一方の手", "rhs: 比較するもう一方の手"],
  "戻り値": "同じ手なら true"
} */
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {
  "責務": "is_mate_in_one_after: 指した直後に相手が 1 手で詰ませる手を持つかを判定する（悪手率の定義、#489）",
  "引数": ["position: 着手前の局面", "move: 指した手（合法手であること）"],
  "戻り値": "相手に 1 手詰みがあれば true",
  "処理": [
    "指した後の局面が終局なら false",
    "相手の合法手を Core で列挙し、指した後に相手の勝ちになる手があれば true"
  ],
  "副作用": "なし"
} */
bool is_mate_in_one_after(const Position& position, const Move& move) {
    const Position child = position.after_move(move);
    if (adjudicate_terminal_position(child).status != TerminalPositionStatus::Ongoing) {
        return false;
    }
    const Color opponent = child.side_to_move();
    for (const Move& reply : generate_legal_moves(child)) {
        const TerminalPositionResult after = adjudicate_terminal_position(child.after_move(reply));
        if (after.winner && *after.winner == opponent) {
            return true;
        }
    }
    return false;
}

/* {
  "責務": "MoveStats: 1 つの個体の探索を集計する",
  "フィールド": [
    "times_ms: 各手の探索時間（ミリ秒）",
    "nodes: 各手の rollout 数",
    "moves: 指した手数",
    "blunders: 指した直後に相手が 1 手詰みを持つ手の数",
    "illegal: 不正出力の回数",
    "top_probs: EXP3 の各手の最大混合確率（収束の指標。Baseline は空）"
  ]
} */
struct MoveStats {
    std::vector<double> times_ms;
    std::uint64_t nodes = 0;
    std::uint64_t moves = 0;
    std::uint64_t blunders = 0;
    std::uint64_t illegal = 0;
    std::vector<double> top_probs;
};

/* {
  "責務": "RecordingEngine: 別の Engine へ委譲しながら、時間・ノード・悪手・最大混合確率を記録する",
  "フィールド": ["inner_: 委譲先の Engine", "stats_: 記録先"]
} */
class RecordingEngine final : public Engine {
  public:
    using Engine::search;

    RecordingEngine(Engine& inner, MoveStats& stats) : inner_(inner), stats_(stats) {}

    /* {
      "責務": "name: 委譲先の名前を返す",
      "戻り値": "委譲先の表示名"
    } */
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    /* {
      "責務": "history_aware: 委譲先の履歴対応をそのまま返す",
      "戻り値": "委譲先が履歴つき探索を行うなら true"
    } */
    [[nodiscard]] bool history_aware() const override {
        return inner_.history_aware();
    }

    /* {
      "責務": "search: 履歴なしの探索を委譲し、結果を記録する",
      "引数": ["position: 局面", "limits: 探索の制限"],
      "戻り値": "委譲先の探索結果"
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const auto start = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(position, limits);
        record(position, result, start);
        return result;
    }

    /* {
      "責務": "search: 履歴つきの探索要求を委譲し、結果を記録する",
      "引数": ["request: 局面・上限・履歴"],
      "戻り値": "委譲先の探索結果"
    } */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override {
        const auto start = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(request);
        record(request.position, result, start);
        return result;
    }

  private:
    /* {
      "責務": "record: 1 手分の時間・ノード・悪手・混合確率を集計する",
      "引数": ["position: 着手前の局面", "result: 探索結果", "start: 探索の開始時刻"],
      "副作用": "stats_ を更新する"
    } */
    void record(const Position& position, const SearchResult& result, std::chrono::steady_clock::time_point start) {
        const auto elapsed = std::chrono::steady_clock::now() - start;
        stats_.times_ms.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
        stats_.nodes += result.nodes;
        ++stats_.moves;
        const std::vector<Move> legal = generate_legal_moves(position);
        const bool is_legal = std::any_of(legal.begin(), legal.end(),
                                          [&](const Move& move) { return same_move(move, result.best_move); });
        if (is_legal && is_mate_in_one_after(position, result.best_move)) {
            ++stats_.blunders;
        }
        const std::string marker = "top_prob=";
        const std::size_t at = result.info.find(marker);
        if (at != std::string::npos) {
            stats_.top_probs.push_back(std::stod(result.info.substr(at + marker.size())));
        }
    }

    Engine& inner_;
    MoveStats& stats_;
};

/* {
  "責務": "FlatMonteCarloBaseline: 根手へ順番に一様 rollout を割り当て、平均報酬最大の手を指す対照（#489 の同予算比較）",
  "フィールド": ["seed_: 乱数の種"],
  "補足": [
    "評価器は EXP3 と同じ run_uniform_rollout を使い、同一評価器の比較にする（#489）",
    "rollout 数の既定上限と打ち切り手数は EXP3 の既定 preset と同じ値を定数で持つ"
  ]
} */
class FlatMonteCarloBaseline final : public Engine {
  public:
    using Engine::search;

    explicit FlatMonteCarloBaseline(std::uint64_t seed) : seed_(seed) {}

    /* {
      "責務": "name: 対照の表示名を返す",
      "戻り値": "flat_monte_carlo_baseline"
    } */
    [[nodiscard]] std::string name() const override {
        return "flat_monte_carlo_baseline";
    }

    /* {
      "責務": "history_aware: 履歴つき探索を実装しているため true を返す",
      "戻り値": "true"
    } */
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    /* {
      "責務": "search: 履歴なしの探索。局面だけを履歴とみなして本体へ渡す",
      "引数": ["position: 局面", "limits: 探索の制限"],
      "戻り値": "探索結果"
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const Position single[1] = {position};
        return run(position, limits, std::span<const Position>(single, 1));
    }

    /* {
      "責務": "search: 履歴つき探索要求を処理する",
      "引数": ["request: 局面・上限・履歴（末尾は局面と一致すること）"],
      "戻り値": "探索結果",
      "エラー": "std::invalid_argument: 履歴が空、または末尾が局面と一致しない"
    } */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override {
        if (request.history.positions.empty() ||
            !detail::same_position(request.history.positions.back(), request.position)) {
            throw std::invalid_argument("search request history must end at the searched position");
        }
        return run(request.position, request.limits, request.history.positions);
    }

  private:
    /* {
      "責務": "run: 根手へ round-robin で一様 rollout を割り当て、平均報酬が最大の手を返す",
      "処理": [
        "終端なら指さずに返す。合法手の先頭を fallback として確保する",
        "試行 t は根手 t mod K に割り当て、時間上限で打ち切る",
        "試行済みの候補のうち平均報酬が最大の手を返す"
      ],
      "引数": ["position: 局面", "limits: 探索の制限", "history: 局面履歴（末尾は position）"],
      "戻り値": "探索結果"
    } */
    [[nodiscard]] SearchResult run(const Position& position, const SearchLimits& limits,
                                   std::span<const Position> history) {
        SearchResult result;
        if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
            result.info = "flat_monte_carlo stop=terminal";
            return result;
        }
        const std::vector<Move> moves = generate_legal_moves(position);
        if (moves.empty()) {
            result.info = "flat_monte_carlo stop=no_legal_moves";
            return result;
        }
        result.best_move = moves.front();
        result.depth = 1;

        const std::uint64_t node_budget = limits.node_limit.value_or(kDefaultNodeLimit);
        const auto started = std::chrono::steady_clock::now();
        const RolloutStop should_stop = [started, &limits] {
            return limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit;
        };
        const Color root = position.side_to_move();
        Exp3Rng rng(seed_);
        std::vector<double> sums(moves.size(), 0.0);
        std::vector<std::uint64_t> counts(moves.size(), 0);
        std::uint64_t trials = 0;
        std::string stop = "node_limit";
        while (trials < node_budget) {
            if (should_stop()) {
                stop = "time_limit";
                break;
            }
            const std::size_t arm = static_cast<std::size_t>(trials % moves.size());
            std::vector<Position> rollout_history(history.begin(), history.end());
            rollout_history.push_back(position.after_move(moves[arm]));
            const std::optional<double> reward =
                run_uniform_rollout(rollout_history, root, rng, kMaxRolloutPlies, should_stop);
            if (!reward) {
                stop = "time_limit";
                break;
            }
            sums[arm] += *reward;
            ++counts[arm];
            ++trials;
        }
        std::optional<std::size_t> best;
        double best_mean = -1.0;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            if (counts[i] == 0) {
                continue;
            }
            const double mean = sums[i] / static_cast<double>(counts[i]);
            if (!best || mean > best_mean) {
                best = i;
                best_mean = mean;
            }
        }
        if (best) {
            result.best_move = moves[*best];
        }
        result.nodes = trials;
        result.info = "flat_monte_carlo stop=" + stop + " trials=" + std::to_string(trials);
        return result;
    }

    static constexpr std::uint64_t kDefaultNodeLimit = 1000; // EXP3 の既定 node 上限と同じ、仮の値（#489）
    static constexpr std::uint32_t kMaxRolloutPlies = 200;   // EXP3 の既定 rollout 上限と同じ、仮の値（#489）

    std::uint64_t seed_;
};

/* {
  "責務": "make_opening: seed から決まる乱数で初期局面から数手進め、固定の開始局面を作る",
  "引数": ["seed: 開始局面の乱数の種"],
  "戻り値": "開始局面",
  "処理": ["各手で Core の合法手から乱数により 1 手を選ぶ（4 手）"]
} */
Position make_opening(std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    Position position = Position::startpos();
    for (std::uint32_t ply = 0; ply < kOpeningPlies; ++ply) {
        const std::vector<Move> moves = generate_legal_moves(position);
        if (moves.empty()) {
            break;
        }
        position = position.after_move(moves[static_cast<std::size_t>(rng() % moves.size())]);
    }
    return position;
}

/* {
  "責務": "mean: 値の平均を返す",
  "引数": ["values: 値の列"],
  "戻り値": "平均。空なら 0"
} */
double mean(const std::vector<double>& values) {
    if (values.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (double value : values) {
        sum += value;
    }
    return sum / static_cast<double>(values.size());
}

/* {
  "責務": "p95: 値の 95 パーセンタイル（最近傍順位）を返す",
  "引数": ["values: 値の列"],
  "戻り値": "95 パーセンタイル。空なら 0"
} */
double p95(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(values.size())));
    return values[std::min(values.size(), std::max<std::size_t>(rank, 1)) - 1];
}

} // namespace

/* {
  "責務": "main: 固定 seed の開始局面で EXP3 と対照を色を入れ替えて対局させ、結果を表示する",
  "処理": [
    "開始局面 30 個ごとに、色を入れ替えた 2 局を対局させる",
    "勝敗・不正出力・悪手率・計算量・時間を集計する",
    "同じ開始局面で EXP3 を 2 回探索し、手と試行数が一致するかを確かめる",
    "不正出力または再現性の不一致があれば終了コード 1 を返す"
  ],
  "戻り値": "0 は合格、1 は不正出力または再現性の不一致"
} */
int main() {
    MatchLimits limits;
    limits.black_search.time_limit = std::chrono::milliseconds(kTimeLimitMs);
    limits.white_search.time_limit = std::chrono::milliseconds(kTimeLimitMs);
    limits.max_plies = kMaxPlies;

    MoveStats exp3_stats;
    MoveStats base_stats;
    int exp3_wins = 0;
    int exp3_losses = 0;
    int exp3_draws = 0;
    int unresolved = 0;
    std::uint64_t repro_mismatches = 0;
    std::uint64_t games = 0;

    for (std::uint64_t opening_index = 0; opening_index < kOpeningCount; ++opening_index) {
        const Position opening = make_opening(1000 + opening_index);

        // 同じ開始局面で EXP3 を 2 回探索し、手と試行数が一致するかを確かめる（再現性）
        Exp3EngineConfig repro_config;
        repro_config.seed = 5000 + 2 * opening_index;
        repro_config.default_node_limit = kReproNodeLimit;
        Exp3Engine first(repro_config);
        Exp3Engine second(repro_config);
        SearchLimits repro_limits;
        repro_limits.node_limit = kReproNodeLimit;
        const SearchResult a = first.search(opening, repro_limits);
        const SearchResult b = second.search(opening, repro_limits);
        if (!same_move(a.best_move, b.best_move) || a.nodes != b.nodes || a.info != b.info) {
            ++repro_mismatches;
        }

        for (std::uint64_t swap = 0; swap < 2; ++swap) {
            const std::uint64_t game_index = 2 * opening_index + swap;
            Exp3EngineConfig config;
            config.seed = 5000 + game_index;
            Exp3Engine exp3(config);
            FlatMonteCarloBaseline baseline(7000 + game_index);
            RecordingEngine exp3_recorder(exp3, exp3_stats);
            RecordingEngine baseline_recorder(baseline, base_stats);
            // swap が 0 なら EXP3 が先手、1 なら後手
            Engine& black = swap == 0 ? static_cast<Engine&>(exp3_recorder) : static_cast<Engine&>(baseline_recorder);
            Engine& white = swap == 0 ? static_cast<Engine&>(baseline_recorder) : static_cast<Engine&>(exp3_recorder);

            const MatchResult played = run_headless_match(black, white, opening, limits);
            ++games;
            exp3_stats.illegal += swap == 0 ? played.black_illegal_outputs : played.white_illegal_outputs;
            base_stats.illegal += swap == 0 ? played.white_illegal_outputs : played.black_illegal_outputs;

            const GameResult result = played.outcome.result;
            const bool exp3_black = swap == 0;
            if (result == GameResult::Draw) {
                ++exp3_draws;
            } else if (result == GameResult::BlackWin || result == GameResult::WhiteWin) {
                const bool black_won = result == GameResult::BlackWin;
                if (black_won == exp3_black) {
                    ++exp3_wins;
                } else {
                    ++exp3_losses;
                }
            } else {
                ++unresolved;
            }
        }
    }

    const double decided = static_cast<double>(exp3_wins + exp3_losses + exp3_draws);
    const double exp3_score = decided > 0.0 ? (exp3_wins + 0.5 * exp3_draws) / decided : 0.0;
    std::cout << "pure_exp3 match openings=" << kOpeningCount << " games=" << games << " time_limit_ms=" << kTimeLimitMs
              << " max_plies=" << kMaxPlies << "\n";
    std::cout << "result exp3_wins=" << exp3_wins << " exp3_losses=" << exp3_losses << " draws=" << exp3_draws
              << " unresolved=" << unresolved << " exp3_score=" << exp3_score << "\n";
    std::cout << "bad_move_rate exp3="
              << (exp3_stats.moves ? static_cast<double>(exp3_stats.blunders) / static_cast<double>(exp3_stats.moves)
                                   : 0.0)
              << " baseline="
              << (base_stats.moves ? static_cast<double>(base_stats.blunders) / static_cast<double>(base_stats.moves)
                                   : 0.0)
              << " (blunders " << exp3_stats.blunders << "/" << exp3_stats.moves << ", " << base_stats.blunders << "/"
              << base_stats.moves << ")\n";
    std::cout << "illegal_outputs exp3=" << exp3_stats.illegal << " baseline=" << base_stats.illegal << "\n";
    std::cout << "time_ms exp3 mean=" << mean(exp3_stats.times_ms) << " p95=" << p95(exp3_stats.times_ms)
              << " baseline mean=" << mean(base_stats.times_ms) << " p95=" << p95(base_stats.times_ms) << "\n";
    std::cout << "nodes_per_move exp3="
              << (exp3_stats.moves ? static_cast<double>(exp3_stats.nodes) / static_cast<double>(exp3_stats.moves)
                                   : 0.0)
              << " baseline="
              << (base_stats.moves ? static_cast<double>(base_stats.nodes) / static_cast<double>(base_stats.moves)
                                   : 0.0)
              << "\n";
    std::cout << "convergence exp3_top_prob_mean=" << mean(exp3_stats.top_probs) << "\n";
    std::cout << "reproducibility mismatches=" << repro_mismatches << " of " << kOpeningCount << "\n";

    const bool ok = exp3_stats.illegal == 0 && base_stats.illegal == 0 && repro_mismatches == 0;
    return ok ? 0 : 1;
}
