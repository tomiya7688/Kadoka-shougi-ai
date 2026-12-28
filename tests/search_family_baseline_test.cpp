// {
//   責務: [MCTS・Expectimax・Beam の値を小さいゲームで検証し、将棋で4方式の baseline を出力する],
//   依存: [kadoka_shogi_search_family]
// }

#include "kadoka/movegen.hpp"
#include "kadoka/search_family/alpha_beta_searcher.hpp"
#include "kadoka/search_family/beam_searcher.hpp"
#include "kadoka/search_family/expectimax_searcher.hpp"
#include "kadoka/search_family/mcts_searcher.hpp"
#include "kadoka/search_family/shogi_game_model.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::search_family;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_strategy::UctStrategy;

// {
//   責務: [require: 条件が偽なら失敗理由を例外にする],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [TreeState: 表で定義した小さいゲームの状態（node の番号）],
//   フィールド: [node: 表の添字]
// }
struct TreeState {
    int node = 0;
};

// {
//   責務: [TreeEntry: 表の1点を保持する],
//   フィールド: [children: 指し手の行き先] [chance: chance node の確率（children と同じ数。意思決定 node は空）]
//   [value: 手番側の値（葉は終局の値、途中は静的評価）]
// }
struct TreeEntry {
    std::vector<int> children;
    std::vector<double> chance;
    double value = 0.0;
};

// {
//   責務: [TableGame: 表から作るゲーム。手番は常に同じ（1人ゲーム）または node の深さで交代する],
//   フィールド: [table_: 点の一覧] [player_: 点ごとの手番] [single_: 1人ゲームか]
// }
class TableGame final : public GameModel<TreeState, int> {
  public:
    // {
    //   責務: [TableGame: 表と手番を指定して作る],
    //   引数: [table: 点の一覧] [player: 点ごとの手番] [single: 1人ゲームか],
    //   戻り値: [game: 作ったゲーム]
    // }
    TableGame(std::vector<TreeEntry> table, std::vector<int> player, bool single)
        : table_(std::move(table)), player_(std::move(player)), single_(single) {}

    // {
    //   責務: [legal_actions: 子の番号（0始まり）を返す],
    //   引数: [state: 状態],
    //   戻り値: [actions: 指し手]
    // }
    std::vector<int> legal_actions(const TreeState& state) const override {
        std::vector<int> actions;
        for (std::size_t i = 0; i < entry(state).children.size(); ++i)
            actions.push_back(static_cast<int>(i));
        return actions;
    }

    // {
    //   責務: [apply: 指し手の行き先を返す],
    //   引数: [state: 状態] [action: 指し手],
    //   戻り値: [next: 次の状態]
    // }
    TreeState apply(const TreeState& state, const int& action) const override {
        return TreeState{entry(state).children.at(static_cast<std::size_t>(action))};
    }

    // {
    //   責務: [to_move: 表の手番を返す],
    //   引数: [state: 状態],
    //   戻り値: [player: 手番]
    // }
    int to_move(const TreeState& state) const override {
        return player_.at(static_cast<std::size_t>(state.node));
    }

    // {
    //   責務: [terminal_value: 子の無い点の値を返す],
    //   引数: [state: 状態],
    //   戻り値: [value: 葉の値。葉でなければ空]
    // }
    std::optional<double> terminal_value(const TreeState& state) const override {
        if (entry(state).children.empty())
            return entry(state).value;
        return std::nullopt;
    }

    // {
    //   責務: [evaluate: 表の値を静的評価として返す],
    //   引数: [state: 状態],
    //   戻り値: [value: 値]
    // }
    double evaluate(const TreeState& state) const override {
        return entry(state).value;
    }

    // {
    //   責務: [chance_outcomes: 確率を持つ点の結果を返す],
    //   引数: [state: 状態],
    //   戻り値: [outcomes: 結果の一覧]
    // }
    std::vector<ChanceOutcome<TreeState>> chance_outcomes(const TreeState& state) const override {
        std::vector<ChanceOutcome<TreeState>> outcomes;
        for (std::size_t i = 0; i < entry(state).chance.size(); ++i)
            outcomes.push_back({entry(state).chance[i], TreeState{entry(state).children[i]}});
        return outcomes;
    }

    // {
    //   責務: [single_agent: 1人ゲームかを返す],
    //   戻り値: [single: 指定した値]
    // }
    bool single_agent() const override {
        return single_;
    }

  private:
    // {
    //   責務: [entry: 状態の表の点を返す],
    //   引数: [state: 状態],
    //   戻り値: [entry: 点]
    // }
    const TreeEntry& entry(const TreeState& state) const {
        return table_.at(static_cast<std::size_t>(state.node));
    }

    std::vector<TreeEntry> table_;
    std::vector<int> player_;
    bool single_;
};

// {
//   責務: [settings_for: 方式・深さ・ノード上限から共通設定を作る],
//   引数: [family: 方式] [depth: 最大の深さ] [nodes: ノード上限],
//   戻り値: [settings: 共通設定]
// }
SearchSettings settings_for(SearchFamily family, int depth, std::int64_t nodes) {
    SearchSettings settings;
    settings.family = family;
    settings.max_depth = depth;
    settings.budget.node_limit = nodes;
    return settings;
}

// {
//   責務: [test_expectimax_uses_expected_value: 期待値の高い手を選び、上限と不正な確率を扱うことを確かめる],
//   処理: [1: 確実な2と、0.5で5・0.5で1（期待値3）を比べる] [2: ノード上限を確かめる] [3: 合計が1でない確率を拒否する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [不一致なら runtime_error]
// }
void test_expectimax_uses_expected_value() {
    std::vector<TreeEntry> table{
        {{1, 2}, {}, 0.0}, {{}, {}, 2.0}, {{3, 4}, {0.5, 0.5}, 0.0}, {{}, {}, 5.0}, {{}, {}, 1.0}};
    const std::vector<int> player(table.size(), 0);
    const TableGame game(table, player, true);
    const ExpectimaxSearcher<TreeState, int> searcher(game);
    const auto report = searcher.search({}, settings_for(SearchFamily::Expectimax, 1, 100));
    require(report.best_action == 1 && report.score == 3.0, "expectimax must pick the chance branch");
    require(report.stop_reason == StopReason::Completed && report.completion_ratio == 1.0, "must complete");
    require(!report.confidence.has_value() && report.nodes == 4, "nodes counts moves and chance outcomes");

    const auto limited = searcher.search({}, settings_for(SearchFamily::Expectimax, 1, 2));
    require(limited.stop_reason == StopReason::NodeLimit && limited.depth_reached == 0, "node limit must stop");
    require(limited.nodes == 2 && limited.completion_ratio == 0.0, "node limit must not be exceeded");

    table[2].chance = {0.5, 0.4};
    const TableGame broken(table, player, true);
    bool thrown = false;
    try {
        static_cast<void>(
            ExpectimaxSearcher<TreeState, int>(broken).search({}, settings_for(SearchFamily::Expectimax, 1, 100)));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "probabilities not summing to 1 must be rejected");
}

// {
//   責務: [test_beam_width_controls_single_agent_search: 幅1は目先の得に固定され、幅2は深い得を見つけることを確かめる],
//   処理: [1: 1手目の評価は左が高いが、2手目の値は右が高いゲームを探索する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [不一致なら runtime_error]
// }
void test_beam_width_controls_single_agent_search() {
    const TableGame game({{{1, 2}, {}, 0.0}, {{3}, {}, 5.0}, {{4}, {}, 1.0}, {{}, {}, 6.0}, {{}, {}, 9.0}},
                         std::vector<int>(5, 0), true);
    const auto settings = settings_for(SearchFamily::BeamBestFirst, 2, 100);
    const auto narrow = BeamSearcher<TreeState, int>(game, 1).search({}, settings);
    const auto wide = BeamSearcher<TreeState, int>(game, 2).search({}, settings);
    require(narrow.best_action == 0 && narrow.score == 6.0, "width 1 must keep only the left line");
    require(wide.best_action == 1 && wide.score == 9.0, "width 2 must find the right line");
}

// {
//   責務: [test_two_player_families_respect_opponent: 相手の最善の応手を考えた手を MCTS と Beam が選ぶことを確かめる],
//   処理: [1: 左は相手が-5を選べる、右は相手がどう指しても+1のゲームを探索する] [2: UCT と PUCT と Beam を確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [不一致なら runtime_error]
// }
void test_two_player_families_respect_opponent() {
    // 葉の値は、葉の手番（先手）の視点。node 1・2 は後手番。
    const TableGame game({{{1, 2}, {}, 0.0},
                          {{3, 4}, {}, 0.0},
                          {{5, 6}, {}, 0.0},
                          {{}, {}, 9.0},
                          {{}, {}, -5.0},
                          {{}, {}, 1.0},
                          {{}, {}, 2.0}},
                         {0, 1, 1, 0, 0, 0, 0}, false);
    const auto beam =
        BeamSearcher<TreeState, int>(game, 2).search({}, settings_for(SearchFamily::BeamBestFirst, 2, 100));
    require(beam.best_action == 1 && beam.score == 1.0, "beam must assume the best reply");

    const UctStrategy uct(std::sqrt(2.0));
    const PuctStrategy puct(std::sqrt(2.0));
    const auto settings = settings_for(SearchFamily::Mcts, 2, 2000);
    const auto by_uct = MctsSearcher<TreeState, int>(game, uct, 5.0).search({}, settings);
    const auto by_puct = MctsSearcher<TreeState, int>(game, puct, 5.0).search({}, settings);
    require(by_uct.best_action == 1, "uct must avoid the refuted move");
    require(by_puct.best_action == 1, "puct must avoid the refuted move");
    require(by_uct.stop_reason == StopReason::NodeLimit && by_uct.completion_ratio == 1.0, "mcts uses its budget");
    require(by_uct.nodes == 2000 && by_uct.depth_reached == 2 && !by_uct.confidence.has_value(), "mcts report");
}

// {
//   責務: [report_line: baseline の1行を出力する],
//   引数: [position: 局面名] [name: 方式名] [report: 結果],
//   戻り値: [],
//   副作用: [標準出力へ書く]
// }
void report_line(const std::string& position, const std::string& name, const SearchReport<Move>& report) {
    std::cout << position << ' ' << name << " move="
              << (report.best_action ? kadoka::shogi::move_to_usi(*report.best_action) : std::string("none"))
              << " score=" << report.score << " depth=" << report.depth_reached << " nodes=" << report.nodes
              << " stop=" << static_cast<int>(report.stop_reason) << '\n';
}

// {
//   責務: [baseline_shogi: 同じ局面・深さ2・ノード上限5000で4方式の結果を出し、合法性と再現性を確かめる],
//   処理: [1: 初期局面と飛車がただで取れる局面を探索する] [2: 2回の結果が一致することを確かめる] [3: 詰みの局面は NoAction を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [標準出力へ書く],
//   エラー: [不一致なら runtime_error]
// }
void baseline_shogi() {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const ShogiGameModel model(evaluator);
    const UctStrategy uct(std::sqrt(2.0));
    const AlphaBetaSearcher alpha_beta(evaluator);
    const ExpectimaxSearcher<Position, Move> expectimax(model);
    const BeamSearcher<Position, Move> beam(model, 8);
    const MctsSearcher<Position, Move> mcts(model, uct, 1000.0);
    const std::vector<const Searcher<Position, Move>*> searchers{&alpha_beta, &mcts, &expectimax, &beam};

    const std::vector<std::pair<std::string, Position>> positions{
        {"startpos", Position::startpos()}, {"free_rook", Position::from_sfen("4k4/9/9/9/4r4/4R4/9/9/K8 b - 1")}};
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    for (const auto* searcher : searchers) {
        const auto settings = settings_for(searcher->family(), 2, 5000);
        for (const auto& [label, position] : positions) {
            const auto first = searcher->search(position, settings);
            const auto second = searcher->search(position, settings);
            require(first.best_action.has_value(), "must pick a move");
            bool legal = false;
            for (const auto& move : kadoka::shogi::generate_legal_moves(position))
                legal = legal || kadoka::shogi::move_to_usi(move) == kadoka::shogi::move_to_usi(*first.best_action);
            require(legal, "move must be legal");
            require(kadoka::shogi::move_to_usi(*first.best_action) == kadoka::shogi::move_to_usi(*second.best_action),
                    "same settings must give the same move");
            require(first.score == second.score && first.nodes == second.nodes, "must be deterministic");
            require(first.nodes <= 5000, "node limit must be respected");
            report_line(label, searcher->name(), first);
        }
        require(searcher->search(mated, settings).stop_reason == StopReason::NoAction, "mate must be NoAction");
    }
}

} // namespace

int main() {
    try {
        test_expectimax_uses_expected_value();
        test_beam_width_controls_single_agent_search();
        test_two_player_families_respect_opponent();
        baseline_shogi();
    } catch (const std::exception& error) {
        std::cerr << "search_family_baseline_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
