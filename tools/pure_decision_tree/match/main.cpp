#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/decision_tree/pure_decision_tree_engine.hpp"
#include "kadoka/decision_tree/training.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;
using namespace kadoka::shogi::decision_tree;

namespace {

/* {
  "責務": "TimedEngine: 別の Engine の探索時間・ノード数・悪手数を記録しながら委譲する",
  "フィールド": [
    "inner: 委譲先の Engine",
    "times_ms: 各探索の所要時間（ミリ秒）",
    "moves: 着手数",
    "blunders: 悪手数",
    "nodes: 使ったノード数の合計"
  ]
} */
class TimedEngine final : public Engine {
  public:
    using Engine::search;

    explicit TimedEngine(Engine& inner) : inner_(inner) {}

    // {
    //   責務: [name: 委譲先の名前を返す],
    //   戻り値: [name: 委譲先の名前],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    /* {
      "責務": "search: 委譲先で探索し、時間・悪手・ノード数を記録する",
      "引数": ["position: 局面", "limits: 探索の制限"],
      "戻り値": "委譲先の探索結果",
      "副作用": "記録値が増える",
      "エラー": "なし"
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const auto start = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(position, limits);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        times_ms.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
        nodes += result.nodes;
        ++moves;
        if (result.best_move.to.valid() && is_blunder(position, result.best_move)) {
            ++blunders;
        }
        return result;
    }

    std::vector<double> times_ms;
    std::uint64_t moves{0};
    std::uint64_t blunders{0};
    std::uint64_t nodes{0};

  private:
    /* {
      "責務": "is_blunder: 指した手が参照探索の最善より駒得で 200cp 以上悪いかを調べる（tabu の悪手判定と同じ基準）",
      "引数": ["position: 指す前の局面", "move: 指した手"],
      "戻り値": "悪手なら true",
      "処理": ["参照探索で最善値を得る", "指した後の局面を同じ参照で評価し符号を反転する", "差を閾値と比べる"],
      "副作用": "なし",
      "エラー": "なし"
    } */
    static bool is_blunder(const Position& position, const Move& move) {
        constexpr int kBlunderThresholdCp = 200; // 暫定値 #476（tabu #485 と同じ基準）
        kadoka::alpha_beta::MaterialEvaluator evaluator;
        kadoka::alpha_beta::SearchOptions reference;
        reference.max_depth = 3;
        reference.node_limit = 200000; // 暫定値 #476
        const auto best = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(position, reference);
        const Position child = position.after_move(move);
        if (generate_legal_moves(child).empty()) {
            return false; // 詰ませた手は悪手ではない
        }
        kadoka::alpha_beta::SearchOptions child_reference = reference;
        child_reference.max_depth = reference.max_depth - 1; // 根より 1 手深い分を引いて深さを揃える
        const auto after = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(child, child_reference);
        return best.score - (-after.score) > kBlunderThresholdCp;
    }

    Engine& inner_;
};

/* {
  "責務": "AlphaBetaBaseline: 対照のαβ探索（反復深化・駒得評価）を Engine として動かす",
  "フィールド": ["node_limit_: 1 手あたりのノード上限"]
} */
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
      "引数": ["position: 局面", "limits: 探索の制限"],
      "戻り値": "最善手・評価値・ノード数・深さ",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        kadoka::alpha_beta::SearchOptions options;
        options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : node_limit_;
        if (limits.time_limit) {
            options.time_limit_ms = std::max<std::int64_t>(1, limits.time_limit->count());
        }
        const auto result = kadoka::alpha_beta::AlphaBetaSearch(evaluator_).search(position, options);
        SearchResult out;
        out.best_move = result.best_move ? *result.best_move : generate_legal_moves(position).front();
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
//   責務: [opening_position: seed から決まる数手の開始局面を作る],
//   引数: [seed: 乱数 seed] [plies: 合法手を指す手数],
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
//   責務: [percentile95: 所要時間の 95 パーセンタイルを返す],
//   引数: [times: 所要時間の列],
//   戻り値: [95 パーセンタイル（空なら 0）],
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

// {
//   責務: [main: 自己生成データで決定木を学習し、固定 seed の対局で αβ 対照と同予算で比べる],
//   引数: [argv: 対局数 seed node_limit max_plies time_ms train_games],
//   処理: [1: 学習データを作り検証で木を選ぶ] [2: 色を入れ替えて headless 対局する] [3: 集計を表示する] [4: 不正出力が無ければ 0 を返す],
//   戻り値: [不正出力が 0 なら 0、あれば 1],
//   副作用: [標準出力へ結果を書く],
//   エラー: [引数が不正なら 2 を返す]
// }
int main(int argc, char** argv) {
    const int games = argc > 1 ? std::atoi(argv[1]) : 4;
    const auto seed = static_cast<std::uint64_t>(argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1);
    const auto node_limit = static_cast<std::uint64_t>(argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 1000);
    const auto max_plies = static_cast<std::uint32_t>(argc > 4 ? std::strtoul(argv[4], nullptr, 10) : 200);
    const auto time_ms = static_cast<std::int64_t>(argc > 5 ? std::strtoll(argv[5], nullptr, 10) : 0);
    const auto train_games = static_cast<std::uint32_t>(argc > 6 ? std::strtoul(argv[6], nullptr, 10) : 256);
    if (games <= 0 || node_limit == 0 || max_plies == 0 || time_ms < 0 || train_games < 2) {
        std::cerr << "usage: kadoka_pure_decision_tree_match [games>0] [seed] [node_limit>0] [max_plies>0] "
                     "[time_ms>=0] [train_games>=2]\n";
        return 2;
    }

    // 学習は自己生成データだけで行い、検証データで深さと葉の最小件数を選ぶ（#476）
    SelfPlayOptions self_play;
    self_play.seed = seed;
    self_play.games = train_games;
    self_play.max_plies = 120;
    self_play.heldout_modulo = 4;
    const SplitDataset split = generate_selfplay_dataset(self_play);
    const ValidationResult chosen = fit_with_validation(split.train, split.heldout, default_tree_grid());
    // 目標値が 0 の行の割合（学習データの偏りを見る。改善前後の比較に使う #476）
    std::size_t zero_rows = 0;
    for (const double target : split.train.targets) {
        zero_rows += target == 0.0 ? 1 : 0;
    }
    const std::size_t all_rows = split.train.targets.size();
    // 検証データで常に 0 を返す予測の平均二乗誤差（木が目標値の大きさを捉えたかの基準。#476）
    double heldout_zero_mse = 0.0;
    for (const double target : split.heldout.targets) {
        heldout_zero_mse += target * target;
    }
    heldout_zero_mse /= static_cast<double>(split.heldout.targets.size());
    std::cout << "model nodes=" << chosen.tree.node_count() << " max_depth=" << chosen.params.max_depth
              << " min_samples_leaf=" << chosen.params.min_samples_leaf << " heldout_mse=" << chosen.heldout_mse
              << " train_rows=" << split.train.targets.size() << " heldout_rows=" << split.heldout.targets.size()
              << " train_zero_rate=" << static_cast<double>(zero_rows) / static_cast<double>(all_rows)
              << " heldout_zero_mse=" << heldout_zero_mse
              << " train_mse=" << mean_squared_error(chosen.tree, split.train) << " train_mean="
              << std::accumulate(split.train.targets.begin(), split.train.targets.end(), 0.0) /
                     static_cast<double>(all_rows)
              << " heldout_mean="
              << std::accumulate(split.heldout.targets.begin(), split.heldout.targets.end(), 0.0) /
                     static_cast<double>(split.heldout.targets.size())
              << "\n";

    // 同予算の対照は時間比較の時だけノード上限を実質無効にして時間で止める（暫定値 #476）
    const std::uint64_t effective_nodes = time_ms > 0 ? 100000000ULL : node_limit;
    int tree_wins = 0;
    int baseline_wins = 0;
    int draws = 0;
    std::uint32_t illegal_outputs = 0;
    std::vector<double> tree_times;
    std::vector<double> baseline_times;
    std::uint64_t tree_moves = 0, tree_blunders = 0, tree_nodes = 0;
    std::uint64_t base_moves = 0, base_blunders = 0, base_nodes = 0;
    for (int game = 0; game < games; ++game) {
        const std::uint64_t game_seed = seed + static_cast<std::uint64_t>(game);
        const Position start = opening_position(game_seed, 4);
        PureDecisionTreeConfig config;
        config.seed = game_seed;
        config.default_node_limit = effective_nodes;
        config.max_depth = chosen.params.max_depth;
        config.min_samples_leaf = chosen.params.min_samples_leaf;
        PureDecisionTreeEngine tree(chosen.tree, config);
        AlphaBetaBaseline baseline(static_cast<std::int64_t>(effective_nodes));

        // 偶数局は先手が決定木、奇数局は後手が決定木（色を入れ替える）
        const bool tree_black = game % 2 == 0;
        TimedEngine timed_tree(tree);
        TimedEngine timed_baseline(baseline);
        Engine& black = tree_black ? static_cast<Engine&>(timed_tree) : static_cast<Engine&>(timed_baseline);
        Engine& white = tree_black ? static_cast<Engine&>(timed_baseline) : static_cast<Engine&>(timed_tree);

        MatchLimits limits;
        limits.black_search.node_limit = effective_nodes;
        limits.white_search.node_limit = effective_nodes;
        if (time_ms > 0) {
            limits.black_search.time_limit = std::chrono::milliseconds(time_ms);
            limits.white_search.time_limit = std::chrono::milliseconds(time_ms);
        }
        limits.max_plies = max_plies;
        const MatchResult match = run_headless_match(black, white, start, limits);
        illegal_outputs += match.black_illegal_outputs + match.white_illegal_outputs;

        tree_times.insert(tree_times.end(), timed_tree.times_ms.begin(), timed_tree.times_ms.end());
        baseline_times.insert(baseline_times.end(), timed_baseline.times_ms.begin(), timed_baseline.times_ms.end());
        tree_moves += timed_tree.moves;
        tree_blunders += timed_tree.blunders;
        tree_nodes += timed_tree.nodes;
        base_moves += timed_baseline.moves;
        base_blunders += timed_baseline.blunders;
        base_nodes += timed_baseline.nodes;

        std::string who = "draw";
        if (match.outcome.winner) {
            const bool tree_won = (*match.outcome.winner == Color::Black) == tree_black;
            who = tree_won ? "pure_decision_tree" : "alpha_beta_baseline";
            (tree_won ? tree_wins : baseline_wins) += 1;
        } else {
            ++draws;
        }
        std::cout << "game=" << game << " seed=" << game_seed << " tree_color=" << (tree_black ? "black" : "white")
                  << " plies=" << match.accepted_moves.size() << " winner=" << who
                  << " reason=" << static_cast<int>(match.outcome.reason) << "\n";
    }

    const auto rate = [](std::uint64_t part, std::uint64_t total) {
        return total == 0 ? 0.0 : static_cast<double>(part) / static_cast<double>(total);
    };
    // 勝率は引き分けを 0.5 勝として数える
    const double tree_score = (tree_wins + 0.5 * draws) / static_cast<double>(games);
    std::cout << "summary games=" << games << " node_limit=" << effective_nodes << " time_ms=" << time_ms
              << " pure_decision_tree_wins=" << tree_wins << " baseline_wins=" << baseline_wins << " draws=" << draws
              << " tree_score_rate=" << tree_score << " illegal_outputs=" << illegal_outputs
              << " tree_p95_ms=" << percentile95(tree_times) << " baseline_p95_ms=" << percentile95(baseline_times)
              << " tree_blunder_rate=" << rate(tree_blunders, tree_moves)
              << " baseline_blunder_rate=" << rate(base_blunders, base_moves)
              << " tree_nodes_per_move=" << rate(tree_nodes, tree_moves)
              << " baseline_nodes_per_move=" << rate(base_nodes, base_moves) << "\n";
    return illegal_outputs == 0 ? 0 : 1;
}
