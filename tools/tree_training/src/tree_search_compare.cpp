#include "kadoka/tree_training/tree_search_compare.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::tree_training {

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::TerminalPositionStatus;
using kadoka::tree_strategy::backup;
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
//   責務: [MatchResult: 1局の結果（第1側から見た勝敗・終局理由・手数）を保持する],
//   フィールド: [outcome: 勝敗] [reason: 終局理由] [plies: 指した手数]
// }
struct MatchResult {
    MatchOutcome outcome{MatchOutcome::Draw};
    GameEndReason reason{GameEndReason::PlyLimit};
    std::uint32_t plies{0};
    std::uint32_t max_position_count{0};
    std::uint32_t distinct_positions{0};
};

// {
//   責務: [leaf_value: 葉局面の価値を、根の手番側の視点で返す（終局は確定結果、未終局は木の経験価値）],
//   処理: [1: 終局なら勝者から +1・-1・0 を返す] [2: 未終局なら子辺の訪問重みつき平均を取る] [3: 葉の手番は相手なので符号を反転する] [4: 訪問が無ければ0を返す（未知の局面）],
//   引数: [model: 葉の経験価値を持つ木] [leaf: 葉局面] [weights: データ源の重み] [root: 根の手番側の色],
//   戻り値: [value: 根の手番側の視点の価値（-1以上1以下）],
//   副作用: [なし],
//   エラー: [重みが不正なら invalid_argument]
//   補足: [未知の葉を0とするのは仮の値（Issue #197）。learned value は未実装]
// }
double leaf_value(const TreeTrainingBaseModel& model, const Position& leaf, const SourceWeights& weights, Color root) {
    const auto terminal = kadoka::shogi::adjudicate_terminal_position(leaf);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        if (!terminal.winner.has_value())
            return 0.0;
        return *terminal.winner == root ? 1.0 : -1.0;
    }
    const std::vector<EdgeView> views = model.child_views(leaf.to_sfen(), weights);
    double total = 0.0;
    double weighted = 0.0;
    for (const EdgeView& view : views) {
        total += static_cast<double>(view.visits);
        weighted += static_cast<double>(view.visits) * view.mean_value;
    }
    if (total <= 0.0)
        return 0.0;
    // 葉の手番は根の相手なので、葉の手番側の平均を反転する。
    return -(weighted / total);
}

// {
//   責務: [choose_move_by_tree: 手番側の木から、再探索で1手を選ぶ（選択・葉の評価・backup を simulations 回行い、訪問の多い手を選ぶ）],
//   処理: [1: 局面の子辺の重みつき統計を読み、合法手ごとの初期統計を作る] [2: simulations が0なら、初期統計で探索方式が選ぶ子を返す] [3: 各回、探索方式で子を選び、葉の価値を求めて backup する] [4: 訪問の多い子を返す（同点は添字が小さい方）],
//   引数: [model: 手番側の木] [position: 現局面] [legal: 合法手の一覧（空でないこと）] [side: 手番側の比較条件] [simulations: 再探索の回数],
//   戻り値: [move: 選んだ合法手],
//   副作用: [なし（木は変えない。探索の統計は一時的な配列にだけ作る）],
//   エラー: [探索方式が添字を返さなければ invalid_argument]
// }
Move choose_move_by_tree(const TreeTrainingBaseModel& model, const Position& position, const std::vector<Move>& legal,
                         const CompareSide& side, std::uint32_t simulations) {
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

    if (simulations == 0) {
        const auto index = side.strategy->select_child(children);
        if (!index || *index >= legal.size())
            throw std::invalid_argument("tree strategy returned no valid child");
        return legal[*index];
    }

    // 再探索: 選択 → 葉の評価 → backup を、根の手番側の視点で積む。
    const Color root = position.side_to_move();
    for (std::uint32_t simulation = 0; simulation < simulations; ++simulation) {
        const auto index = side.strategy->select_child(children);
        if (!index || *index >= legal.size())
            throw std::invalid_argument("tree strategy returned no valid child");
        const Position leaf = position.after_move(legal[*index]);
        backup(children[*index], leaf_value(model, leaf, side.weights, root));
    }

    // 最終の選択は訪問の多い子（同点は添字が小さい方）。方式によらず同じ規則にする。
    std::size_t best = 0;
    for (std::size_t index = 1; index < children.size(); ++index) {
        if (children[index].visits > children[best].visits)
            best = index;
    }
    return legal[best];
}

// {
//   責務: [play_match_game: 開始局面から1局を指し切り、第1側の勝敗と終局理由を返す],
//   処理: [1: 終局なら勝者を見る] [2: 手数上限なら引き分け] [3: 手番側の木と方式で1手選ぶ] [4: 局面を進める],
//   引数: [first_model: 第1側の木] [second_model: 第2側の木] [start: 開始局面] [first_is_black: 第1側が先手か] [first: 第1側] [second: 第2側] [plan: 比較条件],
//   戻り値: [result: 第1側から見た結果・終局理由・手数],
//   副作用: [なし],
//   エラー: [choose_move_by_tree と同じ]
// }
MatchResult play_match_game(const TreeTrainingBaseModel& first_model, const TreeTrainingBaseModel& second_model,
                            Position position, bool first_is_black, const CompareSide& first, const CompareSide& second,
                            const ComparePlan& plan) {
    std::uint32_t plies = 0;
    // 履歴は千日手の裁定（Core の adjudicate_repetition）と、同一局面の出現回数の記録に使う。
    std::vector<Position> history;
    history.push_back(position);
    std::unordered_map<std::string, std::uint32_t> counts;
    std::uint32_t max_count = 0;
    const auto position_key = [](const Position& value) {
        std::string sfen = value.to_sfen();
        // 末尾の手数を除いた文字列を、同一局面の鍵にする。
        const std::size_t cut = sfen.find_last_of(' ');
        return cut == std::string::npos ? sfen : sfen.substr(0, cut);
    };
    max_count = ++counts[position_key(position)];
    const auto finish = [&](MatchOutcome outcome, GameEndReason reason) {
        return MatchResult{outcome, reason, plies, max_count, static_cast<std::uint32_t>(counts.size())};
    };
    while (true) {
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            if (!terminal.winner.has_value())
                return finish(MatchOutcome::Draw, GameEndReason::TerminalDraw);
            const bool black_won = *terminal.winner == Color::Black;
            const GameEndReason reason = terminal.status == TerminalPositionStatus::Checkmate
                                             ? GameEndReason::Checkmate
                                             : GameEndReason::NoLegalMovesWin;
            return finish(black_won == first_is_black ? MatchOutcome::FirstWin : MatchOutcome::SecondWin, reason);
        }
        if (plies >= plan.max_plies)
            return finish(MatchOutcome::Draw, GameEndReason::PlyLimit);

        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        if (legal.empty())
            return finish(MatchOutcome::Draw, GameEndReason::NoLegalMovesUnadjudicated);

        const bool black_to_move = position.side_to_move() == Color::Black;
        const bool first_to_move = black_to_move == first_is_black;
        const TreeTrainingBaseModel& mover_model = first_to_move ? first_model : second_model;
        const CompareSide& mover = first_to_move ? first : second;
        const Move chosen = choose_move_by_tree(mover_model, position, legal, mover, plan.simulations);
        position = position.after_move(chosen);
        ++plies;
        history.push_back(position);
        max_count = std::max(max_count, ++counts[position_key(position)]);
        if (plan.adjudicate_repetition) {
            const auto repetition = kadoka::shogi::adjudicate_repetition(history);
            if (repetition.status == kadoka::shogi::RepetitionStatus::Draw)
                return finish(MatchOutcome::Draw, GameEndReason::Repetition);
            if (repetition.status == kadoka::shogi::RepetitionStatus::BlackLosesPerpetualCheck ||
                repetition.status == kadoka::shogi::RepetitionStatus::WhiteLosesPerpetualCheck) {
                const bool black_loses = repetition.status == kadoka::shogi::RepetitionStatus::BlackLosesPerpetualCheck;
                // 黒が負けるなら白の勝ち。第1側が黒かどうかで第1側の勝敗に直す。
                const bool first_wins = black_loses != first_is_black;
                return finish(first_wins ? MatchOutcome::FirstWin : MatchOutcome::SecondWin,
                              GameEndReason::PerpetualCheckLoss);
            }
        }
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

const char* game_end_reason_name(GameEndReason reason) noexcept {
    switch (reason) {
    case GameEndReason::Checkmate:
        return "checkmate";
    case GameEndReason::NoLegalMovesWin:
        return "no_legal_moves_win";
    case GameEndReason::TerminalDraw:
        return "terminal_draw";
    case GameEndReason::PlyLimit:
        return "ply_limit";
    case GameEndReason::NoLegalMovesUnadjudicated:
        return "no_legal_moves_unadjudicated";
    case GameEndReason::Repetition:
        return "repetition";
    case GameEndReason::PerpetualCheckLoss:
        return "perpetual_check_loss";
    }
    return "unknown";
}

TreeSelfPlayResult generate_tree_self_play_games(const TreeTrainingBaseModel& model, const CompareSide& side,
                                                 const TreeSelfPlayConfig& config) {
    if (config.games == 0 || config.max_plies == 0)
        throw std::invalid_argument("tree self-play needs positive games and max_plies");
    if (side.strategy == nullptr)
        throw std::invalid_argument("tree self-play needs a strategy");
    if (!is_valid_identifier(config.dataset_id) || !is_valid_identifier(config.game_id_prefix))
        throw std::invalid_argument("dataset_id and game_id_prefix must be identifiers");

    TreeSelfPlayResult out;
    std::mt19937_64 random(config.seed);
    for (std::uint32_t index = 0; index < config.games; ++index) {
        if (config.stop != nullptr && config.stop->load())
            break;
        GameRecord game;
        game.dataset_id = config.dataset_id;
        game.game_id = config.game_id_prefix + "-" + std::to_string(index);
        game.source = DataSource::Self;
        game.result = GameResult::Draw;
        GameEndReason reason = GameEndReason::PlyLimit;

        Position position = Position::startpos();
        std::vector<Position> history{position};
        while (true) {
            const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
            if (terminal.status != TerminalPositionStatus::Ongoing) {
                if (terminal.winner.has_value()) {
                    game.result = *terminal.winner == Color::Black ? GameResult::BlackWin : GameResult::WhiteWin;
                    reason = terminal.status == TerminalPositionStatus::Checkmate ? GameEndReason::Checkmate
                                                                                  : GameEndReason::NoLegalMovesWin;
                } else {
                    reason = GameEndReason::TerminalDraw;
                }
                break;
            }
            if (game.moves_usi.size() >= config.max_plies) {
                reason = GameEndReason::PlyLimit;
                break;
            }
            const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
            if (legal.empty()) {
                reason = GameEndReason::NoLegalMovesUnadjudicated;
                break;
            }
            // 開始の数手は無作為（棋譜の多様化）、以降は木の再探索で選ぶ。
            const Move chosen = game.moves_usi.size() < config.opening_plies
                                    ? legal[static_cast<std::size_t>(random() % legal.size())]
                                    : choose_move_by_tree(model, position, legal, side, config.simulations);
            game.moves_usi.push_back(kadoka::shogi::move_to_usi(chosen));
            position = position.after_move(chosen);
            history.push_back(position);
            if (config.adjudicate_repetition) {
                const auto repetition = kadoka::shogi::adjudicate_repetition(history);
                if (repetition.status == kadoka::shogi::RepetitionStatus::Draw) {
                    reason = GameEndReason::Repetition;
                    break;
                }
                if (repetition.status == kadoka::shogi::RepetitionStatus::BlackLosesPerpetualCheck) {
                    game.result = GameResult::WhiteWin;
                    reason = GameEndReason::PerpetualCheckLoss;
                    break;
                }
                if (repetition.status == kadoka::shogi::RepetitionStatus::WhiteLosesPerpetualCheck) {
                    game.result = GameResult::BlackWin;
                    reason = GameEndReason::PerpetualCheckLoss;
                    break;
                }
            }
        }
        out.games.push_back(std::move(game));
        out.reasons.push_back(reason);
    }
    return out;
}

double ComparisonResult::first_score_rate() const noexcept {
    if (games == 0)
        return 0.0;
    return (static_cast<double>(first_wins) + 0.5 * static_cast<double>(draws)) / static_cast<double>(games);
}

ComparisonResult compare_tree_models(const TreeTrainingBaseModel& first_model, const CompareSide& first,
                                     const TreeTrainingBaseModel& second_model, const CompareSide& second,
                                     const ComparePlan& plan) {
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
            const MatchResult match =
                play_match_game(first_model, second_model, start, first_is_black, first, second, plan);
            ++result.games;
            if (match.outcome == MatchOutcome::FirstWin)
                ++result.first_wins;
            else if (match.outcome == MatchOutcome::SecondWin)
                ++result.second_wins;
            else
                ++result.draws;
            result.records.push_back({static_cast<std::uint8_t>(match.outcome), match.reason, match.plies,
                                      first_is_black, match.max_position_count, match.distinct_positions,
                                      start.to_sfen()});
        }
    }
    return result;
}

ComparisonResult compare_tree_sides(const TreeTrainingBaseModel& model, const CompareSide& first,
                                    const CompareSide& second, const ComparePlan& plan) {
    return compare_tree_models(model, first, model, second, plan);
}

std::string comparison_to_json(const ComparisonResult& result, const ComparePlan& plan) {
    return "{\n"
           "  \"format\": \"kadoka.tree_comparison\",\n"
           "  \"version\": 2,\n"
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
           "  \"simulations\": " +
           std::to_string(plan.simulations) +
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
