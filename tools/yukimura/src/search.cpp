#include "kadoka/yukimura/search.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace kadoka::yukimura {

namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 探索の無限大。詰みの点より大きくする。
constexpr int kInfinity = alpha_beta::kMateScore + 1;
// この絶対値を超える評価は詰みの点（置換表で手数を補正する）。
constexpr int kMateThreshold = alpha_beta::kMateScore - 10000;
// 静止探索の手数の上限。仮値 #305。
constexpr int kQuiescencePly = 8;
// aspiration の窓の半幅。仮値 #305。
constexpr int kAspirationWindow = 200;
// 置換表の件数の上限（超えたら新しい局面を足さない）。仮値 #305。
constexpr std::size_t kTableLimit = std::size_t{1} << 18;
// killer と history を持つ手数の上限。
constexpr int kMaxPly = 128;

// {
//   責務: [Bound: 置換表の評価値の種類（正確・下限・上限）]
// }
enum class Bound : std::uint8_t { exact, lower, upper };

// {
//   責務: [Entry: 置換表の1件],
//   フィールド: [depth: 探索した残り深さ] [score: 詰みは局面からの手数に直した評価値] [bound: 評価値の種類] [move: 最善手]
// }
struct Entry {
    int depth = 0;
    int score = 0;
    Bound bound = Bound::exact;
    std::optional<Move> move{};
};

// {
//   責務: [Aborted: 取消・締切・ノード上限で探索を打ち切る時の内部の例外],
//   フィールド: [reason: 打ち切りの理由]
// }
struct Aborted {
    StopReason reason;
};

// {
//   責務: [same_move: 2つの指し手が同じかを返す],
//   引数: [a: 指し手] [b: 指し手],
//   戻り値: [same: 同じなら true]
// }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [piece_value: 手の順序付けに使う駒の価値（評価には使わない）],
//   引数: [type: 駒種],
//   戻り値: [value: 価値]
// }
int piece_value(PieceType type) {
    constexpr std::array<int, 15> values{0, 1, 3, 4, 5, 6, 8, 10, 100, 6, 6, 6, 6, 12, 14};
    return values[static_cast<std::size_t>(type)];
}

// {
//   責務: [mix: 64bit の値を撹拌する（splitmix64）],
//   引数: [value: 値],
//   戻り値: [mixed: 撹拌した値]
// }
std::uint64_t mix(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

// {
//   責務: [Searcher: 1回の探索の状態（置換表・順序付けの表・経路の局面）を持ち、PVS を行う]
// }
class Searcher {
  public:
    // {
    //   責務: [Searcher: 重みと設定を参照して開始時刻を記録する],
    //   引数: [network: 重み] [config: 探索の設定],
    //   戻り値: [searcher: 作った探索状態]
    // }
    Searcher(const Network& network, const SearchConfig& config)
        : network_(network), config_(config), start_(std::chrono::steady_clock::now()), path_(config.history) {
        for (const Position& position : path_)
            keys_.push_back(position_key(position));
        // 対局の履歴に同じ局面の重複がある時は千日手に届くので、置換表の値での打ち切りをやめる。
        std::vector<std::uint64_t> sorted = keys_;
        std::sort(sorted.begin(), sorted.end());
        table_cutoff_ = std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end();
    }

    // {
    //   責務: [run: 反復深化を行い結果を返す],
    //   引数: [root: 探索する局面],
    //   戻り値: [result: 完了した最大の深さの結果]
    // }
    ChoiceResult run(const Position& root) {
        ChoiceResult result;
        std::vector<Move> moves = shogi::generate_legal_moves(root);
        if (moves.empty()) {
            result.score = -alpha_beta::kMateScore;
            result.stop_reason = StopReason::no_legal_move;
            return result;
        }
        order(root, moves, std::nullopt, 0);
        result.best_move = moves.front();

        Accumulator accumulator;
        refresh_accumulator(network_, root, accumulator);
        push(root);
        try {
            for (int depth = 1; depth <= config_.max_depth; ++depth) {
                check_stop();
                if (depth > 1 && config_.soft_time_ms && elapsed_ms() >= *config_.soft_time_ms) {
                    result.stop_reason = StopReason::soft_budget;
                    break;
                }
                int alpha = -kInfinity;
                int beta = kInfinity;
                if (config_.features.aspiration && depth > 1) {
                    alpha = result.score - kAspirationWindow;
                    beta = result.score + kAspirationWindow;
                }
                int score = negamax(root, accumulator, depth, alpha, beta, 0);
                if (score <= alpha || score >= beta)
                    score = negamax(root, accumulator, depth, -kInfinity, kInfinity, 0);
                result.score = score;
                result.best_move = root_move_;
                result.depth_reached = depth;
            }
        } catch (const Aborted& aborted) {
            result.stop_reason = aborted.reason;
        }
        result.nodes = nodes_;
        return result;
    }

  private:
    // {
    //   責務: [elapsed_ms: 開始からの経過時間（ミリ秒）を返す],
    //   戻り値: [ms: 経過時間]
    // }
    [[nodiscard]] std::int64_t elapsed_ms() const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_).count();
    }

    // {
    //   責務: [check_stop: 取消と締切を調べ、必要なら打ち切る],
    //   エラー: [打ち切る時は Aborted]
    // }
    void check_stop() const {
        if (config_.cancel != nullptr && config_.cancel->load())
            throw Aborted{StopReason::cancelled};
        if (config_.hard_time_ms && elapsed_ms() >= *config_.hard_time_ms)
            throw Aborted{StopReason::hard_deadline};
    }

    // {
    //   責務: [count_node: 停止条件を調べてノード数を増やす],
    //   エラー: [打ち切る時は Aborted]
    // }
    void count_node() {
        check_stop();
        if (nodes_ >= static_cast<std::uint64_t>(config_.node_limit))
            throw Aborted{StopReason::node_limit};
        ++nodes_;
    }

    // {
    //   責務: [push: 経路に局面を足す],
    //   引数: [position: 局面],
    //   副作用: [path_ と keys_ が増える]
    // }
    void push(const Position& position) {
        path_.push_back(position);
        keys_.push_back(position_key(position));
    }

    // {
    //   責務: [pop: 経路の末尾を外す],
    //   副作用: [path_ と keys_ が減る]
    // }
    void pop() {
        path_.pop_back();
        keys_.pop_back();
    }

    // {
    //   責務: [repetition_score: 経路の末尾が千日手なら手番側の視点の値を返す],
    //   戻り値: [score: 千日手なら値（引き分け0、連続王手の側は負け）。千日手でなければ空]
    // }
    [[nodiscard]] std::optional<int> repetition_score(const Position& position) const {
        if (std::count(keys_.begin(), keys_.end(), keys_.back()) < 4)
            return std::nullopt;
        const auto status = shogi::adjudicate_repetition(path_).status;
        if (status == shogi::RepetitionStatus::None)
            return std::nullopt;
        if (status == shogi::RepetitionStatus::Draw)
            return 0;
        const Color loser = status == shogi::RepetitionStatus::BlackLosesPerpetualCheck ? Color::Black : Color::White;
        return position.side_to_move() == loser ? -alpha_beta::kMateScore : alpha_beta::kMateScore;
    }

    // {
    //   責務: [history_index: history 表の添字（移動元または打つ駒種 × 移動先）を求める],
    //   引数: [move: 指し手],
    //   戻り値: [index: 添字]
    // }
    static std::size_t history_index(const Move& move) {
        const auto square = [](Square s) { return (s.file - 1) * 9 + (s.rank - 1); };
        const int from = move.is_drop() ? 81 + static_cast<int>(move.drop_piece) : square(*move.from);
        return static_cast<std::size_t>(from * 81 + square(move.to));
    }

    // {
    //   責務: [order: 置換表の手・駒を取る手・成る手・killer・history の順に並べる],
    //   引数: [position: 局面] [moves: 並べ替える手] [first: 置換表の手] [ply: 根からの手数],
    //   副作用: [moves を並べ替える]
    // }
    void order(const Position& position, std::vector<Move>& moves, const std::optional<Move>& first, int ply) const {
        std::vector<std::pair<std::int64_t, Move>> scored;
        scored.reserve(moves.size());
        for (const Move& move : moves) {
            std::int64_t score = 0;
            const auto& victim = position.at(move.to);
            if (first && same_move(*first, move)) {
                score = std::int64_t{1} << 40;
            } else if (!victim.empty()) {
                const PieceType attacker = position.at(*move.from).type;
                score = (std::int64_t{1} << 30) + piece_value(victim.type) * 128 - piece_value(attacker);
            } else if (move.promote) {
                score = std::int64_t{1} << 29;
            } else if (ply < kMaxPly && ((killers_[ply][0] && same_move(*killers_[ply][0], move)) ||
                                         (killers_[ply][1] && same_move(*killers_[ply][1], move)))) {
                score = std::int64_t{1} << 28;
            } else {
                score = history_[history_index(move)];
            }
            scored.emplace_back(score, move);
        }
        std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t i = 0; i < moves.size(); ++i)
            moves[i] = scored[i].second;
    }

    // {
    //   責務: [quiescence: 駒を取る手と成る手（王手中は全ての手）だけを読み、静かな局面で評価する],
    //   引数: [position: 局面] [accumulator: 局面の隠れ層] [alpha・beta: 窓] [ply: 根からの手数] [remaining: 残りの手数],
    //   戻り値: [score: 手番側の視点の値],
    //   エラー: [打ち切る時は Aborted]
    // }
    int quiescence(const Position& position, const Accumulator& accumulator, int alpha, int beta, int ply,
                   int remaining) {
        const bool in_check = shogi::is_in_check(position, position.side_to_move());
        std::vector<Move> moves = shogi::generate_legal_moves(position);
        if (moves.empty())
            return -alpha_beta::kMateScore + ply;
        int best = -kInfinity;
        if (!in_check || remaining <= 0) {
            best = evaluate(network_, accumulator, position.side_to_move());
            if (best >= beta || remaining <= 0)
                return best;
            alpha = std::max(alpha, best);
        }
        if (!in_check) {
            std::erase_if(moves, [&](const Move& move) { return position.at(move.to).empty() && !move.promote; });
        }
        order(position, moves, std::nullopt, ply);
        for (const Move& move : moves) {
            count_node();
            const Position child = position.after_move(move);
            Accumulator next = accumulator;
            apply_move(network_, position, move, next);
            const int score = -quiescence(child, next, -beta, -alpha, ply + 1, remaining - 1);
            best = std::max(best, score);
            alpha = std::max(alpha, score);
            if (alpha >= beta)
                break;
        }
        return best;
    }

    // {
    //   責務: [negamax: 置換表と PVS を使うαβで、経路の末尾の局面の値を求める],
    //   引数: [position: 局面（経路の末尾と同じ）] [accumulator: 局面の隠れ層] [depth: 残り深さ] [alpha・beta: 窓] [ply: 根からの手数],
    //   戻り値: [score: 手番側の視点の値],
    //   副作用: [置換表・killer・history・root_move_ を更新する],
    //   エラー: [打ち切る時は Aborted]
    // }
    int negamax(const Position& position, const Accumulator& accumulator, int depth, int alpha, int beta, int ply) {
        if (ply > 0) {
            if (const auto repeated = repetition_score(position))
                return *repeated;
        }
        const bool in_check = shogi::is_in_check(position, position.side_to_move());
        // 王手の延長は最大深さの2倍の手数までにする。
        if (config_.features.check_extension && in_check && ply > 0 && ply < config_.max_depth * 2)
            ++depth;
        if (depth <= 0) {
            if (config_.features.quiescence)
                return quiescence(position, accumulator, alpha, beta, ply, kQuiescencePly);
            if (shogi::generate_legal_moves(position).empty())
                return -alpha_beta::kMateScore + ply;
            return evaluate(network_, accumulator, position.side_to_move());
        }

        const std::uint64_t key = keys_.back();
        std::optional<Move> table_move;
        if (config_.features.transposition_table) {
            const auto found = table_.find(key);
            if (found != table_.end()) {
                const Entry& entry = found->second;
                table_move = entry.move;
                int score = entry.score;
                if (score > kMateThreshold)
                    score -= ply;
                else if (score < -kMateThreshold)
                    score += ply;
                if (ply > 0 && table_cutoff_ && entry.depth >= depth &&
                    (entry.bound == Bound::exact || (entry.bound == Bound::lower && score >= beta) ||
                     (entry.bound == Bound::upper && score <= alpha)))
                    return score;
            }
        }

        std::vector<Move> moves = shogi::generate_legal_moves(position);
        if (moves.empty())
            return -alpha_beta::kMateScore + ply;
        order(position, moves, table_move, ply);

        const int original_alpha = alpha;
        int best = -kInfinity;
        Move best_move = moves.front();
        for (std::size_t index = 0; index < moves.size(); ++index) {
            const Move& move = moves[index];
            count_node();
            const Position child = position.after_move(move);
            Accumulator next = accumulator;
            apply_move(network_, position, move, next);
            const bool quiet = position.at(move.to).empty() && !move.promote;
            push(child);
            int score = 0;
            if (index == 0 || !config_.features.pvs) {
                score = -negamax(child, next, depth - 1, -beta, -alpha, ply + 1);
            } else {
                // 静かな後ろの手は浅く読み、α を超えた時だけ元の深さで読み直す。
                const int reduction = config_.features.late_move_reduction && depth >= 3 && index >= 4 && quiet &&
                                              !in_check && !shogi::is_in_check(child, child.side_to_move())
                                          ? 1
                                          : 0;
                score = -negamax(child, next, depth - 1 - reduction, -alpha - 1, -alpha, ply + 1);
                if (score > alpha && reduction > 0)
                    score = -negamax(child, next, depth - 1, -alpha - 1, -alpha, ply + 1);
                if (score > alpha && score < beta)
                    score = -negamax(child, next, depth - 1, -beta, -alpha, ply + 1);
            }
            pop();
            if (score > best) {
                best = score;
                best_move = move;
            }
            alpha = std::max(alpha, score);
            if (alpha >= beta) {
                if (quiet && ply < kMaxPly) {
                    killers_[ply][1] = killers_[ply][0];
                    killers_[ply][0] = move;
                    history_[history_index(move)] += std::int64_t{depth} * depth;
                }
                break;
            }
        }
        if (ply == 0)
            root_move_ = best_move;

        if (config_.features.transposition_table && (table_.size() < kTableLimit || table_.contains(key))) {
            int stored = best;
            if (stored > kMateThreshold)
                stored += ply;
            else if (stored < -kMateThreshold)
                stored -= ply;
            const Bound bound = best >= beta ? Bound::lower : (best <= original_alpha ? Bound::upper : Bound::exact);
            table_[key] = Entry{depth, stored, bound, best_move};
        }
        return best;
    }

    const Network& network_;
    const SearchConfig& config_;
    std::chrono::steady_clock::time_point start_;
    std::vector<Position> path_;
    std::vector<std::uint64_t> keys_{};
    std::unordered_map<std::uint64_t, Entry> table_{};
    std::array<std::array<std::optional<Move>, 2>, kMaxPly> killers_{};
    std::array<std::int64_t, (81 + 15) * 81> history_{};
    std::optional<Move> root_move_{};
    std::uint64_t nodes_ = 0;
    bool table_cutoff_ = true;
};

} // namespace

std::uint64_t position_key(const Position& position) {
    std::uint64_t key = mix(position.side_to_move() == Color::Black ? 1 : 2);
    const auto& board = position.board();
    for (std::size_t index = 0; index < board.size(); ++index) {
        if (board[index].empty())
            continue;
        key ^= mix(1000 + index * 64 + static_cast<std::uint64_t>(board[index].type) * 2 +
                   static_cast<std::uint64_t>(board[index].color));
    }
    for (std::size_t kind = 0; kind < 7; ++kind) {
        key ^= mix(100000 + kind * 64 + position.hands().black[kind]);
        key ^= mix(200000 + kind * 64 + position.hands().white[kind]);
    }
    return key;
}

ChoiceResult search_move(const Network& network, const Position& position, const SearchConfig& config) {
    if (config.max_depth <= 0 || config.node_limit <= 0 || (config.soft_time_ms && *config.soft_time_ms <= 0) ||
        (config.hard_time_ms && *config.hard_time_ms <= 0))
        throw std::invalid_argument("search limits must be positive");
    // 探索の状態は大きいのでヒープに置く。
    const auto searcher = std::make_unique<Searcher>(network, config);
    return searcher->run(position);
}

} // namespace kadoka::yukimura
