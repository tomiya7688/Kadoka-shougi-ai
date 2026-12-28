#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::alpha_beta {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 探索窓の両端に使う番兵。詰み点（約100万）より大きい値にする。
constexpr int kInfinity = 2000000;

// 持ち駒にできる駒種（歩・香・桂・銀・金・角・飛）。
constexpr std::array<PieceType, 7> kHandTypes{PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                              PieceType::Gold, PieceType::Bishop, PieceType::Rook};

// {
//   責務: [piece_value: 駒種の価値を返す（成駒は成った後の価値。玉は0）],
//   処理: [1: 駒種ごとの価値を返す]
//   引数: [type: 駒種],
//   戻り値: [value: 駒の価値（1点 = 歩1枚の1/100）],
//   副作用: [なし],
//   エラー: [なし]
// }
int piece_value(const PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 100;
    case PieceType::Lance:
        return 300;
    case PieceType::Knight:
        return 400;
    case PieceType::Silver:
        return 500;
    case PieceType::Gold:
        return 600;
    case PieceType::Bishop:
        return 800;
    case PieceType::Rook:
        return 1000;
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 600;
    case PieceType::Horse:
        return 1000;
    case PieceType::Dragon:
        return 1200;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   処理: [1: 移動元（打ちは空）・移動先・打つ駒・成りを比べる],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 同じ手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [captured_value: 指し手で取る駒の価値を返す（取らない手は0）],
//   処理: [1: 移動先の駒を見る] [2: 空なら0、駒があればその価値を返す],
//   引数: [position: 指す前の局面] [move: 指し手],
//   戻り値: [value: 取る駒の価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int captured_value(const Position& position, const Move& move) {
    const auto& target = position.at(move.to);
    return target.empty() ? 0 : piece_value(target.type);
}

// {
//   責務: [order_moves: 手の順序を決める（前の深さの最善手、取る手の価値の大きい順、その他の順）],
//   処理: [1: 前の深さの最善手を最優先にする] [2: 取る駒の価値が大きい順に並べる] [3: 同順位は生成順のまま保つ],
//   引数: [position: 指す前の局面] [moves: 並べ替える手の一覧（変更される）] [first: 前の深さの最善手（無ければ空）],
//   戻り値: [],
//   副作用: [movesの順序が変わる],
//   エラー: [なし]
// }
void order_moves(const Position& position, std::vector<Move>& moves, const std::optional<Move>& first) {
    const auto key_of = [&](const Move& move) {
        const bool is_first = first.has_value() && same_move(move, *first);
        return std::pair<bool, int>{is_first, captured_value(position, move)};
    };
    std::stable_sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
        const auto ka = key_of(a);
        const auto kb = key_of(b);
        if (ka.first != kb.first)
            return ka.first;
        return ka.second > kb.second;
    });
}

// 詰みの値として扱う範囲の下限（これより絶対値が大きい評価値は詰みの値とみなす）。詰み点から探索手数1000手以内を詰みとする。
constexpr int kMateBand = kMateScore - 1000;

// {
//   責務: [TtBound: 置換表の値の種類（正確な値・下限・上限）を表す],
//   補足: [Exact: 窓の中で求めた正確な値] [Lower: 真の値はこの値以上（βで打ち切った）] [Upper: 真の値はこの値以下（αを超えなかった）]
// }
enum class TtBound : std::uint8_t { Exact, Lower, Upper };

// {
//   責務: [TtEntry: 置換表の1枠。局面の鍵・残り深さ・値・種類・最善手を保持する],
//   フィールド: [key: 局面の鍵（Position::hash）] [score: 手番側の視点の値（詰みは節点からの手数に正規化済み）]
//   [depth: 値を求めた時の残り深さ] [bound: 値の種類] [used: 枠に値が入っているか] [has_move: 最善手があるか] [move: 最善手]
// }
struct TtEntry {
    std::uint64_t key = 0;
    int score = 0;
    int depth = 0;
    TtBound bound = TtBound::Exact;
    bool used = false;
    bool has_move = false;
    Move move{};
};

// {
//   責務: [to_tt_score: 根からの手数で決まる詰みの値を、節点からの手数に正規化して置換表へ入れる値にする],
//   処理: [1: 勝ちの詰みなら手数を足す] [2: 負けの詰みなら手数を引く] [3: 詰み以外はそのまま返す],
//   引数: [score: 節点で求めた値] [ply: 根からの手数],
//   戻り値: [stored: 置換表に入れる値],
//   副作用: [なし],
//   エラー: [なし]
// }
int to_tt_score(const int score, const int ply) {
    if (score >= kMateBand)
        return score + ply;
    if (score <= -kMateBand)
        return score - ply;
    return score;
}

// {
//   責務: [from_tt_score: 置換表の詰みの値を、現在の節点の根からの手数に戻す],
//   処理: [1: 勝ちの詰みなら手数を引く] [2: 負けの詰みなら手数を足す] [3: 詰み以外はそのまま返す],
//   引数: [stored: 置換表の値] [ply: 根からの手数],
//   戻り値: [score: 現在の節点での値],
//   副作用: [なし],
//   エラー: [なし]
// }
int from_tt_score(const int stored, const int ply) {
    if (stored >= kMateBand)
        return stored - ply;
    if (stored <= -kMateBand)
        return stored + ply;
    return stored;
}

// {
//   責務: [SearchState: 1回の探索で共有するノード数・打ち切りの状態・置換表を保持する],
//   フィールド: [evaluator: 葉の評価関数] [nodes: 訪問したノード数の合計] [node_limit: ノード数の上限]
//   [aborted: 上限に達して結果を捨てる状態になったか] [deadline: 時間上限の期限（空なら時間制限なし）]
//   [table: 置換表（空なら使わない。探索1回ごとに作る）]
// }
struct SearchState {
    const Evaluator& evaluator;
    std::uint64_t nodes = 0;
    std::uint64_t node_limit = 0;
    bool aborted = false;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    std::vector<TtEntry> table{};
};

// 時刻を確認するノード数の間隔（2の冪）。確認の頻度を抑える。
constexpr std::uint64_t kTimeCheckInterval = 1024;

// {
//   責務: [enter_node: 新しいノードを1つ数える。上限に達していれば打ち切りにする],
//   処理: [1: ノード数が上限以上なら打ち切りの状態にして偽を返す] [2: ノード数を1増やす]
//   [3: 1024ノードごとに時刻を確認し、期限を過ぎていれば打ち切りにして偽を返す] [4: そうでなければ真を返す],
//   引数: [state: 探索の状態（変更される）],
//   戻り値: [entered: ノードに入れたならtrue],
//   副作用: [ノード数または打ち切りの状態が変わる],
//   エラー: [なし]
// }
bool enter_node(SearchState& state) {
    if (state.nodes >= state.node_limit) {
        state.aborted = true;
        return false;
    }
    ++state.nodes;
    // 一定間隔のノードだけ時刻を確認する。
    if (state.deadline && state.nodes % kTimeCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *state.deadline) {
        state.aborted = true;
        return false;
    }
    return true;
}

// {
//   責務: [negamax: fail-hardのネガマックスαβ探索で、手番側の視点の評価値を返す。置換表があれば結果を再利用する],
//   処理: [1: ノードを数える] [2: 合法手を1回だけ生成する] [3: 合法手が無ければ詰み点を返す]
//   [4: 深さ0なら評価関数の値を返す] [5: 置換表を引き、残り深さが足りる値なら使い、最善手を先頭にする]
//   [6: 手を並べて子を探索し、βを超えたら打ち切る] [7: 打ち切られていなければ置換表へ入れる],
//   引数: [position: 局面] [depth: 残りの深さ] [alpha: 下限] [beta: 上限] [ply: 根からの手数] [state: 探索の状態],
//   戻り値: [score: 評価値（窓の外なら窓の端）],
//   副作用: [探索状態のノード数や打ち切りの状態が変わる] [置換表の枠が書き換わる],
//   エラー: [なし],
//   補足: [置換表を使う時だけ局面の鍵を計算する] [打ち切られた探索の結果は置換表へ入れない]
// }
int negamax(const Position& position, const int depth, const int alpha, const int beta, const int ply,
            SearchState& state) {
    if (!enter_node(state))
        return alpha;

    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return -kMateScore + ply;
    if (depth == 0)
        return state.evaluator.evaluate(position);

    const bool use_table = !state.table.empty();
    std::uint64_t key = 0;
    std::optional<Move> hint{};
    if (use_table) {
        key = position.hash();
        const TtEntry& entry = state.table[key % state.table.size()];
        if (entry.used && entry.key == key) {
            if (entry.has_move)
                hint = entry.move;
            // 残り深さが足りる値だけを使う。範囲外の値は窓の端として扱う（fail-hard と同じ戻り値）。
            if (entry.depth >= depth) {
                const int score = from_tt_score(entry.score, ply);
                if (entry.bound == TtBound::Exact)
                    return std::min(std::max(score, alpha), beta);
                if (entry.bound == TtBound::Lower && score >= beta)
                    return beta;
                if (entry.bound == TtBound::Upper && score <= alpha)
                    return alpha;
            }
        }
    }

    order_moves(position, moves, hint);
    int best = alpha;
    std::optional<Move> best_move{};
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, -beta, -best, ply + 1, state);
        if (state.aborted)
            return alpha;
        if (score > best) {
            best = score;
            best_move = move;
            if (best >= beta) {
                if (use_table)
                    state.table[key % state.table.size()] =
                        TtEntry{key, to_tt_score(beta, ply), depth, TtBound::Lower, true, true, move};
                return beta;
            }
        }
    }

    if (use_table) {
        // αを超えなかった場合は値の上限（最善手は無い）。超えた場合は正確な値。
        const bool fail_low = best <= alpha;
        state.table[key % state.table.size()] = TtEntry{key,
                                                        to_tt_score(best, ply),
                                                        depth,
                                                        fail_low ? TtBound::Upper : TtBound::Exact,
                                                        true,
                                                        best_move.has_value(),
                                                        best_move.value_or(Move{})};
    }
    return best;
}

// 1つの深さの根の探索結果（最善手と評価値）
struct IterationResult {
    Move best_move;
    int score = 0;
};

// {
//   責務: [search_depth: 根の全ての手を指定の深さまで探索し、最善手を求める],
//   処理: [1: 前の深さの最善手を先頭にして手を並べる] [2: 各手を探索し、最大の評価値の手を残す（同点は先の手）]
//   [3: 途中で打ち切りになったら結果を捨てる] [4: root_extension が空でなければ、子の深さを depth - 1 + 延長にする（延長は0以上に丸める）],
//   引数: [position: 根の局面] [root_moves: 根の合法手（空でない）] [depth: 探索する深さ]
//   [pv: 前の深さの最善手（無ければ空）] [state: 探索の状態] [root_extension: 根の手ごとの追加の延長手数を返す関数（空なら延長0）],
//   戻り値: [result: 完了した深さの結果。打ち切りになった時は空],
//   副作用: [探索状態のノード数や打ち切りの状態が変わる],
//   エラー: [なし。延長が負値なら0として扱う。延長関数が投げた例外はそのまま伝わる]
// }
std::optional<IterationResult> search_depth(const Position& position, const std::vector<Move>& root_moves,
                                            const int depth, const std::optional<Move>& pv, SearchState& state,
                                            const std::function<int(const Move&)>& root_extension) {
    auto moves = root_moves;
    order_moves(position, moves, pv);

    std::optional<IterationResult> result;
    int alpha = -kInfinity;
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        // 延長は0以上に丸める（空の関数は延長0）。
        const int extension = root_extension ? std::max(0, root_extension(move)) : 0;
        const int score = -negamax(child, depth - 1 + extension, -kInfinity, -alpha, 1, state);
        if (state.aborted)
            return std::nullopt;
        if (!result || score > result->score)
            result = IterationResult{move, score};
        alpha = result->score;
    }
    return result;
}

} // namespace

int MaterialEvaluator::evaluate(const Position& position) const {
    const Color side = position.side_to_move();
    int score = 0;

    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(Square{file, rank});
            if (piece.empty())
                continue;
            const int value = piece_value(piece.type);
            score += piece.color == side ? value : -value;
        }
    }

    for (const PieceType type : kHandTypes) {
        const int value = piece_value(type);
        score += value * static_cast<int>(position.hand_count(side, type));
        score -= value * static_cast<int>(position.hand_count(shogi::opposite(side), type));
    }
    return score;
}

namespace {

// 玉の隣接8マスにある味方の駒1枚あたりの玉安全点。
constexpr int kKingGuardPoints = 30;

// {
//   責務: [find_king: 盤上で指定した色の玉の位置を探す],
//   処理: [1: 9x9の盤を走査する] [2: 同じ色の玉が見つかればその位置を返す],
//   引数: [position: 局面（変更しない）] [color: 探す玉の色],
//   戻り値: [square: 玉の位置（盤上に無ければ空）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<Square> find_king(const Position& position, const Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const auto& piece = position.at(square);
            if (piece.type == PieceType::King && piece.color == color)
                return square;
        }
    }
    return std::nullopt;
}

// {
//   責務: [king_safety_points: 指定した色の玉安全点を返す],
//   処理: [1: 玉の位置を探す（盤上に無ければ0点）] [2: 隣接8マスの味方の駒（玉以外）を数える] [3: 駒1枚あたり30点を掛ける],
//   引数: [position: 局面（変更しない）] [color: 玉安全点を求める側の色],
//   戻り値: [points: 玉安全点（0以上）],
//   副作用: [なし],
//   エラー: [なし]
// }
int king_safety_points(const Position& position, const Color color) {
    const auto king = find_king(position, color);
    if (!king)
        return 0;

    int guards = 0;
    for (int file_delta = -1; file_delta <= 1; ++file_delta) {
        for (int rank_delta = -1; rank_delta <= 1; ++rank_delta) {
            if (file_delta == 0 && rank_delta == 0)
                continue;
            const int file = static_cast<int>(king->file) + file_delta;
            const int rank = static_cast<int>(king->rank) + rank_delta;
            if (file < 1 || file > 9 || rank < 1 || rank > 9)
                continue;
            const auto& piece = position.at(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (!piece.empty() && piece.color == color && piece.type != PieceType::King)
                ++guards;
        }
    }
    return guards * kKingGuardPoints;
}

} // namespace

int KingSafetyEvaluator::evaluate(const Position& position) const {
    const Color side = position.side_to_move();
    const int material = MaterialEvaluator{}.evaluate(position);
    return material + king_safety_points(position, side) - king_safety_points(position, shogi::opposite(side));
}

AlphaBetaSearch::AlphaBetaSearch(const Evaluator& evaluator) : evaluator_(evaluator) {}

SearchResult AlphaBetaSearch::search(const Position& position, const SearchOptions& options) const {
    if (options.max_depth <= 0)
        throw std::invalid_argument("max_depth must be 1 or more");
    if (options.node_limit <= 0)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (options.time_limit_ms && *options.time_limit_ms <= 0)
        throw std::invalid_argument("time_limit_ms must be 1 or more");

    SearchState state{evaluator_, 0, static_cast<std::uint64_t>(options.node_limit), false};
    state.table.assign(options.transposition_entries, TtEntry{});
    if (options.time_limit_ms)
        state.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(*options.time_limit_ms);
    SearchResult result;

    // 根も1ノードとして数える。上限が1以上なので必ず入れる。
    enter_node(state);

    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        result.score = -kMateScore;
        result.nodes = state.nodes;
        return result;
    }

    std::optional<Move> pv;
    for (int depth = 1; depth <= options.max_depth; ++depth) {
        const auto iteration = search_depth(position, root_moves, depth, pv, state, options.root_extension);
        if (!iteration)
            break;
        pv = iteration->best_move;
        result.best_move = iteration->best_move;
        result.score = iteration->score;
        result.depth_reached = depth;
    }

    // 深さ1が完了しなかった時は、合法手の先頭を返す。
    if (!result.best_move) {
        result.best_move = root_moves.front();
        result.score = state.evaluator.evaluate(position);
        result.depth_reached = 0;
    }
    result.nodes = state.nodes;
    return result;
}

} // namespace kadoka::alpha_beta
