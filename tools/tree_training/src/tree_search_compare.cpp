#include "kadoka/tree_training/tree_search_compare.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::tree_training {

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::TerminalPositionStatus;
using kadoka::tree_strategy::ChildStats;

// {
//   責務: [MatchOutcome: 1局の結果を第1側から見た形で表す],
//   処理: [1: 第1側の勝ち・第2側の勝ち・引き分けの3種を固定する]
// }
enum class MatchOutcome : std::uint8_t {
    FirstWin,
    SecondWin,
    Draw,
};

// {
//   責務: [choose_move_by_tree: 木の子辺の統計から、探索方式で1手を選ぶ],
//   処理: [1: 局面の子辺の重みつき統計を読む] [2: 合法手ごとに訪問数・価値の合計・一様な事前確率を作る] [3: 探索方式で子を選ぶ],
//   引数: [model: 統計を持つ木] [position: 現局面] [legal: 合法手の一覧（空でないこと）] [side: 手番側の比較条件],
//   戻り値: [move: 選んだ合法手],
//   副作用: [なし],
//   エラー: [探索方式が添字を返さなければ invalid_argument]
// }
Move choose_move_by_tree(const TreeTrainingBaseModel& model, const Position& position, const std::vector<Move>& legal,
                         const CompareSide& side) {
    const std::vector<EdgeView> views = model.child_views(position.to_sfen(), side.weights);
    const double prior = 1.0 / static_cast<double>(legal.size());

    std::vector<ChildStats> children;
    children.reserve(legal.size());
    for (const Move& move : legal) {
        const std::string usi = kadoka::shogi::move_to_usi(move);
        ChildStats child{};
        child.prior = prior;
        for (const EdgeView& view : views) {
            if (view.move_usi != usi)
                continue;
            child.visits = static_cast<std::uint32_t>(view.visits);
            child.value_sum = view.mean_value * static_cast<double>(view.visits);
            break;
        }
        children.push_back(child);
    }

    const auto index = side.strategy->select_child(children);
    if (!index || *index >= legal.size())
        throw std::invalid_argument("tree strategy returned no valid child");
    return legal[*index];
}

// {
//   責務: [play_match_game: 開始局面から1局を指し切り、第1側の勝敗を返す],
//   処理: [1: 終局なら勝者を見る] [2: 手数上限なら引き分け] [3: 手番側の方式で木から1手選ぶ] [4: 局面を進める],
//   引数: [model: 統計を持つ木] [start: 開始局面] [first_is_black: 第1側が先手か] [first: 第1側] [second: 第2側] [max_plies: 手数上限],
//   戻り値: [outcome: 第1側から見た結果],
//   副作用: [なし],
//   エラー: [choose_move_by_tree と同じ]
// }
MatchOutcome play_match_game(const TreeTrainingBaseModel& model, Position position, bool first_is_black,
                             const CompareSide& first, const CompareSide& second, std::uint32_t max_plies) {
    std::uint32_t plies = 0;
    while (true) {
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            if (!terminal.winner.has_value())
                return MatchOutcome::Draw;
            const bool black_won = *terminal.winner == Color::Black;
            return black_won == first_is_black ? MatchOutcome::FirstWin : MatchOutcome::SecondWin;
        }
        if (plies >= max_plies)
            return MatchOutcome::Draw;

        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        if (legal.empty())
            return MatchOutcome::Draw;

        const bool black_to_move = position.side_to_move() == Color::Black;
        const bool first_to_move = black_to_move == first_is_black;
        const CompareSide& mover = first_to_move ? first : second;
        const Move chosen = choose_move_by_tree(model, position, legal, mover);
        position = position.after_move(chosen);
        ++plies;
    }
}

// {
//   責務: [random_opening: seed の乱数から、無作為手で開始局面を作る],
//   処理: [1: 平手から指定手数まで一様な合法手を選ぶ] [2: 終局したら途中で止める],
//   引数: [random: 乱数生成器] [plies: 無作為手数],
//   戻り値: [position: 開始局面],
//   副作用: [乱数生成器の状態が進む],
//   エラー: [なし]
// }
Position random_opening(std::mt19937_64& random, std::uint32_t plies) {
    Position position = Position::startpos();
    for (std::uint32_t index = 0; index < plies; ++index) {
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing)
            break;
        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        if (legal.empty())
            break;
        position = position.after_move(legal[static_cast<std::size_t>(random() % legal.size())]);
    }
    return position;
}

// {
//   責務: [format_rate: 得点率を JSON の数値文字列（小数6桁）にする],
//   処理: [1: 小数6桁で書式化する],
//   引数: [value: 得点率],
//   戻り値: [text: 数値の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_rate(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.6f", value);
    return std::string(buffer);
}

} // namespace

double ComparisonResult::first_score_rate() const noexcept {
    if (games == 0)
        return 0.0;
    return (static_cast<double>(first_wins) + 0.5 * static_cast<double>(draws)) / static_cast<double>(games);
}

ComparisonResult compare_tree_sides(const TreeTrainingBaseModel& model, const CompareSide& first,
                                    const CompareSide& second, const ComparePlan& plan) {
    if (plan.max_plies == 0)
        throw std::invalid_argument("max_plies must be positive");
    if (first.strategy == nullptr || second.strategy == nullptr)
        throw std::invalid_argument("compare side needs a strategy");
    if (!is_valid_identifier(first.name) || !is_valid_identifier(second.name))
        throw std::invalid_argument("compare side name must be an identifier");

    ComparisonResult result;
    result.first_name = first.name;
    result.second_name = second.name;

    std::mt19937_64 random(plan.seed);
    for (std::uint32_t pair = 0; pair < plan.pairs; ++pair) {
        const Position start = random_opening(random, plan.opening_plies);
        // 同じ開始局面で先後を入れ替えて2局指す。
        for (const bool first_is_black : {true, false}) {
            const MatchOutcome outcome = play_match_game(model, start, first_is_black, first, second, plan.max_plies);
            ++result.games;
            if (outcome == MatchOutcome::FirstWin)
                ++result.first_wins;
            else if (outcome == MatchOutcome::SecondWin)
                ++result.second_wins;
            else
                ++result.draws;
        }
    }
    return result;
}

std::string comparison_to_json(const ComparisonResult& result, const ComparePlan& plan) {
    return "{\n"
           "  \"format\": \"kadoka.tree_comparison\",\n"
           "  \"version\": 1,\n"
           "  \"first\": \"" +
           result.first_name +
           "\",\n"
           "  \"second\": \"" +
           result.second_name +
           "\",\n"
           "  \"seed\": " +
           std::to_string(plan.seed) +
           ",\n"
           "  \"pairs\": " +
           std::to_string(plan.pairs) +
           ",\n"
           "  \"max_plies\": " +
           std::to_string(plan.max_plies) +
           ",\n"
           "  \"opening_plies\": " +
           std::to_string(plan.opening_plies) +
           ",\n"
           "  \"games\": " +
           std::to_string(result.games) +
           ",\n"
           "  \"first_wins\": " +
           std::to_string(result.first_wins) +
           ",\n"
           "  \"second_wins\": " +
           std::to_string(result.second_wins) +
           ",\n"
           "  \"draws\": " +
           std::to_string(result.draws) +
           ",\n"
           "  \"first_score_rate\": " +
           format_rate(result.first_score_rate()) +
           "\n"
           "}\n";
}

} // namespace kadoka::tree_training
