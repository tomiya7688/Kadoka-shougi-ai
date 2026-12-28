#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <array>
#include <chrono>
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

// この値を超える絶対値の評価は詰みの点とみなす。
constexpr int kMateThreshold = kMateScore - 10000;

// {"責務": "置換表の評価値の種類を表す", "フィールド": "[None: 値を使わない（手だけ）] [Exact: 正確な値] [Lower: 下限] [Upper: 上限]"}
enum class Bound : std::uint8_t { None, Exact, Lower, Upper };

// {"責務": "置換表の 1 要素を保持する",
//  "フィールド": "[key: 局面のキー] [best_move: 最善手] [score: 詰みを現在の節からの手数にした評価値] [depth: 探索した残り深さ] [bound: 値の種類] [generation: 書いた iteration]"}
struct TtEntry {
    std::uint64_t key = 0;
    std::optional<Move> best_move{};
    int score = 0;
    int depth = 0;
    Bound bound = Bound::None;
    int generation = 0;
};

// {"責務": "64 ビットの値をかき混ぜる（splitmix64）", "処理": "[1: 加算と排他的論理和と乗算でかき混ぜる]",
//  "引数": "[value: 入力]", "戻り値": "かき混ぜた値"}
std::uint64_t mix(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

// {"責務": "盤・持ち駒・手番（手数を除く。千日手の同一局面と同じ範囲）から局面のキーを作る",
//  "処理": "[1: 駒のあるマスの値を混ぜて足し合わせる] [2: 持ち駒の枚数と手番を足す]",
//  "引数": "[position: 局面]", "戻り値": "64 ビットのキー"}
std::uint64_t position_key(const Position& position) {
    std::uint64_t key = position.side_to_move() == Color::Black ? 0 : mix(0xffffULL);
    const auto& board = position.board();
    for (std::size_t index = 0; index < board.size(); ++index) {
        if (board[index].empty())
            continue;
        key ^= mix((index << 8U) | (static_cast<std::uint64_t>(board[index].type) << 1U) |
                   static_cast<std::uint64_t>(board[index].color));
    }
    const auto& hands = position.hands();
    for (std::size_t type = 0; type < hands.black.size(); ++type) {
        key ^= mix(0x10000ULL + (type << 8U) + hands.black[type]);
        key ^= mix(0x20000ULL + (type << 8U) + hands.white[type]);
    }
    return key;
}

// {
//   "責務": "1 回の探索で共有する上限・打ち切り・置換表・千日手の経路を保持する",
//   "フィールド": "[evaluator: 葉の評価関数] [options: 探索の設定] [nodes: 訪問ノード数] [aborted: 結果を捨てる状態] [abort_reason: 打ち切りの理由] [deadline: 時間上限の期限] [table: 置換表（空なら未使用）] [path: 履歴と探索経路の局面（千日手判定が無効なら空）] [keys: path の各局面のキー] [repetition_hits: 千日手の裁定を使った回数] [generation: 現在の iteration の深さ]"
// }
struct SearchState {
    const Evaluator& evaluator;
    const SearchOptions& options;
    std::uint64_t nodes = 0;
    bool aborted = false;
    StopReason abort_reason = StopReason::NodeLimit;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    std::vector<TtEntry> table{};
    std::vector<Position> path{};
    std::vector<std::uint64_t> keys{};
    std::uint64_t repetition_hits = 0;
    int generation = 0;
};

// {"責務": "停止要求と時間上限を確認し、該当すれば打ち切りにする", "処理": "[1: 外部の停止要求を見る] [2: 期限を見る]",
//  "引数": "[state: 探索の状態（変更される）]", "戻り値": "続行できるなら真", "副作用": "打ち切りの状態と理由が変わる"}
bool check_limits(SearchState& state) {
    if (state.options.stop_requested && state.options.stop_requested()) {
        state.aborted = true;
        state.abort_reason = StopReason::ExternalStop;
    } else if (state.deadline && std::chrono::steady_clock::now() >= *state.deadline) {
        state.aborted = true;
        state.abort_reason = StopReason::HardDeadline;
    }
    return !state.aborted;
}

// {"責務": "新しいノードを 1 つ数え、上限に達していれば打ち切りにする",
//  "処理": "[1: ノード上限を確認する] [2: ノード数を増やす] [3: time_check_interval ごとに停止要求と時刻を確認する]",
//  "引数": "[state: 探索の状態（変更される）]", "戻り値": "ノードに入れたなら真", "副作用": "ノード数または打ち切りの状態が変わる"}
bool enter_node(SearchState& state) {
    if (state.nodes >= static_cast<std::uint64_t>(state.options.node_limit)) {
        state.aborted = true;
        state.abort_reason = StopReason::NodeLimit;
        return false;
    }
    ++state.nodes;
    if (state.nodes % static_cast<std::uint64_t>(state.options.time_check_interval) == 0)
        return check_limits(state);
    return true;
}

// {"責務": "千日手の経路に子局面を積む", "処理": "[1: 判定が有効な時だけ局面とキーを積む]",
//  "引数": "[state: 探索の状態] [child: 子局面]", "戻り値": "なし", "副作用": "path と keys が伸びる"}
void push_path(SearchState& state, const Position& child) {
    if (state.path.empty())
        return;
    state.path.push_back(child);
    state.keys.push_back(position_key(child));
}

// {"責務": "千日手の経路から末尾を取り除く", "処理": "[1: 判定が有効な時だけ末尾を捨てる]",
//  "引数": "[state: 探索の状態]", "戻り値": "なし", "副作用": "path と keys が縮む"}
void pop_path(SearchState& state) {
    if (state.path.empty())
        return;
    state.path.pop_back();
    state.keys.pop_back();
}

// {"責務": "経路の末尾の局面が千日手なら、Core の裁定を手番側の評価値にする",
//  "処理": "[1: 同じキーが過去に 3 回以上あるか数える] [2: Core の adjudicate_repetition で裁定する] [3: 引き分けは 0、連続王手の反則側は詰みと同じ点にする]",
//  "引数": "[state: 探索の状態] [ply: 根からの手数]", "戻り値": "千日手なら評価値、そうでなければ空"}
std::optional<int> repetition_score(const SearchState& state, const int ply) {
    if (state.keys.empty() || std::count(state.keys.begin(), state.keys.end(), state.keys.back()) < 4)
        return std::nullopt;
    const auto status = shogi::adjudicate_repetition(state.path).status;
    if (status == shogi::RepetitionStatus::None)
        return std::nullopt;
    if (status == shogi::RepetitionStatus::Draw)
        return 0;
    const Color loser = status == shogi::RepetitionStatus::BlackLosesPerpetualCheck ? Color::Black : Color::White;
    return state.path.back().side_to_move() == loser ? -kMateScore + ply : kMateScore - ply;
}

// {"責務": "静止探索で調べる戦術手（駒を取る手と成る手）かを判定する", "処理": "[1: 成りか移動先に駒があるかを見る]",
//  "引数": "[position: 指す前の局面] [move: 指し手]", "戻り値": "戦術手なら真"}
bool is_tactical(const Position& position, const Move& move) {
    return move.promote || !position.at(move.to).empty();
}

// {"責務": "駒の取り合いと王手回避を静かになるまで読み、手番側の評価値を返す（fail-hard）",
//  "処理": "[1: ノードと千日手を確認する] [2: 合法手が無ければ詰み点] [3: 王手中でなければ stand-pat で下限を更新し、戦術手だけを調べる] [4: 王手中は stand-pat を使わず全ての回避手を調べる] [5: 残り手数が 0 なら評価値を返す]",
//  "引数": "[position: 局面] [remaining: 静止探索の残り手数] [alpha: 下限] [beta: 上限] [ply: 根からの手数] [state: 探索の状態]",
//  "戻り値": "窓の範囲の評価値", "副作用": "探索の状態が変わる"}
int quiescence(const Position& position, const int remaining, int alpha, const int beta, const int ply,
               SearchState& state) {
    if (!enter_node(state))
        return alpha;
    if (const auto repeated = repetition_score(state, ply)) {
        ++state.repetition_hits;
        return std::clamp(*repeated, alpha, beta);
    }
    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return std::clamp(-kMateScore + ply, alpha, beta);
    const bool in_check = shogi::is_in_check(position, position.side_to_move());
    if (!in_check || remaining <= 0) {
        const int stand = state.evaluator.evaluate(position);
        if (remaining <= 0 || stand >= beta)
            return std::clamp(stand, alpha, beta);
        alpha = std::max(alpha, stand);
        std::erase_if(moves, [&](const Move& move) { return !is_tactical(position, move); });
    }
    order_moves(position, moves, std::nullopt);
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        push_path(state, child);
        const int score = -quiescence(child, remaining - 1, -beta, -alpha, ply + 1, state);
        pop_path(state);
        if (state.aborted)
            return alpha;
        if (score >= beta)
            return beta;
        alpha = std::max(alpha, score);
    }
    return alpha;
}

// {
//   "責務": "fail-hard のネガマックス αβ 探索で、手番側の視点の評価値を返す",
//   "処理": "[1: 深さ0で静止探索が有効なら静止探索へ移る] [2: ノードと千日手を確認する] [3: 置換表を引き、使える値なら返す（経路に同じ局面がある時は値を使わない）] [4: 合法手が無ければ詰み点] [5: 深さ0なら評価値] [6: 子を探索し、β以上なら打ち切る] [7: 千日手に依存しない結果だけ値を置換表へ保存する]",
//   "引数": "[position: 局面] [depth: 残り深さ] [alpha: 下限] [beta: 上限] [ply: 根からの手数] [state: 探索の状態] [pv: この節の読み筋の出力先]",
//   "戻り値": "評価値（窓の外なら窓の端）", "副作用": "探索の状態と pv が変わる"
// }
int negamax(const Position& position, const int depth, const int alpha, const int beta, const int ply,
            SearchState& state, std::vector<Move>& pv) {
    pv.clear();
    if (depth == 0 && state.options.quiescence_depth > 0)
        return quiescence(position, state.options.quiescence_depth, alpha, beta, ply, state);
    if (!enter_node(state))
        return alpha;
    if (const auto repeated = repetition_score(state, ply)) {
        ++state.repetition_hits;
        return std::clamp(*repeated, alpha, beta);
    }

    TtEntry* slot = nullptr;
    std::uint64_t key = 0;
    std::optional<Move> table_move;
    if (!state.table.empty() && depth > 0) {
        key = position_key(position);
        slot = &state.table[key % state.table.size()];
        if (slot->key == key) {
            table_move = slot->best_move;
            const bool revisited = !state.keys.empty() && std::count(state.keys.begin(), state.keys.end(), key) > 1;
            if (slot->depth >= depth && !revisited && slot->bound != Bound::None) {
                // 詰み点は現在の節の手数へ戻す。
                int score = slot->score;
                if (score > kMateThreshold)
                    score -= ply;
                else if (score < -kMateThreshold)
                    score += ply;
                if (slot->bound == Bound::Exact)
                    return std::clamp(score, alpha, beta);
                if (slot->bound == Bound::Lower && score >= beta)
                    return beta;
                if (slot->bound == Bound::Upper && score <= alpha)
                    return alpha;
            }
        }
    }

    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return -kMateScore + ply;
    if (depth == 0)
        return state.evaluator.evaluate(position);

    order_moves(position, moves, table_move);
    const std::uint64_t hits_before = state.repetition_hits;
    int best = alpha;
    std::optional<Move> best_move;
    std::vector<Move> child_pv;
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        push_path(state, child);
        const int score = -negamax(child, depth - 1, -beta, -best, ply + 1, state, child_pv);
        pop_path(state);
        if (state.aborted)
            return alpha;
        if (score > best) {
            best = score;
            best_move = move;
            pv.assign(1, move);
            pv.insert(pv.end(), child_pv.begin(), child_pv.end());
            if (best >= beta) {
                best = beta;
                break;
            }
        }
    }

    // 同じ iteration の深い結果は浅い結果で上書きしない。
    if (slot && (slot->key != key || slot->generation != state.generation || slot->depth <= depth)) {
        Bound bound = best >= beta ? Bound::Lower : best > alpha ? Bound::Exact : Bound::Upper;
        if (state.repetition_hits != hits_before)
            bound = Bound::None;
        int stored = best;
        if (stored > kMateThreshold)
            stored += ply;
        else if (stored < -kMateThreshold)
            stored -= ply;
        *slot = TtEntry{key, best_move ? best_move : table_move, stored, depth, bound, state.generation};
    }
    return best;
}

// {
//   "責務": "根の全ての手を指定の深さまで探索し、最善手と telemetry を求める",
//   "処理": "[1: 前の深さの最善手を先頭にする] [2: 手ごとに停止条件を確認する] [3: 窓の下限を最善値（track_second_best が真なら次点の値）にして探索する] [4: 打ち切りなら結果を捨てる] [5: 最善（同点は先の手）・次点・読み筋・候補を残す]",
//   "引数": "[position: 根の局面] [root_moves: 根の合法手（空でない）] [depth: 深さ] [previous: 前の深さの最善手] [state: 探索の状態]",
//   "戻り値": "完了した深さの telemetry。打ち切りなら空",
//   "副作用": "探索の状態が変わる", "エラー": "延長関数の例外はそのまま伝わる（延長の負値は0）"
// }
std::optional<IterationInfo> search_depth(const Position& position, const std::vector<Move>& root_moves,
                                          const int depth, const std::optional<Move>& previous, SearchState& state) {
    auto moves = root_moves;
    order_moves(position, moves, previous);
    state.generation = depth;

    IterationInfo info;
    info.depth = depth;
    bool found = false;
    std::vector<Move> child_pv;
    for (const auto& move : moves) {
        if (depth > 1 && state.options.time_check_interval < 1024 && !check_limits(state))
            return std::nullopt;
        const Position child = position.after_move(move);
        const auto& extend = state.options.root_extension;
        const int extension = extend ? std::max(0, extend(move)) : 0;
        int alpha = -kInfinity;
        if (found && !state.options.track_second_best)
            alpha = info.score;
        else if (info.second_score)
            alpha = *info.second_score;
        push_path(state, child);
        const int score = -negamax(child, depth - 1 + extension, -kInfinity, -alpha, 1, state, child_pv);
        pop_path(state);
        if (state.aborted)
            return std::nullopt;
        info.root_candidates.push_back({move, score, score > alpha});
        if (!found || score > info.score) {
            if (found && state.options.track_second_best)
                info.second_score = info.score;
            info.best_move = move;
            info.score = score;
            info.pv.assign(1, move);
            info.pv.insert(info.pv.end(), child_pv.begin(), child_pv.end());
            found = true;
        } else if (state.options.track_second_best && (!info.second_score || score > *info.second_score)) {
            info.second_score = score;
        }
    }
    return info;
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
    if (options.time_check_interval <= 0 || options.quiescence_depth < 0)
        throw std::invalid_argument("time_check_interval or quiescence_depth is out of range");
    if (!options.history.empty() && !shogi::detail::same_position(options.history.back(), position))
        throw std::invalid_argument("history must end at the searched position");

    const auto started = std::chrono::steady_clock::now();
    SearchState state{evaluator_, options};
    if (options.time_limit_ms)
        state.deadline = started + std::chrono::milliseconds(*options.time_limit_ms);
    state.table.resize(options.tt_entries);
    state.path = options.history;
    for (const auto& past : state.path)
        state.keys.push_back(position_key(past));
    SearchResult result;

    // 根も1ノードとして数える。
    ++state.nodes;

    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        result.score = -kMateScore;
        result.nodes = state.nodes;
        result.stop_reason = StopReason::NoLegalMoves;
        return result;
    }

    std::optional<Move> previous;
    for (int depth = 1; depth <= options.max_depth; ++depth) {
        auto iteration = search_depth(position, root_moves, depth, previous, state);
        if (!iteration) {
            result.stop_reason = state.abort_reason;
            break;
        }
        iteration->nodes = state.nodes;
        iteration->elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        previous = iteration->best_move;
        result.best_move = iteration->best_move;
        result.score = iteration->score;
        result.depth_reached = depth;
        result.second_score = iteration->second_score;
        result.pv = iteration->pv;
        result.root_candidates = iteration->root_candidates;
        if (options.on_iteration && !options.on_iteration(*iteration)) {
            result.stop_reason = StopReason::Observer;
            break;
        }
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
