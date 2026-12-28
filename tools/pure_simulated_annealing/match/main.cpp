// {
//   責務: [kadoka_pure_simulated_annealing_match: 固定seedの開始局面から、Simulated Annealingと同予算のαβ探索を色を入れ替えて対局させ、結果を表示する],
//   依存: [kadoka_shogi_pure_simulated_annealing] [kadoka_shogi_alpha_beta] [kadoka_shogi_runtime]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/annealing/pure_annealing_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/runtime/league_config.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

/* {
  "責務": "TimedEngine: 別のEngineの探索時間を記録しながら委譲する",
  "フィールド": [
    "inner: 委譲先のEngine",
    "times_ms: 各探索の所要時間（ミリ秒）",
    "moves: 着手数",
    "blunders: 悪手数",
    "nodes: 使ったノード数の合計"
  ]
}
*/
class TimedEngine final : public Engine {
  public:
    using Engine::search;

    explicit TimedEngine(Engine& inner) : inner_(inner) {}

    // {
    //   責務: [name: 委譲先の名前を返す],
    //   戻り値: [name: 委譲先の表示名],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    // {
    //   責務: [search: 委譲先で探索し、所要時間を記録する],
    //   引数: [position: 局面] [limits: 探索の制限],
    //   戻り値: [委譲先の探索結果],
    //   副作用: [times_ms に所要時間を追加する],
    //   エラー: [委譲先の例外をそのまま送出する]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const auto start = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(position, limits);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        times_ms.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
        nodes += result.nodes;
        ++moves;
        if (is_blunder(position, result.best_move)) {
            ++blunders;
        }
        return result;
    }

    std::vector<double> times_ms{};
    std::uint64_t moves = 0;
    std::uint64_t blunders = 0;
    std::uint64_t nodes = 0;

  private:
    /* {
      "責務": "is_blunder: 指した手が参照探索の最善手より閾値以上悪いかを判定する（悪手率の定義）",
      "引数": [
        "position: 着手前の局面",
        "move: 指した手"
      ],
      "戻り値": "参照評価の損失が kBlunderThresholdCp より大きければtrue",
      "処理": [
        "1: 参照探索（固定深さ3・駒得評価）で局面の最善値を得る",
        "2: 指した手の後の局面を同じ参照で評価し符号を反転する",
        "3: 差を閾値と比べる"
      ],
      "副作用": "なし"
    }
    */
    static bool is_blunder(const Position& position, const Move& move) {
        constexpr int kBlunderThresholdCp = 200; // 暫定値 #485
        kadoka::alpha_beta::MaterialEvaluator evaluator;
        kadoka::alpha_beta::SearchOptions reference;
        reference.max_depth = 3;
        reference.node_limit = 200000; // 暫定値 #485
        const auto best = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(position, reference);
        const Position child = position.after_move(move);
        if (generate_legal_moves(child).empty()) {
            return false; // 詰ませた手は悪手ではない
        }
        kadoka::alpha_beta::SearchOptions child_reference = reference;
        child_reference.max_depth = reference.max_depth - 1; // 根より1手深い分を引いて深さを揃える
        const auto after = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(child, child_reference);
        return best.score - (-after.score) > kBlunderThresholdCp;
    }

    Engine& inner_;
};

// {
//   責務: [AlphaBetaBaseline: 対照のαβ探索（反復深化・駒得評価）をEngineとして動かす],
//   フィールド: [evaluator_: 駒の価値の評価関数] [node_limit_: ノード数の上限]
// }
class AlphaBetaBaseline final : public Engine {
  public:
    using Engine::search;

    explicit AlphaBetaBaseline(std::int64_t node_limit) : node_limit_(node_limit) {}

    // {
    //   責務: [name: 対照の表示名を返す],
    //   戻り値: [name: "alpha_beta_baseline"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return "alpha_beta_baseline";
    }

    /* {
      "責務": "search: αβ探索で最善手を選ぶ（制限のノード数を上限とする）",
      "引数": [
        "position: 局面",
        "limits: 探索の制限（node_limit があれば使う）"
      ],
      "戻り値": "最善手・評価値・ノード数・深さ",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        kadoka::alpha_beta::SearchOptions options;
        options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : node_limit_;
        if (limits.time_limit) {
            options.time_limit_ms = std::max<std::int64_t>(1, limits.time_limit->count());
        }
        const auto result = kadoka::alpha_beta::AlphaBetaSearch(evaluator_).search(position, options);
        SearchResult out;
        if (result.best_move) {
            out.best_move = *result.best_move;
        } else {
            out.best_move = generate_legal_moves(position).front();
        }
        out.score_cp = result.score;
        out.nodes = result.nodes;
        out.depth = static_cast<unsigned>(result.depth_reached);
        out.info = "alpha_beta_baseline";
        return out;
    }

  private:
    kadoka::alpha_beta::MaterialEvaluator evaluator_{};
    std::int64_t node_limit_;
};

// {
//   責務: [opening_position: seedから決まる数手の開始局面を作る],
//   引数: [seed: 乱数seed] [plies: 合法手を指す手数],
//   戻り値: [開始局面],
//   処理: [1: 初期局面から mt19937_64 で合法手を選んで指す] [2: 合法手が無ければそこで止める]
// }
Position opening_position(std::uint64_t seed, int plies) {
    std::mt19937_64 engine(seed);
    Position position = Position::startpos();
    for (int ply = 0; ply < plies; ++ply) {
        const auto legal = generate_legal_moves(position);
        if (legal.empty()) {
            break;
        }
        position = position.after_move(legal[engine() % legal.size()]);
    }
    return position;
}

// {
//   責務: [percentile95: 所要時間の95パーセンタイルを返す],
//   引数: [times: 所要時間の列],
//   戻り値: [95パーセンタイル（空なら0）],
//   処理: [1: 昇順に並べる] [2: 順位の切り上げで値を選ぶ]
// }
double percentile95(std::vector<double> times) {
    if (times.empty()) {
        return 0.0;
    }
    std::sort(times.begin(), times.end());
    const auto index = static_cast<std::size_t>((times.size() * 95 + 99) / 100) - 1;
    return times[std::min(index, times.size() - 1)];
}

} // namespace

/* {
  "責務": "main: 固定seedの対局を行い、勝敗・非合法出力・着手時間を表示する",
  "引数": [
    "games: 対局数（引数1、既定4・偶数推奨）",
    "seed: 基準seed（引数2、既定1）",
    "node_limit: 両者の探索ノード数（引数3、既定20000）",
    "max_plies: 手数の上限（引数4、既定200）",
    "time_ms: 1手の時間上限（引数5、既定0=ノード上限のみ。指定時はノード上限を実質無効にして同一時間で比べる）",
    "config: 共通リーグ設定ファイル（引数6、省略可）。指定時は対局規則と上限をすべて設定から取り、引数4は使わない"
  ],
  "戻り値": "正常終了時0、不正な引数は2",
  "処理": [
    "1: 各対局で固定seedの開始局面を作る",
    "2: 色を入れ替えて run_headless_match で対局する",
    "3: 結果を集計して表示する"
  ]
}
*/
int main(int argc, char** argv) {
    const int games = argc > 1 ? std::atoi(argv[1]) : 4;
    const auto seed = static_cast<std::uint64_t>(argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1);
    const auto node_limit = static_cast<std::uint64_t>(argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 20000);
    const auto max_plies = static_cast<std::uint32_t>(argc > 4 ? std::strtoul(argv[4], nullptr, 10) : 200);
    const auto time_ms = static_cast<std::int64_t>(argc > 5 ? std::strtoll(argv[5], nullptr, 10) : 0);
    if (games <= 0 || node_limit == 0 || max_plies == 0 || time_ms < 0) {
        std::cerr << "usage: kadoka_pure_simulated_annealing_match [games>0] [seed] [node_limit>0] [max_plies>0] "
                     "[time_ms>=0]\n";
        return 2;
    }
    // 時間比較では、ノード上限を実質無効にして時間だけで止める（暫定値 #485）
    const std::uint64_t effective_nodes = time_ms > 0 ? 100000000ULL : node_limit;

    int sa_wins = 0;
    int baseline_wins = 0;
    int draws = 0;
    std::uint32_t illegal_outputs = 0;
    std::vector<double> sa_times;
    std::vector<double> baseline_times;
    std::uint64_t sa_moves = 0, sa_blunders = 0, sa_nodes = 0;
    std::uint64_t base_moves = 0, base_blunders = 0, base_nodes = 0;

    std::optional<kadoka::shogi::runtime::LeagueConfig> config;
    if (argc > 6) {
        try {
            config = kadoka::shogi::runtime::load_league_config(argv[6]);
        } catch (const std::exception& error) {
            std::cerr << error.what() << "\n";
            return 2;
        }
    }

    for (int game = 0; game < games; ++game) {
        const std::uint64_t game_seed = seed + static_cast<std::uint64_t>(game);
        const Position start = opening_position(game_seed, 4);
        kadoka::annealing::PureAnnealingOptions options;
        options.seed = game_seed;
        kadoka::annealing::PureAnnealingEngine sa(options);
        AlphaBetaBaseline baseline(static_cast<std::int64_t>(effective_nodes));

        // 偶数局は先手が SA、奇数局は後手が SA（色を入れ替える）
        const bool sa_black = game % 2 == 0;
        TimedEngine timed_sa(sa);
        TimedEngine timed_baseline(baseline);
        Engine& black = sa_black ? static_cast<Engine&>(timed_sa) : static_cast<Engine&>(timed_baseline);
        Engine& white = sa_black ? static_cast<Engine&>(timed_baseline) : static_cast<Engine&>(timed_sa);

        MatchLimits limits;
        limits.black_search.node_limit = effective_nodes;
        limits.white_search.node_limit = effective_nodes;
        if (time_ms > 0) {
            limits.black_search.time_limit = std::chrono::milliseconds(time_ms);
            limits.white_search.time_limit = std::chrono::milliseconds(time_ms);
        }
        limits.max_plies = max_plies;
        if (config) {
            limits = config->to_match_limits(limits.black_search, limits.white_search);
        }
        const MatchResult match = run_headless_match(black, white, start, limits);
        if (game == 0) {
            std::cout << "match_limits_hash=" << match.limits_hash << " match_limits=" << match.limits_record << "\n";
        }
        illegal_outputs += match.black_illegal_outputs + match.white_illegal_outputs;

        const auto& sa_series = timed_sa.times_ms;
        const auto& baseline_series = timed_baseline.times_ms;
        sa_times.insert(sa_times.end(), sa_series.begin(), sa_series.end());
        baseline_times.insert(baseline_times.end(), baseline_series.begin(), baseline_series.end());

        sa_moves += timed_sa.moves;
        sa_blunders += timed_sa.blunders;
        sa_nodes += timed_sa.nodes;
        base_moves += timed_baseline.moves;
        base_blunders += timed_baseline.blunders;
        base_nodes += timed_baseline.nodes;

        const auto winner = match.outcome.winner;
        std::string who = "draw";
        if (winner) {
            const bool sa_won = (*winner == Color::Black) == sa_black;
            who = sa_won ? "pure_simulated_annealing" : "alpha_beta_baseline";
            (sa_won ? sa_wins : baseline_wins) += 1;
        } else {
            ++draws;
        }
        std::cout << "game=" << game << " seed=" << game_seed << " sa_color=" << (sa_black ? "black" : "white")
                  << " plies=" << match.accepted_moves.size() << " winner=" << who
                  << " reason=" << static_cast<int>(match.outcome.reason) << "\n";
    }

    const auto rate = [](std::uint64_t part, std::uint64_t total) {
        return total == 0 ? 0.0 : static_cast<double>(part) / static_cast<double>(total);
    };
    // 勝率は引き分けを0.5勝として数える
    const double sa_score =
        rate(static_cast<std::uint64_t>(sa_wins * 2 + draws), static_cast<std::uint64_t>(games) * 2);
    std::cout << "summary games=" << games << " node_limit=" << node_limit << " time_ms=" << time_ms
              << " pure_sa_wins=" << sa_wins << " baseline_wins=" << baseline_wins << " draws=" << draws
              << " sa_score_rate=" << sa_score << " illegal_outputs=" << illegal_outputs
              << " sa_p95_ms=" << percentile95(sa_times) << " baseline_p95_ms=" << percentile95(baseline_times)
              << " sa_blunder_rate=" << rate(sa_blunders, sa_moves)
              << " baseline_blunder_rate=" << rate(base_blunders, base_moves)
              << " sa_nodes_per_move=" << rate(sa_nodes, sa_moves)
              << " baseline_nodes_per_move=" << rate(base_nodes, base_moves) << "\n";
    return illegal_outputs == 0 ? 0 : 1;
}
