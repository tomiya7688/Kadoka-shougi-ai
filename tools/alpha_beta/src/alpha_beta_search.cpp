#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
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

// {
//   責務: [SearchContext: 1回の探索の状態（評価関数・設定・上限・履歴・読み筋・記録）をまとめる],
//   フィールド: [evaluator: 葉の評価関数] [options: 探索の設定（上限・中断旗・手法の切り替え）]
//   [deadline: 時間上限の期限（空なら時間制限なし）]
//   [sequence: 千日手の裁定に使う局面の列（履歴の末尾が現在の局面）。nullptr なら履歴を使わない（v1）]
//   [pv: 根からの手数ごとの読み筋（反復の間で領域を使い回す）] [nodes: 訪問したノード数の合計]
//   [pvs_researches: PVS の再探索の回数] [stop: 打ち切りの理由（Completed なら継続中）]
// }
struct SearchContext {
    const Evaluator& evaluator;
    const SearchOptions& options;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    std::vector<Position>* sequence = nullptr;
    std::vector<std::vector<Move>> pv{};
    std::uint64_t nodes = 0;
    std::uint64_t pvs_researches = 0;
    SearchStop stop = SearchStop::Completed;
};

// 同一局面の4回目が成立しうる最小の局面数。手番が交互なので同一局面の周期は最小4手で、
// 最初の出現から4回目までは 1 + 4 × 3 = 13 局面を要する（13 未満なら裁定結果は必ず None）。
constexpr std::size_t kMinRepetitionSequence = 13;

// 時刻を確認するノード数の間隔（2の冪）。確認の頻度を抑える。
constexpr std::uint64_t kTimeCheckInterval = 1024;

// {
//   責務: [enter_node: 新しいノードを1つ数える。中断旗か上限に達していれば打ち切りにする],
//   処理: [1: 中断旗が立っていれば打ち切る] [2: ノード数が上限以上なら打ち切る] [3: ノード数を1増やす]
//   [4: 1024ノードごとに時刻を確認し、期限を過ぎていれば打ち切る] [5: そうでなければ真を返す],
//   引数: [context: 探索の状態（変更される）],
//   戻り値: [entered: ノードに入れたならtrue],
//   副作用: [ノード数または打ち切りの理由が変わる],
//   エラー: [なし]
// }
bool enter_node(SearchContext& context) {
    if (context.options.cancel && context.options.cancel->load(std::memory_order_relaxed)) {
        context.stop = SearchStop::Cancelled;
        return false;
    }
    if (context.nodes >= static_cast<std::uint64_t>(context.options.node_limit)) {
        context.stop = SearchStop::NodeLimit;
        return false;
    }
    ++context.nodes;
    // 一定間隔のノードだけ時刻を確認する。
    if (context.deadline && context.nodes % kTimeCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *context.deadline) {
        context.stop = SearchStop::TimeLimit;
        return false;
    }
    return true;
}

// {
//   責務: [prepare_pv: 指定の手数の読み筋を空にし、子の手数の領域も確保する],
//   引数: [context: 探索の状態（変更される）] [ply: 根からの手数],
//   戻り値: [],
//   副作用: [context.pv の大きさと内容が変わる（参照は無効になりうる）],
//   エラー: [なし]
// }
void prepare_pv(SearchContext& context, const int ply) {
    const auto index = static_cast<std::size_t>(ply);
    if (context.pv.size() < index + 2)
        context.pv.resize(index + 2);
    context.pv[index].clear();
}

// {
//   責務: [update_pv: 指した手と子の読み筋をつないで、指定の手数の読み筋にする],
//   引数: [context: 探索の状態（変更される）] [ply: 根からの手数] [move: この手数で指す手],
//   戻り値: [],
//   副作用: [context.pv[ply] が変わる],
//   エラー: [なし]
// }
void update_pv(SearchContext& context, const int ply, const Move& move) {
    const auto index = static_cast<std::size_t>(ply);
    auto& line = context.pv[index];
    const auto& child = context.pv[index + 1];
    line.clear();
    line.push_back(move);
    line.insert(line.end(), child.begin(), child.end());
}

// {
//   責務: [repetition_score: 千日手の裁定結果を、手番側の視点の評価値にする],
//   処理: [1: 引き分けは0にする] [2: 連続王手をした側が反則負けなら、その側が手番の時は負け、そうでなければ勝ちにする]
//   [3: 勝ち負けは詰みと同じ距離の扱い（kMateScore ± 手数）にする],
//   引数: [status: 裁定結果（None は呼び出さない）] [side: 裁定した局面の手番] [ply: 根からの手数],
//   戻り値: [score: 手番側の視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int repetition_score(const shogi::RepetitionStatus status, const Color side, const int ply) {
    switch (status) {
    case shogi::RepetitionStatus::Draw:
        return 0;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        // 先手が連続王手をしていた。手番が先手なら手番側の反則負け。
        return side == Color::Black ? -kMateScore + ply : kMateScore - ply;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        // 後手が連続王手をしていた。手番が後手なら手番側の反則負け。
        return side == Color::White ? -kMateScore + ply : kMateScore - ply;
    case shogi::RepetitionStatus::None:
        break;
    }
    return 0;
}

// {
//   責務: [negamax: search_child が先に使うための宣言（仕様は定義側のコメント）],
//   引数: [定義側と同じ],
//   戻り値: [手番側の視点の評価値]
// }
int negamax(const Position& position, int depth, int alpha, int beta, int ply, int quiet_ply, SearchContext& context);

// {
//   責務: [search_child: 子局面を1つ探索し、親の手番の視点の値を返す（PVS の null window と再探索を含む）],
//   処理: [1: 履歴の列があれば子局面を足す] [2: scout なら窓の幅1で探索し、alpha を超えて beta 未満になりうる時は全幅で探索し直す]
//   [3: それ以外は全幅で探索する] [4: 履歴の列を元に戻す],
//   引数: [child: 子局面] [depth: 子の残りの深さ] [alpha: 親の下限] [beta: 親の上限] [ply: 子の根からの手数]
//   [quiet_ply: 子の静止探索の手数] [scout: null window を先に試すか] [context: 探索の状態],
//   戻り値: [score: 親の手番の視点の値（打ち切り時の値は使わない）],
//   副作用: [探索状態が変わる],
//   エラー: [なし]
// }
int search_child(const Position& child, const int depth, const int alpha, const int beta, const int ply,
                 const int quiet_ply, const bool scout, SearchContext& context) {
    if (context.sequence)
        context.sequence->push_back(child);
    int score = 0;
    if (scout) {
        score = -negamax(child, depth, -alpha - 1, -alpha, ply, quiet_ply, context);
        if (context.stop == SearchStop::Completed && score > alpha && beta - alpha > 1) {
            ++context.pvs_researches;
            score = -negamax(child, depth, -beta, -alpha, ply, quiet_ply, context);
        }
    } else {
        score = -negamax(child, depth, -beta, -alpha, ply, quiet_ply, context);
    }
    if (context.sequence)
        context.sequence->pop_back();
    return score;
}

// {
//   責務: [negamax: fail-hardのネガマックスαβ探索（深さ0以降は任意で静止探索）で、手番側の視点の評価値を返す],
//   処理: [1: ノードを数える] [2: 合法手を1回だけ生成する] [3: 合法手が無ければ詰み点を返す]
//   [4: 履歴の列があれば千日手を裁定し、成立すれば規則値を返す]
//   [5: 深さ0で静止探索が無効か手数の上限なら評価関数の値を返す]
//   [6: 静止探索では、王手されていなければ stand pat を下限にして駒を取る手と成る手だけを、王手されていれば全ての応手を調べる]
//   [7: 手を並べて子を探索し、βを超えたら打ち切る],
//   引数: [position: 局面] [depth: 残りの深さ] [alpha: 下限] [beta: 上限] [ply: 根からの手数] [quiet_ply: 静止探索で進んだ手数] [context: 探索の状態],
//   戻り値: [score: 評価値（窓の外なら窓の端。葉の評価値はそのまま）],
//   副作用: [ノード数・読み筋・打ち切りの理由が変わる。履歴の列は子ごとに足して外す（呼び出し後は元に戻る）],
//   エラー: [なし]
// }
int negamax(const Position& position, const int depth, const int alpha, const int beta, const int ply,
            const int quiet_ply, SearchContext& context) {
    prepare_pv(context, ply);
    if (!enter_node(context))
        return alpha;

    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return -kMateScore + ply;
    // 同一局面の4回目は、履歴の列が kMinRepetitionSequence 局面以上のときだけ成立しうる。
    if (context.sequence && context.sequence->size() >= kMinRepetitionSequence) {
        const auto repetition = shogi::adjudicate_repetition(*context.sequence);
        if (repetition.status != shogi::RepetitionStatus::None)
            return repetition_score(repetition.status, position.side_to_move(), ply);
    }

    int best = alpha;
    bool tactical_only = false;
    if (depth == 0) {
        if (!context.options.quiescence || quiet_ply >= context.options.quiescence_depth)
            return context.evaluator.evaluate(position);
        // 王手中は何も指さない選択ができないので、stand pat を使わず全ての応手を調べる。
        if (!shogi::is_in_check(position, position.side_to_move())) {
            const int stand_pat = context.evaluator.evaluate(position);
            if (stand_pat >= beta)
                return beta;
            best = std::max(best, stand_pat);
            tactical_only = true;
        }
    }

    order_moves(position, moves, std::nullopt);
    bool first = true;
    for (const auto& move : moves) {
        if (tactical_only && !move.promote && position.at(move.to).empty())
            continue;
        const Position child = position.after_move(move);
        const int score = search_child(child, depth > 0 ? depth - 1 : 0, best, beta, ply + 1,
                                       depth > 0 ? 0 : quiet_ply + 1, context.options.pvs && !first, context);
        first = false;
        if (context.stop != SearchStop::Completed)
            return alpha;
        if (score > best) {
            best = score;
            if (best >= beta)
                return beta;
            update_pv(context, ply, move);
        }
    }
    return best;
}

// {
//   責務: [search_depth: 根の全ての手を指定の深さまで探索し、上位 multi_pv 件の正確な値と読み筋を求める],
//   処理: [1: 前の深さの最善手を先頭にして手を並べる] [2: 候補が multi_pv 件そろうまでは全幅で探索する]
//   [3: そろった後は末位の値を下限にし、超えた手だけを順位に入れる（同点は先の手を上位にする）]
//   [4: 途中で打ち切りになったら結果を捨てる] [5: root_extension が空でなければ、子の深さを depth - 1 + 延長にする（延長は0以上に丸める）],
//   引数: [position: 根の局面] [root_moves: 根の合法手（空でない）] [depth: 探索する深さ]
//   [pv: 前の深さの最善手（無ければ空）] [context: 探索の状態],
//   戻り値: [lines: 完了した深さの上位の候補（評価値の降順）。打ち切りになった時は空],
//   副作用: [探索状態が変わる],
//   エラー: [なし。延長が負値なら0として扱う。延長関数が投げた例外はそのまま伝わる]
// }
std::vector<RootLine> search_depth(const Position& position, const std::vector<Move>& root_moves, const int depth,
                                   const std::optional<Move>& pv, SearchContext& context) {
    auto moves = root_moves;
    order_moves(position, moves, pv);

    const auto wanted = static_cast<std::size_t>(context.options.multi_pv);
    const auto& root_extension = context.options.root_extension;
    std::vector<RootLine> lines;
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        // 延長は0以上に丸める（空の関数は延長0）。
        const int extension = root_extension ? std::max(0, root_extension(move)) : 0;
        const bool full = lines.size() >= wanted;
        const int alpha = full ? lines.back().score : -kInfinity;
        const std::uint64_t before = context.nodes;
        prepare_pv(context, 0);
        const int score =
            search_child(child, depth - 1 + extension, alpha, kInfinity, 1, 0, context.options.pvs && full, context);
        if (context.stop != SearchStop::Completed)
            return {};
        if (full && score <= alpha)
            continue;
        update_pv(context, 0, move);
        const auto place =
            std::find_if(lines.begin(), lines.end(), [score](const RootLine& line) { return line.score < score; });
        lines.insert(place, RootLine{move, score, depth, context.nodes - before, context.pv.front()});
        if (lines.size() > wanted)
            lines.pop_back();
    }
    return lines;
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

namespace {

// {
//   責務: [validate_options: 探索の設定が1以上の値であることを確かめる],
//   処理: [1: 深さ・ノード数・時間（指定時）・静止探索の手数・multi_pv が0以下なら拒否する],
//   引数: [options: 探索の設定（変更しない）],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [max_depth・node_limit・time_limit_ms（指定時）・quiescence_depth・multi_pv が0以下ならstd::invalid_argument]
// }
void validate_options(const SearchOptions& options) {
    if (options.max_depth <= 0)
        throw std::invalid_argument("max_depth must be 1 or more");
    if (options.node_limit <= 0)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (options.time_limit_ms && *options.time_limit_ms <= 0)
        throw std::invalid_argument("time_limit_ms must be 1 or more");
    if (options.quiescence_depth <= 0)
        throw std::invalid_argument("quiescence_depth must be 1 or more");
    if (options.multi_pv <= 0)
        throw std::invalid_argument("multi_pv must be 1 or more");
}

// {
//   責務: [run_search: 局面から反復深化のαβ探索で最善手を求める（履歴の列があれば千日手を裁定する）],
//   処理: [1: 設定を検証する] [2: 探索の状態を作る] [3: 合法手が無ければ詰み点を返す]
//   [4: 深さを1つずつ増やして探索し、打ち切られた深さの結果は捨てる] [5: 深さ1が完了しなければ合法手の先頭を返す],
//   引数: [evaluator: 評価関数] [position: 根の局面（変更しない）] [options: 探索の設定]
//   [sequence: 千日手の裁定に使う局面の列（末尾が根の局面）。nullptr なら履歴を使わない（v1）。探索中は子局面を一時的に足して外す],
//   戻り値: [result: 最善手・評価値・完了した深さ・ノード数],
//   副作用: [sequence は探索中に一時的に変わるが、戻る時は元の内容に戻る],
//   エラー: [設定が0以下なら std::invalid_argument]
// }
SearchResult run_search(const Evaluator& evaluator, const Position& position, const SearchOptions& options,
                        std::vector<Position>* sequence) {
    validate_options(options);

    SearchContext context{evaluator, options};
    context.sequence = sequence;
    if (options.time_limit_ms)
        context.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(*options.time_limit_ms);
    SearchResult result;

    // 根も1ノードとして数える。中断済みの時は数えずに打ち切りになる。
    const bool entered = enter_node(context);

    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        result.score = -kMateScore;
        result.nodes = context.nodes;
        return result;
    }

    std::optional<Move> pv;
    for (int depth = 1; entered && depth <= options.max_depth; ++depth) {
        auto lines = search_depth(position, root_moves, depth, pv, context);
        if (lines.empty())
            break;
        pv = lines.front().move;
        result.best_move = lines.front().move;
        result.score = lines.front().score;
        result.pv = lines.front().pv;
        result.lines = std::move(lines);
        result.depth_reached = depth;
    }

    // 深さ1が完了しなかった時は、合法手の先頭を返す。
    if (!result.best_move) {
        result.best_move = root_moves.front();
        result.score = evaluator.evaluate(position);
        result.depth_reached = 0;
    }
    result.nodes = context.nodes;
    result.stop = context.stop;
    result.pvs_researches = context.pvs_researches;
    return result;
}

// {
//   責務: [merge_limits: 探索要求の制限を探索の設定の上限と合わせる（要求にある項目は、設定と比べて小さい方を採る）],
//   処理: [1: 深さ・ノード数・時間のうち要求にある項目だけを、設定の値と比べて小さい方にする]
//   [2: 要求の値が int や int64 の範囲を超える時は最大値に丸める],
//   引数: [options: 探索の設定（値渡し）] [limits: 探索要求の制限（変更しない）],
//   戻り値: [merged: 制限を合わせた探索の設定],
//   副作用: [なし],
//   エラー: [なし。0以下になった値は run_search が std::invalid_argument として拒否する]
// }
SearchOptions merge_limits(SearchOptions options, const shogi::SearchLimits& limits) {
    if (limits.depth_limit) {
        const auto requested = static_cast<std::uint64_t>(*limits.depth_limit);
        const int depth = requested > static_cast<std::uint64_t>(std::numeric_limits<int>::max())
                              ? std::numeric_limits<int>::max()
                              : static_cast<int>(requested);
        options.max_depth = std::min(options.max_depth, depth);
    }
    if (limits.node_limit) {
        const auto requested = static_cast<std::int64_t>(std::min<std::uint64_t>(
            *limits.node_limit, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())));
        options.node_limit = std::min(options.node_limit, requested);
    }
    if (limits.time_limit) {
        const auto requested = static_cast<std::int64_t>(limits.time_limit->count());
        options.time_limit_ms = options.time_limit_ms ? std::min(*options.time_limit_ms, requested) : requested;
    }
    return options;
}

// {
//   責務: [to_engine_result: αβ探索の結果を Engine の結果へ写す],
//   処理: [1: 最善手があれば手を入れ、無ければ Resign を入れる] [2: 評価値・深さ・ノード数を写す],
//   引数: [found: αβ探索の結果（変更しない）],
//   戻り値: [result: Engine の結果],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::SearchResult to_engine_result(const SearchResult& found) {
    shogi::SearchResult result;
    if (found.best_move)
        result.best_move = *found.best_move;
    else
        result.action = shogi::EngineAction::Resign;
    result.score_cp = found.score;
    result.nodes = found.nodes;
    result.depth = static_cast<unsigned>(std::max(found.depth_reached, 0));
    result.info = "alpha_beta_v2";
    return result;
}

} // namespace

AlphaBetaSearch::AlphaBetaSearch(const Evaluator& evaluator) : evaluator_(evaluator) {}

SearchResult AlphaBetaSearch::search(const Position& position, const SearchOptions& options) const {
    return run_search(evaluator_, position, options, nullptr);
}

SearchResult AlphaBetaSearch::search(const shogi::SearchRequest& request, const SearchOptions& options) const {
    // 履歴は読み取り専用で受け、探索の列として写す。末尾は根の局面と一致しなければならない。
    const auto& history = request.history.positions;
    if (history.empty())
        throw std::invalid_argument("search request history must not be empty");
    if (!shogi::detail::same_position(history.back(), request.position))
        throw std::invalid_argument("search request history must end at the searched position");

    std::vector<Position> sequence(history.begin(), history.end());
    return run_search(evaluator_, request.position, merge_limits(options, request.limits), &sequence);
}

AlphaBetaEngine::AlphaBetaEngine(const Evaluator& evaluator, SearchOptions options)
    : evaluator_(evaluator), options_(std::move(options)) {}

std::string AlphaBetaEngine::name() const {
    return "alpha_beta_v2";
}

shogi::SearchResult AlphaBetaEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    return to_engine_result(AlphaBetaSearch(evaluator_).search(position, merge_limits(options_, limits)));
}

bool AlphaBetaEngine::history_aware() const {
    return true;
}

shogi::SearchResult AlphaBetaEngine::search(const shogi::SearchRequest& request) {
    return to_engine_result(AlphaBetaSearch(evaluator_).search(request, options_));
}

} // namespace kadoka::alpha_beta
