#include "kadoka/mtdf/mtdf_search.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::mtdf {

namespace {

// 評価値の上下界を表す探索領域の外側の値（詰み点より1大きい）
constexpr int kInfinity = alpha_beta::kMateScore + 1;

// 詰みとして扱う評価値の下限（詰み点から最大1000手分の余裕を引いた値）（仮の値（#554））
constexpr int kMateBound = alpha_beta::kMateScore - 1000;

// 予算の確認間隔（ノード数）。この数ごとに時刻を確認する（仮の値（#554））
constexpr std::int64_t kClockCheckInterval = 1024;

// {
//   責務: [Bound: TTに保存した評価値の種類を表す],
//   補足: [Exact は正確な値、Lower は下限（fail-high）、Upper は上限（fail-low）]
// }
enum class Bound { Exact, Lower, Upper };

// {
//   責務: [TtEntry: 局面ごとに保存する探索結果（残り深さ・評価値の種類・値・最善手）を保持する],
//   フィールド: [depth: 保存した探索の残り深さ] [bound: 評価値の種類] [value: 詰み点を局面基準にした評価値]
//   [best: 保存時の最善手（順序付けに使う）]
// }
struct TtEntry {
    int depth = 0;
    Bound bound = Bound::Exact;
    int value = 0;
    std::optional<shogi::Move> best{};
};

// {
//   責務: [Context: 1回の search の間だけ使う探索の状態（予算・統計・TT）を保持する],
//   フィールド: [evaluator: 葉の評価関数（参照）] [node_limit: ノード数の上限] [deadline: 時間の期限（空なら時間制限なし）]
//   [cancel: 外部からの取消フラグ（nullptr なら取消なし）] [nodes: 探索したノード数] [tt_hits: TTの枝刈り回数]
//   [probes: 根の探索を呼んだ回数] [exhausted: 予算切れになったか] [tt: 局面キーごとの TtEntry],
//   補足: [search ごとに作り、探索器の間で共有しない]
// }
struct Context {
    const alpha_beta::Evaluator& evaluator;
    std::int64_t node_limit = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    const std::atomic<bool>* cancel = nullptr;
    std::uint64_t nodes = 0;
    std::uint64_t tt_hits = 0;
    std::uint64_t probes = 0;
    bool exhausted = false;
    std::unordered_map<std::string, TtEntry> tt{};
};

// {
//   責務: [RootResult: 根の探索の結果（評価値と最善手）を保持する],
//   フィールド: [value: 根の fail-soft の評価値] [best: 評価値を最大にした根の合法手（候補が無ければ空）]
// }
struct RootResult {
    int value = 0;
    std::optional<shogi::Move> best{};
};

// {
//   責務: [same_move: 2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる],
//   引数: [lhs: 比較する一方の指し手] [rhs: 比較するもう一方の指し手],
//   戻り値: [一致すれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const shogi::Move& lhs, const shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [order_moves: 合法手の並びで、指定された手（TTや前回の最善手）を先頭にする],
//   引数: [moves: 合法手の列] [first: 先頭にしたい手（空なら並びを変えない）],
//   戻り値: [ordered: 並べ替えた合法手の列],
//   処理: [1: first と一致する手を探す] [2: 見つかれば先頭へ回す],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<shogi::Move> order_moves(std::vector<shogi::Move> moves, const std::optional<shogi::Move>& first) {
    if (first) {
        const auto it =
            std::find_if(moves.begin(), moves.end(), [&](const shogi::Move& move) { return same_move(move, *first); });
        if (it != moves.end()) {
            std::rotate(moves.begin(), it, it + 1);
        }
    }
    return moves;
}

// {
//   責務: [to_tt: 詰み点を局面基準（その局面からの手数）の値に変える],
//   引数: [value: 探索中の評価値] [ply: 根からの手数],
//   戻り値: [stored: TTに保存する値],
//   処理: [1: 勝ちの詰み点なら ply を足す] [2: 負けの詰み点なら ply を引く] [3: それ以外はそのまま返す],
//   副作用: [なし],
//   エラー: [なし]
// }
int to_tt(int value, int ply) {
    if (value >= kMateBound) {
        return value + ply;
    }
    if (value <= -kMateBound) {
        return value - ply;
    }
    return value;
}

// {
//   責務: [from_tt: TTの局面基準の詰み点を、現在の根からの手数の値に戻す],
//   引数: [stored: TTに保存された値] [ply: 根からの手数],
//   戻り値: [value: 探索中で使う評価値],
//   処理: [1: 勝ちの詰み点なら ply を引く] [2: 負けの詰み点なら ply を足す] [3: それ以外はそのまま返す],
//   副作用: [なし],
//   エラー: [なし]
// }
int from_tt(int stored, int ply) {
    if (stored >= kMateBound) {
        return stored - ply;
    }
    if (stored <= -kMateBound) {
        return stored + ply;
    }
    return stored;
}

// {
//   責務: [enter_node: 1ノードに入れるか確かめ、入れるならノード数を数える],
//   引数: [ctx: 探索の状態],
//   戻り値: [入れればtrue。ノード上限または時間の期限に達していれば false（exhausted を立てる）],
//   処理: [1: 既に予算切れなら false] [2: 取消フラグが立っていれば切れにする] [3: ノード上限に達していれば切れにする]
//   [4: ノード数を1増やす] [5: 一定数ごとに期限を確認する],
//   副作用: [ctx.nodes と ctx.exhausted を変える],
//   エラー: [なし]
// }
bool enter_node(Context& ctx) {
    if (ctx.exhausted) {
        return false;
    }
    if (ctx.cancel && ctx.cancel->load(std::memory_order_relaxed)) {
        ctx.exhausted = true;
        return false;
    }
    if (static_cast<std::int64_t>(ctx.nodes) >= ctx.node_limit) {
        ctx.exhausted = true;
        return false;
    }
    ++ctx.nodes;
    if (ctx.deadline && static_cast<std::int64_t>(ctx.nodes) % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *ctx.deadline) {
        ctx.exhausted = true;
        return false;
    }
    return true;
}

// {
//   責務: [alphabeta: 根以外の局面を fail-soft のαβ（TT付き）で評価する],
//   処理: [1: ノードに入る] [2: 合法手が無ければ詰み（ply を織り込む）を返す] [3: 残り深さ0なら静的評価を返す]
//   [4: TTで十分な深さの結果があれば使う] [5: TTの最善手を先頭にして子を評価する] [6: 結果の種類を決めてTTに保存する],
//   引数: [position: 局面（変更しない）] [depth: 残り深さ] [alpha: 下限] [beta: 上限] [ply: 根からの手数] [ctx: 探索の状態],
//   戻り値: [score: 手番側の視点の評価値（fail-soft）。予算切れの時は値を使わない],
//   副作用: [ctx の統計・TTを変える],
//   エラー: [なし]
// }
int alphabeta(const shogi::Position& position, int depth, int alpha, int beta, int ply, Context& ctx) {
    if (!enter_node(ctx)) {
        return 0;
    }
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return ctx.evaluator.evaluate(position);
    }

    const std::string key = position.to_sfen();
    std::optional<shogi::Move> tt_move{};
    const auto found = ctx.tt.find(key);
    if (found != ctx.tt.end()) {
        const TtEntry& entry = found->second;
        tt_move = entry.best;
        if (entry.depth >= depth) {
            const int value = from_tt(entry.value, ply);
            const bool usable = entry.bound == Bound::Exact || (entry.bound == Bound::Lower && value >= beta) ||
                                (entry.bound == Bound::Upper && value <= alpha);
            if (usable) {
                ++ctx.tt_hits;
                return value;
            }
        }
    }

    const int alpha_original = alpha;
    int best = -alpha_beta::kMateScore - 1;
    std::optional<shogi::Move> best_move{};
    for (const auto& move : order_moves(moves, tt_move)) {
        const int score = -alphabeta(position.after_move(move), depth - 1, -beta, -alpha, ply + 1, ctx);
        if (ctx.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
            best_move = move;
        }
        if (best > alpha) {
            alpha = best;
        }
        if (alpha >= beta) {
            break;
        }
    }

    TtEntry entry;
    entry.depth = depth;
    entry.value = to_tt(best, ply);
    entry.best = best_move;
    if (best <= alpha_original) {
        entry.bound = Bound::Upper;
    } else if (best >= beta) {
        entry.bound = Bound::Lower;
    } else {
        entry.bound = Bound::Exact;
    }
    const auto existing = ctx.tt.find(key);
    if (existing == ctx.tt.end() || existing->second.depth <= depth) {
        ctx.tt[key] = entry;
    }
    return best;
}

// {
//   責務: [root_search: 根の局面を fail-soft のαβで評価し、評価値を最大にする根の合法手を求める],
//   処理: [1: 探索回数を1増やす] [2: ノードに入る] [3: 合法手を hint 優先で並べる] [4: 各子を alphabeta で評価して最大を取る] [5: βに達したら打ち切る],
//   引数: [position: 根の局面（変更しない）] [depth: 残り深さ] [alpha: 下限] [beta: 上限] [hint: 先に試す手（空なら無し）] [ctx: 探索の状態],
//   戻り値: [result: 評価値と最善手。予算切れの時は値を使わない],
//   副作用: [ctx の統計・TTを変える],
//   エラー: [なし]
// }
RootResult root_search(const shogi::Position& position, int depth, int alpha, int beta,
                       const std::optional<shogi::Move>& hint, Context& ctx) {
    RootResult result;
    ++ctx.probes;
    if (!enter_node(ctx)) {
        return result;
    }
    const auto moves = shogi::generate_legal_moves(position);
    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : order_moves(moves, hint)) {
        const int score = -alphabeta(position.after_move(move), depth - 1, -beta, -alpha, 1, ctx);
        if (ctx.exhausted) {
            return RootResult{};
        }
        if (score > best) {
            best = score;
            result.best = move;
        }
        if (best > alpha) {
            alpha = best;
        }
        if (alpha >= beta) {
            break;
        }
    }
    result.value = best;
    return result;
}

// {
//   責務: [mtdf_pass: 1つの残り深さについて MTD(f) で評価値を収束させ、根の最善手を確定する],
//   処理: [1: 上界と下界を広く置く] [2: 下界に等しければ1大きい βでゼロ幅探索する] [3: 結果が β未満なら上界、以上なら下界を更新する]
//   [4: 上界と下界が一致するまで繰り返す] [5: 収束値の周りの窓で根を再探索して最善手を得る],
//   引数: [position: 根の局面] [depth: 残り深さ] [guess: 初期推定の評価値（前の深さの値）] [hint: 前の深さの最善手] [ctx: 探索の状態],
//   戻り値: [result: 評価値と最善手。予算切れの時は空],
//   副作用: [ctx の統計・TTを変える],
//   エラー: [収束値の再探索が一致しない時は logic_error（探索の不具合）]
// }
std::optional<RootResult> mtdf_pass(const shogi::Position& position, int depth, int guess,
                                    const std::optional<shogi::Move>& hint, Context& ctx) {
    int g = guess;
    int lower = -kInfinity;
    int upper = kInfinity;
    while (lower < upper) {
        const int beta = (g == lower) ? g + 1 : g;
        const RootResult probe = root_search(position, depth, beta - 1, beta, hint, ctx);
        if (ctx.exhausted) {
            return std::nullopt;
        }
        g = probe.value;
        if (g < beta) {
            upper = g;
        } else {
            lower = g;
        }
    }

    const RootResult exact = root_search(position, depth, g - 1, g + 1, hint, ctx);
    if (ctx.exhausted) {
        return std::nullopt;
    }
    if (exact.value != g || !exact.best) {
        throw std::logic_error("MTD(f) の収束値と根の再探索の値が一致しません");
    }
    RootResult result;
    result.value = g;
    result.best = exact.best;
    return result;
}

} // namespace

// {
//   責務: [MtdfSearch: 評価関数を参照して探索器を作る],
//   引数: [evaluator: 葉の評価に使う評価関数（探索器の寿命の間に尽きないこと）],
//   戻り値: [search: 作った探索器],
//   副作用: [なし],
//   エラー: [なし]
// }
MtdfSearch::MtdfSearch(const alpha_beta::Evaluator& evaluator) : evaluator_(evaluator) {}

// {
//   責務: [search: 局面の最善手と評価値を MTD(f) で求める],
//   処理: [1: 設定を検証する] [2: 合法手が無ければ詰み相当を返す] [3: 深さ1から順に mtdf_pass で収束させる]
//   [4: 予算切れ（時間・ノード・取消）の深さは捨てて前の深さの結果を使う] [5: 完了が無ければ先頭の合法手（1手先の静的評価つき）を返す],
//   引数: [position: 探索する局面（変更しない）] [options: 探索の設定],
//   戻り値: [result: 最善手・評価値・完了した深さ・ノード数・TT命中数],
//   副作用: [なし（局面は変更しない）。評価関数を呼ぶ],
//   エラー: [max_depth・node_limit・time_limit_ms（指定時）が0以下ならinvalid_argument]
// }
MtdfResult MtdfSearch::search(const shogi::Position& position, const MtdfOptions& options) const {
    if (options.max_depth < 1) {
        throw std::invalid_argument("max_depth must be at least 1");
    }
    if (options.node_limit < 1) {
        throw std::invalid_argument("node_limit must be at least 1");
    }
    if (options.time_limit_ms && *options.time_limit_ms < 1) {
        throw std::invalid_argument("time_limit_ms must be at least 1 when set");
    }

    MtdfResult result;
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.score = -alpha_beta::kMateScore;
        return result;
    }

    Context ctx{evaluator_, options.node_limit, std::nullopt, options.cancel, 0, 0, 0, false, {}};
    if (options.time_limit_ms) {
        ctx.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(*options.time_limit_ms);
    }

    int guess = 0;
    std::optional<shogi::Move> hint{};
    for (int depth = 1; depth <= options.max_depth; ++depth) {
        const auto pass = mtdf_pass(position, depth, guess, hint, ctx);
        if (!pass) {
            break;
        }
        result.best_move = pass->best;
        result.score = pass->value;
        result.depth_reached = depth;
        guess = pass->value;
        hint = pass->best;
    }

    result.nodes = ctx.nodes;
    result.tt_hits = ctx.tt_hits;
    result.probes = ctx.probes;
    if (!result.best_move) {
        const shogi::Move& first = moves.front();
        result.best_move = first;
        result.score = -evaluator_.evaluate(position.after_move(first));
    }
    return result;
}

} // namespace kadoka::mtdf
