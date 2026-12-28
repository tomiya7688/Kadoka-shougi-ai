#include "kadoka/mtdf/mtdf_search.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kadoka::mtdf {

namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 探索窓の番兵。詰み点（約100万）と手数の差より大きい値にする。
constexpr int kInfinity = 2000000;

// 詰みとみなす境界。詰み点から手数（1000手まで）を引いた値より大きい（小さい）値を詰みの評価とする。
constexpr int kMateBorder = alpha_beta::kMateScore - 1000;

// 時刻を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない。
constexpr std::uint64_t kClockCheckInterval = 16; // 暫定値 #554

// 持ち駒にできる駒種（歩・香・桂・銀・金・角・飛）。
constexpr std::array<PieceType, 7> kHandTypes{PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                              PieceType::Gold, PieceType::Bishop, PieceType::Rook};

// {
//   責務: [Bound: 置換表の値が真の値のどの境界かを表す],
//   処理: [Exact: 真の値そのもの] [Lower: 真の値以上] [Upper: 真の値以下]
// }
enum class Bound : std::uint8_t {
    Exact,
    Lower,
    Upper,
};

// {
//   責務: [TtEntry: 置換表の1項目（局面の値・残りの深さ・境界・最善手）を保持する],
//   フィールド: [score: 値（ply に依らない形。詰みは根からの手数を除いた値）] [depth: 残りの深さ]
//   [bound: 値の境界] [best: 探索で最善だった手（無ければ空）]
// }
struct TtEntry {
    int score = 0;
    int depth = 0;
    Bound bound = Bound::Exact;
    std::optional<Move> best{};
};

// {
//   責務: [SearchState: 1回の探索で共有するノード数・打ち切り・置換表の状態を保持する],
//   フィールド: [evaluator: 葉の評価関数] [node_limit: ノード数の上限] [nodes: 訪問したノード数の合計]
//   [aborted: 期限・上限で結果を捨てる状態になったか] [deadline: 時間上限の時刻（空なら時間制限なし）]
//   [zero_window_searches: 根の窓探索の回数] [use_tt: 置換表を使うか] [tt_max_entries: 置換表の項目数の上限] [tt: 置換表]
//   [cancel: 取り消しフラグ（空なら取り消しなし）] [check_repetition: 今の反復の深さで千日手が起こり得るので判定するか]
//   [line: 対局の局面列と探索の経路（check_repetition の時だけ末尾を足し引きする）]
// }
struct SearchState {
    const alpha_beta::Evaluator& evaluator;
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    bool aborted = false;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    std::uint64_t zero_window_searches = 0;
    bool use_tt = true;
    std::size_t tt_max_entries = 0;
    std::unordered_map<std::string, TtEntry> tt{};
    const std::atomic<bool>* cancel = nullptr;
    bool check_repetition = false;
    std::vector<Position> line{};
};

// {
//   責務: [RootOutcome: 根の1回の探索の結果（値と、窓の上端を超えた時の手）を保持する],
//   フィールド: [value: 根の値（fail-soft）] [move: 値を更新した手（fail-high の時は窓を超えた手）]
// }
struct RootOutcome {
    int value = 0;
    std::optional<Move> move{};
};

// {
//   責務: [DepthOutcome: 1つの深さのMTD(f)の結果を保持する],
//   フィールド: [value: 収束した値] [move: 最善手] [complete: 期限・上限に当たらず完了したか]
// }
struct DepthOutcome {
    int value = 0;
    std::optional<Move> move{};
    bool complete = false;
};

// {
//   責務: [enter_node: 新しいノードを1つ数える。上限・期限に達していれば打ち切りにする],
//   処理: [1: 既に打ち切りか取り消し済みなら偽を返す] [2: ノード数が上限以上なら打ち切りにして偽を返す] [3: ノード数を1増やす]
//   [4: 一定間隔で時刻を確認し、期限を過ぎていれば打ち切りにして偽を返す] [5: そうでなければ真を返す],
//   引数: [state: 探索の状態（変更される）],
//   戻り値: [entered: ノードに入れたならtrue],
//   副作用: [ノード数または打ち切りの状態が変わる],
//   エラー: [なし]
// }
bool enter_node(SearchState& state) {
    if (state.aborted) {
        return false;
    }
    if (state.nodes >= state.node_limit || (state.cancel != nullptr && state.cancel->load())) {
        state.aborted = true;
        return false;
    }
    ++state.nodes;
    if (state.deadline && state.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *state.deadline) {
        state.aborted = true;
        return false;
    }
    return true;
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 移動元・移動先・打つ駒・成りが全て同じならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [order_moves: 手の順序を決める（置換表や前の深さの最善手を先頭、取る手は取る駒の種類の大きい順、その他は生成順）],
//   処理: [1: first と一致する手を最優先にする] [2: 取る駒の種類が大きい順に並べる] [3: 同順位は生成順のまま保つ],
//   引数: [position: 指す前の局面] [moves: 並べ替える手（変更される）] [first: 優先する手（無ければ空）],
//   戻り値: [],
//   副作用: [movesの順序が変わる],
//   エラー: [なし]
// }
void order_moves(const Position& position, std::vector<Move>& moves, const std::optional<Move>& first) {
    const auto key_of = [&](const Move& move) {
        const bool is_first = first.has_value() && same_move(move, *first);
        const auto& target = position.at(move.to);
        const int captured = target.empty() ? 0 : static_cast<int>(target.type);
        return std::pair<bool, int>{is_first, captured};
    };
    std::stable_sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
        const auto ka = key_of(a);
        const auto kb = key_of(b);
        if (ka.first != kb.first) {
            return ka.first;
        }
        return ka.second > kb.second;
    });
}

// {
//   責務: [make_key: 局面を置換表の鍵にする（盤・持ち駒・手番の全てを1対1に符号化する）],
//   処理: [1: 81マスの駒の種類と色を1バイトずつ並べる] [2: 両色の持ち駒の枚数を並べる] [3: 手番を並べる],
//   引数: [position: 鍵にする局面（変更しない）],
//   戻り値: [key: 局面の鍵。手数と履歴は含めない],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string make_key(const Position& position) {
    std::string key;
    key.reserve(81 + 2 * kHandTypes.size() + 1);
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const auto& piece = position.at(Square{file, rank});
            if (piece.empty()) {
                key.push_back('\0');
                continue;
            }
            const int color_bit = piece.color == Color::White ? 16 : 0;
            key.push_back(static_cast<char>(static_cast<int>(piece.type) + color_bit));
        }
    }
    for (const Color color : {Color::Black, Color::White}) {
        for (const PieceType type : kHandTypes) {
            key.push_back(static_cast<char>(position.hand_count(color, type)));
        }
    }
    key.push_back(position.side_to_move() == Color::Black ? '\0' : '\1');
    return key;
}

// {
//   責務: [to_tt_score: 根からの手数に依る詰みの値を、置換表に入れる形（節点からの距離）に変える],
//   処理: [1: 勝ちの詰みは手数を足す] [2: 負けの詰みは手数を引く] [3: 詰み以外はそのまま返す],
//   引数: [score: 探索の値（手番側の視点）] [ply: 根からの手数],
//   戻り値: [stored: 置換表に入れる値],
//   副作用: [なし],
//   エラー: [なし]
// }
int to_tt_score(const int score, const int ply) {
    if (score >= kMateBorder) {
        return score + ply;
    }
    if (score <= -kMateBorder) {
        return score - ply;
    }
    return score;
}

// {
//   責務: [from_tt_score: 置換表の値を、今の節点の根からの手数に合わせて戻す],
//   処理: [1: 勝ちの詰みは手数を引く] [2: 負けの詰みは手数を足す] [3: 詰み以外はそのまま返す],
//   引数: [stored: 置換表の値] [ply: 根からの手数],
//   戻り値: [score: 今の節点の探索の値（手番側の視点）],
//   副作用: [なし],
//   エラー: [なし]
// }
int from_tt_score(const int stored, const int ply) {
    if (stored >= kMateBorder) {
        return stored - ply;
    }
    if (stored <= -kMateBorder) {
        return stored + ply;
    }
    return stored;
}

// {
//   責務: [store_entry: 置換表に局面の結果を書く（満杯なら新しい局面は入れない。同じ局面は深い結果で上書きする）],
//   処理: [1: 鍵が無く満杯なら何もしない] [2: 鍵が無ければ入れる] [3: 既にあれば残りの深さが同じか深い時だけ上書きする],
//   引数: [state: 探索の状態（変更される）] [key: 局面の鍵] [entry: 書く項目],
//   戻り値: [],
//   副作用: [置換表の項目が増減する],
//   エラー: [なし]
// }
void store_entry(SearchState& state, const std::string& key, const TtEntry& entry) {
    const auto it = state.tt.find(key);
    if (it == state.tt.end()) {
        if (state.tt.size() < state.tt_max_entries) {
            state.tt.emplace(key, entry);
        }
        return;
    }
    if (it->second.depth <= entry.depth) {
        it->second = entry;
    }
}

int search_child(const Position& child, int depth, int alpha, int beta, int ply, SearchState& state);

// {
//   責務: [repetition_score: 経路末尾の局面が千日手なら、手番側の視点の値を返す],
//   処理: [1: Core の千日手判定を呼ぶ] [2: 引き分けは0、連続王手の反則側が手番なら負けの詰み点、相手なら勝ちの詰み点にする],
//   引数: [line: 対局の局面列と経路（末尾が判定する局面）] [ply: 根からの手数],
//   戻り値: [score: 千日手なら値、そうでなければ空],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<int> repetition_score(const std::vector<Position>& line, const int ply) {
    const shogi::RepetitionStatus status = shogi::adjudicate_repetition(line).status;
    if (status == shogi::RepetitionStatus::None) {
        return std::nullopt;
    }
    if (status == shogi::RepetitionStatus::Draw) {
        return 0;
    }
    const Color loser = status == shogi::RepetitionStatus::BlackLosesPerpetualCheck ? Color::Black : Color::White;
    const int mate = alpha_beta::kMateScore - ply;
    return line.back().side_to_move() == loser ? -mate : mate;
}

// {
//   責務: [max_occurrences: 対局の局面列で、同じ局面（盤・持ち駒・手番）が現れた回数の最大を求める],
//   引数: [history: 対局の局面列],
//   戻り値: [count: 最大の回数（空なら0）],
//   処理: [1: 局面の鍵ごとに数え、最大を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
int max_occurrences(std::span<const Position> history) {
    std::unordered_map<std::string, int> counts;
    int most = 0;
    for (const Position& position : history) {
        most = std::max(most, ++counts[make_key(position)]);
    }
    return most;
}

// {
//   責務: [repetition_reachable: 指定の深さの探索の中で、同じ局面の4回目が起こり得るかを判定する],
//   処理: [1: 同じ局面が再び現れるには4手以上かかるので、足りない回数が k なら 4*(k-1)+1 手以上が必要とする],
//   引数: [most: 対局の局面列での出現回数の最大（0は履歴なし）] [depth: 探索の深さ],
//   戻り値: [reachable: 起こり得るなら true（起こり得ない時は、値が履歴に依らない）],
//   副作用: [なし],
//   エラー: [なし]
// }
bool repetition_reachable(const int most, const int depth) {
    return most > 0 && depth >= 4 * (3 - std::min(most, 3)) + 1;
}

// {
//   責務: [alphabeta: 零窓も含む fail-soft のネガマックス αβ を、置換表つきで評価する],
//   処理: [1: 節点を数える] [2: 合法手が無ければ詰み点] [2.5: 千日手が起こり得る探索なら Core の判定を使う] [3: 残り深さ0なら評価関数の値]
//   [4: 同じ残り深さの置換表の項目が境界を満たせばその値を返す（千日手を判定する探索では値を使わず、手の順序だけに使う）] [5: 手を並べ、窓を超えたら打ち切る（fail-soft）]
//   [6: 窓の外で打ち切った時と、窓の中の値の時で境界を決めて置換表に書く],
//   引数: [position: 局面] [depth: 残りの深さ] [alpha: 下限] [beta: 上限] [ply: 根からの手数] [state: 探索の状態],
//   戻り値: [score: 手番側の視点の値（窓の外なら境界の値。打ち切りの時は値が無意味で state.aborted を見る）],
//   副作用: [探索状態・置換表が変わる],
//   エラー: [なし]
// }
int alphabeta(const Position& position, const int depth, const int alpha, const int beta, const int ply,
              SearchState& state) {
    if (!enter_node(state)) {
        return 0;
    }
    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (state.check_repetition) {
        if (const auto score = repetition_score(state.line, ply)) {
            return *score;
        }
    }
    if (depth <= 0) {
        return state.evaluator.evaluate(position);
    }

    std::string key;
    std::optional<Move> tt_move{};
    if (state.use_tt) {
        key = make_key(position);
        const auto it = state.tt.find(key);
        if (it != state.tt.end()) {
            tt_move = it->second.best;
            // 残りの深さが同じ項目だけ使う。深い項目を使うと、根の値が通常の固定深さの探索と変わるため
            if (!state.check_repetition && it->second.depth == depth) {
                const int value = from_tt_score(it->second.score, ply);
                const Bound bound = it->second.bound;
                if (bound == Bound::Exact || (bound == Bound::Lower && value >= beta) ||
                    (bound == Bound::Upper && value <= alpha)) {
                    return value;
                }
            }
        }
    }

    order_moves(position, moves, tt_move);
    int best = -kInfinity;
    std::optional<Move> best_move{};
    int raised = alpha;
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        const int score = search_child(child, depth - 1, raised, beta, ply + 1, state);
        if (state.aborted) {
            return 0;
        }
        if (score > best) {
            best = score;
            best_move = move;
        }
        if (best > raised) {
            raised = best;
        }
        if (raised >= beta) {
            break;
        }
    }

    if (state.use_tt) {
        Bound bound = Bound::Exact;
        if (best <= alpha) {
            bound = Bound::Upper;
        } else if (best >= beta) {
            bound = Bound::Lower;
        }
        store_entry(state, key, TtEntry{to_tt_score(best, ply), depth, bound, best_move});
    }
    return best;
}

// {
//   責務: [search_child: 1手指した局面を、千日手の経路を保ちながら αβ で評価する],
//   処理: [1: 判定する探索なら経路に局面を足す] [2: 符号を反転した窓で探索する] [3: 経路を戻す],
//   引数: [child: 指した後の局面] [depth: 子の残りの深さ] [alpha: 親の下限] [beta: 親の上限] [ply: 子の根からの手数] [state: 探索の状態],
//   戻り値: [score: 親の手番側の視点の値],
//   副作用: [探索状態・置換表が変わる],
//   エラー: [なし]
// }
int search_child(const Position& child, const int depth, const int alpha, const int beta, const int ply,
                 SearchState& state) {
    if (state.check_repetition) {
        state.line.push_back(child);
    }
    const int score = -alphabeta(child, depth, -beta, -alpha, ply, state);
    if (state.check_repetition) {
        state.line.pop_back();
    }
    return score;
}

// {
//   責務: [search_root: 根の手を零窓（または窓）で探索し、窓の上端を超えた手か最善の手を返す],
//   処理: [1: 先頭に優先手を置いて手を並べる] [2: 各手の値を fail-soft で求め、最善を残す] [3: 窓の上端に達したら打ち切る]
//   [4: 打ち切りが起きたら結果は捨てる],
//   引数: [position: 根の局面] [root_moves: 根の合法手（空でない）] [depth: 残りの深さ] [alpha: 下限] [beta: 上限]
//   [first: 優先する手（無ければ空）] [state: 探索の状態],
//   戻り値: [outcome: 値と手。打ち切りの時は意味が無い],
//   副作用: [探索状態・置換表が変わる],
//   エラー: [なし]
// }
RootOutcome search_root(const Position& position, const std::vector<Move>& root_moves, const int depth, const int alpha,
                        const int beta, const std::optional<Move>& first, SearchState& state) {
    auto moves = root_moves;
    order_moves(position, moves, first);
    RootOutcome outcome;
    int best = -kInfinity;
    int raised = alpha;
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        const int score = search_child(child, depth - 1, raised, beta, 1, state);
        if (state.aborted) {
            return RootOutcome{};
        }
        if (score > best) {
            best = score;
            outcome.move = move;
        }
        if (best > raised) {
            raised = best;
        }
        if (raised >= beta) {
            break;
        }
    }
    outcome.value = best;
    return outcome;
}

// {
//   責務: [search_depth: 1つの深さの値を MTD(f) で収束させ、最善手を求める],
//   処理: [1: 初期推定 g を起点に、下界と上界を狭める] [2: g が下界と同じなら beta を1つ上げる]
//   [3: 零窓で根を探索し、beta 未満なら上界、以上なら下界と最善手を更新する] [4: 下界と上界が交わったら収束とする]
//   [5: 打ち切りが起きたら完了していない結果を返す],
//   引数: [position: 根の局面] [root_moves: 根の合法手] [depth: 探索する深さ] [guess: 初期推定の値]
//   [first: 優先する手（前の深さの最善手。無ければ空）] [state: 探索の状態],
//   戻り値: [outcome: 収束した値・最善手・完了の有無],
//   副作用: [探索状態・置換表が変わる],
//   エラー: [なし]
// }
DepthOutcome search_depth(const Position& position, const std::vector<Move>& root_moves, const int depth,
                          const int guess, const std::optional<Move>& first, SearchState& state) {
    int g = guess;
    int lower = -kInfinity;
    int upper = kInfinity;
    std::optional<Move> best_move{};
    while (lower < upper) {
        const int beta = g == lower ? g + 1 : g;
        ++state.zero_window_searches;
        const RootOutcome outcome =
            search_root(position, root_moves, depth, beta - 1, beta, best_move ? best_move : first, state);
        if (state.aborted) {
            return DepthOutcome{g, best_move, false};
        }
        g = outcome.value;
        if (g < beta) {
            upper = g;
        } else {
            lower = g;
            best_move = outcome.move;
        }
    }
    // 下界が更新されていれば、その時の手が収束した値を与える。念のため合法手の先頭を残す。
    if (!best_move) {
        best_move = root_moves.front();
    }
    return DepthOutcome{g, best_move, true};
}

// {
//   責務: [search_aspiration: 1つの深さの値を、前の値の周りの窓で求める（MTD(f)の対照）],
//   処理: [1: guess の前後 window の窓で根を探索する] [2: 下に外れたら下端を、上に外れたら上端を開いて再探索する] [3: 窓の中の値を収束値にする],
//   引数: [position: 根の局面] [root_moves: 根の合法手] [depth: 深さ] [guess: 窓の中心] [window: 窓の半幅] [first: 優先する手] [state: 探索の状態],
//   戻り値: [outcome: 値・最善手・完了の有無],
//   副作用: [探索状態・置換表が変わる],
//   エラー: [なし]
// }
DepthOutcome search_aspiration(const Position& position, const std::vector<Move>& root_moves, const int depth,
                               const int guess, const int window, const std::optional<Move>& first,
                               SearchState& state) {
    int alpha = std::max(-kInfinity, guess - std::min(window, kInfinity));
    int beta = std::min(kInfinity, guess + std::min(window, kInfinity));
    while (true) {
        ++state.zero_window_searches;
        const RootOutcome outcome = search_root(position, root_moves, depth, alpha, beta, first, state);
        if (state.aborted) {
            return DepthOutcome{guess, std::nullopt, false};
        }
        if (outcome.value <= alpha && alpha > -kInfinity) {
            alpha = -kInfinity;
        } else if (outcome.value >= beta && beta < kInfinity) {
            beta = kInfinity;
        } else {
            return DepthOutcome{outcome.value, outcome.move, true};
        }
    }
}

// {
//   責務: [validate: 探索の設定と局面列の整合を検証する],
//   引数: [position: 探索する局面] [options: 探索の設定],
//   戻り値: [なし],
//   処理: [1: 範囲外の数値を拒否する] [2: history の末尾が position と違えば拒否する],
//   副作用: [なし],
//   エラー: [不正なら std::invalid_argument]
// }
void validate(const Position& position, const MtdfOptions& options) {
    if (options.max_depth <= 0) {
        throw std::invalid_argument("max_depth must be 1 or more");
    }
    if (options.node_limit == 0) {
        throw std::invalid_argument("node_limit must be 1 or more");
    }
    if (options.time_limit && options.time_limit->count() <= 0) {
        throw std::invalid_argument("time_limit must be 1 ms or more");
    }
    if (options.use_transposition_table && options.tt_max_entries == 0) {
        throw std::invalid_argument("tt_max_entries must be 1 or more when the table is used");
    }
    if (options.driver == Driver::Aspiration && options.aspiration_window <= 0) {
        throw std::invalid_argument("aspiration_window must be 1 or more");
    }
    if (!options.history.empty() && make_key(options.history.back()) != make_key(position)) {
        throw std::invalid_argument("history must end at the searched position");
    }
}

// {
//   責務: [make_state: 設定から探索の状態を作る],
//   引数: [evaluator: 葉の評価関数] [options: 探索の設定],
//   戻り値: [state: ノード数0の探索の状態],
//   処理: [1: 上限・置換表・取り消し・期限を写す] [2: 局面列を経路の起点にする],
//   副作用: [なし],
//   エラー: [なし]
// }
SearchState make_state(const alpha_beta::Evaluator& evaluator, const MtdfOptions& options) {
    SearchState state{evaluator};
    state.node_limit = options.node_limit;
    state.use_tt = options.use_transposition_table;
    state.tt_max_entries = options.tt_max_entries;
    state.cancel = options.cancel;
    state.line.assign(options.history.begin(), options.history.end());
    if (options.time_limit) {
        state.deadline = std::chrono::steady_clock::now() + *options.time_limit;
    }
    return state;
}

} // namespace

// {
//   責務: [MtdfSearch: 評価関数を参照して探索器を作る],
//   引数: [evaluator: 葉の評価に使う評価関数（呼び出し中に寿命が尽きないこと）],
//   戻り値: [search: 作った探索器],
//   副作用: [なし],
//   エラー: [なし]
// }
MtdfSearch::MtdfSearch(const alpha_beta::Evaluator& evaluator) : evaluator_(evaluator) {}

// {
//   責務: [search: 局面の最善手と評価値を MTD(f) で求める],
//   処理: [1: 設定を検証する] [2: 合法手を生成し、無ければ詰み点を返す。根が千日手なら手を返さない] [3: 深さ1から順に search_depth で値を求める]
//   [4: 打ち切りになった深さは捨て、最後に完了した深さの結果を返す] [5: 深さ1も完了しなければ合法手の先頭と静的評価を返す],
//   引数: [position: 探索する局面（変更しない）] [options: 探索の設定],
//   戻り値: [result: 最善手・評価値・完了した深さ・ノード数・零窓探索の回数・途中終了の有無],
//   副作用: [なし（局面は変更しない）],
//   エラー: [max_depth・node_limit が0以下、time_limit が0以下、または tt_max_entries が0で置換表を使う時、aspiration_window が0以下、history の末尾が不一致なら std::invalid_argument]
// }
MtdfResult MtdfSearch::search(const Position& position, const MtdfOptions& options) const {
    validate(position, options);
    SearchState state = make_state(evaluator_, options);
    // 根も1ノードとして数える。上限が1以上なので必ず入れる。
    state.nodes = 1;

    MtdfResult result;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        result.score = -alpha_beta::kMateScore;
        result.nodes = state.nodes;
        return result;
    }

    const int most = max_occurrences(options.history);
    // 根が既に千日手なら対局は終わっている。手は返さない
    if (repetition_reachable(most, 1) && !state.line.empty()) {
        if (const auto score = repetition_score(state.line, 0)) {
            result.score = *score;
            result.nodes = state.nodes;
            return result;
        }
    }

    // 深さ1も完了しなかった時の結果（合法手の先頭と静的評価）
    const int static_score = evaluator_.evaluate(position);
    result.best_move = root_moves.front();
    result.score = static_score;

    int guess = static_score;
    std::optional<Move> first{};
    for (int depth = 1; depth <= options.max_depth; ++depth) {
        state.check_repetition = repetition_reachable(most, depth);
        const DepthOutcome outcome =
            options.driver == Driver::Mtdf
                ? search_depth(position, root_moves, depth, guess, first, state)
                : search_aspiration(position, root_moves, depth, guess, options.aspiration_window, first, state);
        if (!outcome.complete) {
            result.stopped = true;
            break;
        }
        result.best_move = outcome.move;
        result.score = outcome.value;
        result.depth_reached = depth;
        first = outcome.move;
        // 次の深さの初期推定。使わない設定なら毎回、静的評価を初期推定にする
        guess = options.use_previous_guess ? outcome.value : static_score;
    }
    result.nodes = state.nodes;
    result.zero_window_searches = state.zero_window_searches;
    result.tt_entries = state.tt.size();
    return result;
}

// {
//   責務: [probe: 零窓の fail-soft αβ を1回だけ行う],
//   処理: [1: 設定を検証する] [2: 千日手が起こり得るかを決めて根を探索する],
//   引数: [position: 局面] [depth: 深さ] [beta: 窓の上端] [options: 探索の設定],
//   戻り値: [value: 境界の値。打ち切り・合法手なしは空],
//   副作用: [なし],
//   エラー: [設定が不正、または depth が0以下なら std::invalid_argument]
// }
std::optional<int> MtdfSearch::probe(const Position& position, const int depth, const int beta,
                                     const MtdfOptions& options) const {
    validate(position, options);
    if (depth <= 0) {
        throw std::invalid_argument("depth must be 1 or more");
    }
    SearchState state = make_state(evaluator_, options);
    state.check_repetition = repetition_reachable(max_occurrences(options.history), depth);
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        return std::nullopt;
    }
    const RootOutcome outcome = search_root(position, root_moves, depth, beta - 1, beta, std::nullopt, state);
    if (state.aborted) {
        return std::nullopt;
    }
    return outcome.value;
}

} // namespace kadoka::mtdf
