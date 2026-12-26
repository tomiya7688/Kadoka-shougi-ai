#include "kadoka/pure_candidates/pure_candidates.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::pure_candidates {

namespace {

// 探索の無限大と詰みの値（cp）。駒価値の総和より十分大きい固定値（#493 の初期値）
constexpr std::int32_t kInfinity = 1000000000;
constexpr std::int32_t kMateScore = 1000000;

/*
{
  "責務": { "piece_value": "駒の種類ごとの固定の価値（cp）を返す" },
  "処理": ["歩100・香300・桂400・銀500・金600・角800・飛1000、成駒は金と同じ600、馬1000・竜1300、玉0"],
  "引数": { "type": "駒の種類" },
  "戻り値": { "value": "駒の価値（cp）" },
  "補足": ["固定の表であり、学習や調整はしない（個別 Issue 未定のため #493 の初期値）"]
}
*/
std::int32_t piece_value(PieceType type) {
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
        return 1300;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

/*
{
  "責務": { "hand_piece_types": "持ち駒にできる駒の種類（成らない駒）を返す" },
  "戻り値": { "types": "歩・香・桂・銀・金・角・飛の順の種類" }
}
*/
const std::vector<PieceType>& hand_piece_types() {
    static const std::vector<PieceType> types{PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                              PieceType::Gold, PieceType::Bishop, PieceType::Rook};
    return types;
}

/*
{
  "責務": { "side_material": "指定した手番の盤上と持ち駒の価値の合計（cp）を返す" },
  "処理": [
    "盤上の駒のうち指定した色の駒を価値で合計する",
    "持ち駒は種類ごとの枚数に価値を掛けて合計する"
  ],
  "引数": {
    "position": "評価する局面",
    "color": "合計する手番"
  },
  "戻り値": { "total": "指定した色の駒価値の合計（cp）" }
}
*/
std::int32_t side_material(const Position& position, Color color) {
    std::int32_t total = 0;
    for (const Piece& piece : position.board()) {
        if (piece.empty() || piece.color != color) {
            continue;
        }
        total += piece_value(piece.type);
    }
    for (PieceType type : hand_piece_types()) {
        total += static_cast<std::int32_t>(position.hand_count(color, type)) * piece_value(type);
    }
    return total;
}

/*
{
  "責務": { "make_result": "探索結果を組み立てる" },
  "引数": {
    "move": "選んだ手",
    "score_cp": "評価値（cp）",
    "nodes": "節点数",
    "depth": "深さ",
    "info": "診断用の文字列"
  },
  "戻り値": { "result": "Engine へ返す探索結果（action は Move）" }
}
*/
SearchResult make_result(const Move& move, std::int32_t score_cp, std::uint64_t nodes, unsigned depth,
                         std::string info) {
    SearchResult result;
    result.best_move = move;
    result.score_cp = score_cp;
    result.nodes = nodes;
    result.depth = depth;
    result.info = std::move(info);
    return result;
}

/*
{
  "責務": { "no_move_result": "合法手が無いときの結果を組み立てる（best_move は空のまま）" },
  "引数": { "name": "Engine の識別子" },
  "戻り値": { "result": "停止理由 no_legal_moves を含む探索結果" }
}
*/
SearchResult no_move_result(const std::string& name) {
    return make_result(Move{}, 0, 0, 0, name + " stop=no_legal_moves");
}

/*
{
  "責務": { "terminal_value": "終端の局面を、手番側から見た評価（cp）で返す" },
  "処理": ["終局の局面は手番側の負けとして -kMateScore を返す（詰みも合法手なしも同じ扱い）"],
  "引数": { "position": "終端と判定された局面" },
  "戻り値": { "value": "手番側から見た評価値（cp）" }
}
*/
std::int32_t terminal_value() {
    return -kMateScore;
}

/*
{
  "責務": { "negamax_search": "固定深さの negamax（αβ 枝刈りの有無を選べる）で局面の評価を返す" },
  "処理": [
    "終端は手番側の負けとして評価する。深さ 0 は静的評価を返す",
    "合法手を列挙して子局面を負の評価で比べ、最大を返す",
    "use_pruning が真なら、窓（alpha, beta）を超えた時点で打ち切る（fail-soft）"
  ],
  "引数": {
    "position": "評価する局面",
    "depth": "残りの深さ",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "use_pruning": "αβ 枝刈りを使うか",
    "nodes": "訪問した節点数の集計先（呼ばれるたびに増える）"
  },
  "戻り値": { "value": "手番側から見た評価値（cp）" },
  "副作用": { "nodes": "節点数を増やす" }
}
*/
std::int32_t negamax_search(const Position& position, unsigned depth, std::int32_t alpha, std::int32_t beta,
                            bool use_pruning, std::uint64_t& nodes) {
    ++nodes;
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_value();
    }
    if (depth == 0) {
        return static_evaluate(position);
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return terminal_value();
    }
    std::int32_t best = -kInfinity;
    for (const Move& move : moves) {
        const std::int32_t child_alpha = use_pruning ? -beta : -kInfinity;
        const std::int32_t child_beta = use_pruning ? -std::max(alpha, best) : kInfinity;
        const std::int32_t value =
            -negamax_search(position.after_move(move), depth - 1, child_alpha, child_beta, use_pruning, nodes);
        if (value > best) {
            best = value;
        }
        if (use_pruning) {
            alpha = std::max(alpha, best);
            if (alpha >= beta) {
                break;
            }
        }
    }
    return best;
}

/*
{
  "責務": { "root_search": "根の全合法手を、指定した深さの negamax で採点して最善手を選ぶ" },
  "処理": [
    "根の合法手を列挙順に調べ、厳密に大きい値だけで更新する（同点は先頭）",
    "αβ 枝刈りを使う場合は、根の最善値を子の窓の下限として渡す"
  ],
  "引数": {
    "name": "Engine の識別子（info に使う）",
    "position": "根局面",
    "depth": "探索の深さ（1 以上）",
    "use_pruning": "αβ 枝刈りを使うか"
  },
  "戻り値": { "result": "最善手、評価値、節点数、深さ、info" }
}
*/
SearchResult root_search(const std::string& name, const Position& position, unsigned depth, bool use_pruning) {
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        return make_result(Move{}, 0, 0, 0, name + " stop=terminal");
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return no_move_result(name);
    }
    std::uint64_t nodes = 0;
    std::int32_t best = -kInfinity;
    Move best_move = moves.front();
    for (const Move& move : moves) {
        // 根の窓は（最善値, ∞）。αβ 枝刈りなしでは子を全窓で評価する
        const std::int32_t child_alpha = -kInfinity;
        const std::int32_t child_beta = use_pruning ? -best : kInfinity;
        const std::int32_t value =
            -negamax_search(position.after_move(move), depth - 1, child_alpha, child_beta, use_pruning, nodes);
        if (value > best) {
            best = value;
            best_move = move;
        }
    }
    // 根の節点も数える
    ++nodes;
    return make_result(best_move, best, nodes, depth,
                       name + " depth=" + std::to_string(depth) + (use_pruning ? " pruning=on" : " pruning=off"));
}

/*
{
  "責務": { "effective_depth": "探索の深さを決める。depth_limit があればそれを使い、0 は 1 に丸める" },
  "処理": ["根は必ず 1 手指すため、深さ 0 は 1 として扱う"],
  "引数": {
    "configured": "Engine に設定された既定の深さ",
    "limits": "探索の制限"
  },
  "戻り値": { "depth": "実際に使う深さ（1 以上）" }
}
*/
unsigned effective_depth(unsigned configured, const SearchLimits& limits) {
    const unsigned depth = limits.depth_limit.value_or(configured);
    return depth == 0 ? 1U : depth;
}

/*
{
  "責務": { "random_pick": "与えた合法手の候補から、seed で一様に 1 手を選ぶ" },
  "引数": {
    "candidates": "空でない候補の列",
    "rng": "乱数源"
  },
  "戻り値": { "move": "選ばれた候補" }
}
*/
const ScoredMove& uniform_pick(const std::vector<ScoredMove>& candidates, Rng& rng) {
    return candidates[rng.uniform_index(candidates.size())];
}

/*
{
  "責務": { "require_positive_finite": "値が正の有限数であることを確かめる" },
  "引数": {
    "value": "確かめる値",
    "what": "エラー文に使う名前"
  },
  "エラー": { "std::invalid_argument": "正の有限数でないとき" }
}
*/
void require_positive_finite(double value, const char* what) {
    if (!(value > 0.0) || !std::isfinite(value)) {
        throw std::invalid_argument(std::string(what) + " must be a positive finite number");
    }
}

/*
{
  "責務": { "require_positive_count": "個数が 1 以上であることを確かめる" },
  "引数": { "k": "確かめる個数" },
  "エラー": { "std::invalid_argument": "0 のとき" }
}
*/
void require_positive_count(std::size_t k) {
    if (k == 0) {
        throw std::invalid_argument("k must be at least 1");
    }
}

/*
{
  "責務": { "descending_copy": "採点結果を score_cp の降順（同点は列挙順）に並べた複製を返す" },
  "引数": { "moves": "採点結果" },
  "戻り値": { "sorted": "並べ替えた複製" }
}
*/
std::vector<ScoredMove> descending_copy(const std::vector<ScoredMove>& moves) {
    std::vector<ScoredMove> sorted = moves;
    sort_by_score(sorted);
    return sorted;
}

/*
{
  "責務": { "clamp_count": "選ぶ個数を合法手の数の範囲に収める" },
  "引数": {
    "k": "要求された個数（1 以上）",
    "n": "候補の数"
  },
  "戻り値": { "count": "min(k, n)" }
}
*/
std::size_t clamp_count(std::size_t k, std::size_t n) {
    return std::min(k, n);
}

} // namespace

// ---- Rng ----

std::uint64_t Rng::next_u64() noexcept {
    // SplitMix64（標準の定数）
    state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

std::size_t Rng::uniform_index(std::size_t n) noexcept {
    if (n == 0) {
        return 0;
    }
    const std::uint64_t bound = static_cast<std::uint64_t>(n);
    // 割り切れる上限を超えた値は棄却し、剰余の偏りを避ける
    const std::uint64_t limit =
        std::numeric_limits<std::uint64_t>::max() - (std::numeric_limits<std::uint64_t>::max() % bound);
    std::uint64_t value = next_u64();
    while (value >= limit) {
        value = next_u64();
    }
    return static_cast<std::size_t>(value % bound);
}

double Rng::next_unit() noexcept {
    return static_cast<double>(next_u64() >> 11U) * 0x1.0p-53;
}

// ---- 共通の評価と採点 ----

std::int32_t static_evaluate(const Position& position) {
    const Color mover = position.side_to_move();
    return side_material(position, mover) - side_material(position, opposite(mover));
}

std::vector<ScoredMove> scored_root_moves(const Position& position) {
    std::vector<ScoredMove> scored;
    const std::vector<Move> moves = generate_legal_moves(position);
    scored.reserve(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const Position child = position.after_move(moves[index]);
        // 子局面は相手の手番なので、符号を反転して指した側から見た値にする
        scored.push_back(ScoredMove{moves[index], -static_evaluate(child), index});
    }
    return scored;
}

ScoredMove argmax_first(const std::vector<ScoredMove>& moves) {
    if (moves.empty()) {
        throw std::invalid_argument("argmax_first requires at least one move");
    }
    ScoredMove best = moves.front();
    for (const ScoredMove& candidate : moves) {
        if (candidate.score_cp > best.score_cp) {
            best = candidate;
        }
    }
    return best;
}

void sort_by_score(std::vector<ScoredMove>& moves) {
    std::stable_sort(moves.begin(), moves.end(), [](const ScoredMove& lhs, const ScoredMove& rhs) {
        if (lhs.score_cp != rhs.score_cp) {
            return lhs.score_cp > rhs.score_cp;
        }
        return lhs.index < rhs.index;
    });
}

std::size_t choose_weighted(const std::vector<double>& weights, Rng& rng) {
    if (weights.empty()) {
        throw std::invalid_argument("choose_weighted requires at least one weight");
    }
    double total = 0.0;
    for (double weight : weights) {
        if (!(weight >= 0.0) || !std::isfinite(weight)) {
            throw std::invalid_argument("weights must be non-negative and finite");
        }
        total += weight;
    }
    if (total == 0.0) {
        return rng.uniform_index(weights.size());
    }
    const double target = rng.next_unit() * total;
    double cumulative = 0.0;
    std::size_t last_positive = 0;
    for (std::size_t index = 0; index < weights.size(); ++index) {
        if (weights[index] > 0.0) {
            last_positive = index;
        }
        cumulative += weights[index];
        if (target < cumulative && weights[index] > 0.0) {
            return index;
        }
    }
    // 浮動小数の誤差で末尾まで届いた場合は、最後の正の重みを選ぶ
    return last_positive;
}

// ---- Minimax / Alpha-Beta / Evaluation ----

std::string MinimaxEngine::name() const {
    return "pure_minimax";
}

SearchResult MinimaxEngine::search(const Position& position, const SearchLimits& limits) {
    return root_search(name(), position, effective_depth(depth_, limits), false);
}

std::string AlphaBetaEngine::name() const {
    return "pure_alpha_beta";
}

SearchResult AlphaBetaEngine::search(const Position& position, const SearchLimits& limits) {
    return root_search(name(), position, effective_depth(depth_, limits), true);
}

std::string EvaluationEngine::name() const {
    return "pure_evaluation";
}

SearchResult EvaluationEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> scored = scored_root_moves(position);
    if (scored.empty()) {
        return no_move_result(name());
    }
    const ScoredMove best = argmax_first(scored);
    return make_result(best.move, best.score_cp, scored.size(), 1, name());
}

// ---- 乱数による選択 ----

std::string UniformRandomEngine::name() const {
    return "pure_uniform_random";
}

SearchResult UniformRandomEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> scored = scored_root_moves(position);
    if (scored.empty()) {
        return no_move_result(name());
    }
    Rng rng(seed_);
    const ScoredMove& chosen = uniform_pick(scored, rng);
    return make_result(chosen.move, 0, scored.size(), 0, name());
}

EpsilonGreedyEngine::EpsilonGreedyEngine(double epsilon, std::uint64_t seed) : epsilon_(epsilon), seed_(seed) {
    if (!std::isfinite(epsilon) || epsilon < 0.0 || epsilon > 1.0) {
        throw std::invalid_argument("epsilon must be in [0, 1]");
    }
}

std::string EpsilonGreedyEngine::name() const {
    return "pure_epsilon_greedy";
}

SearchResult EpsilonGreedyEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> scored = scored_root_moves(position);
    if (scored.empty()) {
        return no_move_result(name());
    }
    Rng rng(seed_);
    // ε=0 では next_unit が 0 以上なので常に argmax、ε=1 では常に一様になる
    if (rng.next_unit() < epsilon_) {
        const ScoredMove& chosen = uniform_pick(scored, rng);
        return make_result(chosen.move, chosen.score_cp, scored.size(), 1, name() + " branch=uniform");
    }
    const ScoredMove best = argmax_first(scored);
    return make_result(best.move, best.score_cp, scored.size(), 1, name() + " branch=argmax");
}

SoftmaxSamplingEngine::SoftmaxSamplingEngine(double temperature, std::uint64_t seed)
    : temperature_(temperature), seed_(seed) {
    require_positive_finite(temperature, "temperature");
}

std::string SoftmaxSamplingEngine::name() const {
    return "pure_softmax_move_sampling";
}

SearchResult SoftmaxSamplingEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> scored = scored_root_moves(position);
    if (scored.empty()) {
        return no_move_result(name());
    }
    std::int32_t top = scored.front().score_cp;
    for (const ScoredMove& entry : scored) {
        top = std::max(top, entry.score_cp);
    }
    // 最大値を引いてから指数を取り、オーバーフローを避ける
    std::vector<double> weights;
    weights.reserve(scored.size());
    for (const ScoredMove& entry : scored) {
        weights.push_back(std::exp(static_cast<double>(entry.score_cp - top) / temperature_));
    }
    Rng rng(seed_);
    const ScoredMove& chosen = scored[choose_weighted(weights, rng)];
    return make_result(chosen.move, chosen.score_cp, scored.size(), 1, name());
}

TopKRandomEngine::TopKRandomEngine(std::size_t k, std::uint64_t seed) : k_(k), seed_(seed) {
    require_positive_count(k);
}

std::string TopKRandomEngine::name() const {
    return "pure_topk_random";
}

SearchResult TopKRandomEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> sorted = descending_copy(scored_root_moves(position));
    if (sorted.empty()) {
        return no_move_result(name());
    }
    const std::size_t count = clamp_count(k_, sorted.size());
    Rng rng(seed_);
    const ScoredMove& chosen = sorted[rng.uniform_index(count)];
    return make_result(chosen.move, chosen.score_cp, sorted.size(), 1, name() + " k=" + std::to_string(count));
}

std::string RankSamplingEngine::name() const {
    return "pure_rank_sampling";
}

SearchResult RankSamplingEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> sorted = descending_copy(scored_root_moves(position));
    if (sorted.empty()) {
        return no_move_result(name());
    }
    // 競技順位（1,1,3,...）を使い、同点の手には同じ順位と重みを与える
    std::vector<double> weights;
    weights.reserve(sorted.size());
    for (const ScoredMove& entry : sorted) {
        std::size_t better = 0;
        for (const ScoredMove& other : sorted) {
            if (other.score_cp > entry.score_cp) {
                ++better;
            }
        }
        weights.push_back(1.0 / static_cast<double>(better + 1));
    }
    Rng rng(seed_);
    const ScoredMove& chosen = sorted[choose_weighted(weights, rng)];
    return make_result(chosen.move, chosen.score_cp, sorted.size(), 1, name());
}

MedianRankRandomEngine::MedianRankRandomEngine(std::size_t k, std::uint64_t seed) : k_(k), seed_(seed) {
    require_positive_count(k);
}

std::string MedianRankRandomEngine::name() const {
    return "pure_median_rank_random";
}

SearchResult MedianRankRandomEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> sorted = descending_copy(scored_root_moves(position));
    if (sorted.empty()) {
        return no_move_result(name());
    }
    const std::size_t n = sorted.size();
    const std::size_t count = clamp_count(k_, n);
    // 中央値の位置は (n-1)/2（偶数個では下側の中央）
    const std::size_t median = (n - 1) / 2;
    // 窓を中央値の位置に中心づけ、端では窓を端に寄せる
    std::size_t start = median >= count / 2 ? median - count / 2 : 0;
    start = std::min(start, n - count);
    Rng rng(seed_);
    const ScoredMove& chosen = sorted[start + rng.uniform_index(count)];
    return make_result(chosen.move, chosen.score_cp, n, 1, name() + " k=" + std::to_string(count));
}

MedianScoreRandomEngine::MedianScoreRandomEngine(std::size_t k, std::uint64_t seed) : k_(k), seed_(seed) {
    require_positive_count(k);
}

std::string MedianScoreRandomEngine::name() const {
    return "pure_median_score_random";
}

SearchResult MedianScoreRandomEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> sorted = descending_copy(scored_root_moves(position));
    if (sorted.empty()) {
        return no_move_result(name());
    }
    const std::size_t n = sorted.size();
    const std::size_t count = clamp_count(k_, n);
    const std::int64_t median = sorted[(n - 1) / 2].score_cp;
    // 中央値からの距離の小さい順に並べ、同距離は順位の小さい方を先にする
    std::vector<std::size_t> order(n);
    for (std::size_t index = 0; index < n; ++index) {
        order[index] = index;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
        const std::int64_t lhs_distance = std::llabs(static_cast<std::int64_t>(sorted[lhs].score_cp) - median);
        const std::int64_t rhs_distance = std::llabs(static_cast<std::int64_t>(sorted[rhs].score_cp) - median);
        return lhs_distance < rhs_distance;
    });
    Rng rng(seed_);
    const ScoredMove& chosen = sorted[order[rng.uniform_index(count)]];
    return make_result(chosen.move, chosen.score_cp, n, 1, name() + " k=" + std::to_string(count));
}

// ---- UCT ----

namespace {

/*
{
  "責務": { "UctNode": "UCT の木の 1 節点（局面、親からの着手、統計）を保持する" },
  "フィールド": {
    "position": "この節点の局面",
    "children": "展開済みの子の節点番号",
    "untried": "まだ展開していない合法手",
    "visits": "この節点を通過した回数",
    "value_sum": "この節点へ着手した側から見た報酬の合計（[-1,1] の和）",
    "terminal": "この局面が終局か",
    "depth": "根からの深さ（手数）"
  }
}
*/
struct UctNode {
    Position position;
    std::vector<std::size_t> children;
    std::vector<Move> untried;
    std::uint64_t visits{0};
    double value_sum{0.0};
    bool terminal{false};
    unsigned depth{0};
    Move move{};
};

/*
{
  "責務": { "reward_for": "終局の結果を、指定した側から見た報酬（+1 勝ち、-1 負け、0 引き分け）にする" },
  "引数": {
    "loser": "負けた側（終局の手番側）。引き分けなら無し",
    "side": "報酬を見る側"
  },
  "戻り値": { "reward": "報酬" }
}
*/
double reward_for(const std::optional<Color>& loser, Color side) {
    if (!loser.has_value()) {
        return 0.0;
    }
    return *loser == side ? -1.0 : 1.0;
}

/*
{
  "責務": { "random_rollout": "一様なランダム手で終局まで進め、負けた側を返す" },
  "処理": [
    "各局面で Core の終端判定を行い、終局なら手番側を負けとする",
    "未終局でも rollout_cap に達したら引き分け（負け無し）とする",
    "各手は generate_legal_moves の一様な選択"
  ],
  "引数": {
    "start": "rollout の開始局面",
    "rollout_cap": "打ち切りの手数",
    "rng": "乱数源（状態を進める）"
  },
  "戻り値": { "loser": "負けた側。引き分けは無し" }
}
*/
std::optional<Color> random_rollout(Position position, std::size_t rollout_cap, Rng& rng) {
    for (std::size_t step = 0; step < rollout_cap; ++step) {
        const TerminalPositionResult terminal = adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            return position.side_to_move();
        }
        const std::vector<Move> moves = generate_legal_moves(position);
        if (moves.empty()) {
            return position.side_to_move();
        }
        position = position.after_move(moves[rng.uniform_index(moves.size())]);
    }
    return std::nullopt;
}

/*
{
  "責務": { "uct_value": "子の平均報酬と探索項から UCB の値を返す" },
  "処理": ["Q + c√(ln N / n)。子の n は 1 以上であること（未訪問は呼ばない）"],
  "引数": {
    "child": "子の節点",
    "parent_visits": "親の訪問数 N",
    "exploration": "探索係数 c"
  },
  "戻り値": { "score": "UCB の値" }
}
*/
double uct_value(const UctNode& child, std::uint64_t parent_visits, double exploration) {
    const double mean = child.value_sum / static_cast<double>(child.visits);
    const double bonus =
        exploration * std::sqrt(std::log(static_cast<double>(parent_visits)) / static_cast<double>(child.visits));
    return mean + bonus;
}

} // namespace

UctEngine::UctEngine(double exploration, std::size_t iterations, std::size_t rollout_cap, std::uint64_t seed)
    : exploration_(exploration), iterations_(iterations), rollout_cap_(rollout_cap), seed_(seed) {
    if (!std::isfinite(exploration) || exploration < 0.0) {
        throw std::invalid_argument("exploration must be a non-negative finite number");
    }
}

std::string UctEngine::name() const {
    return "pure_mcts_uct";
}

SearchResult UctEngine::search(const Position& position, const SearchLimits& limits) {
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        return make_result(Move{}, 0, 0, 0, name() + " stop=terminal");
    }
    const std::vector<Move> root_moves = generate_legal_moves(position);
    if (root_moves.empty()) {
        return no_move_result(name());
    }

    const std::size_t budget =
        limits.node_limit.has_value() ? static_cast<std::size_t>(*limits.node_limit) : iterations_;
    const auto started = std::chrono::steady_clock::now();
    Rng rng(seed_);

    std::vector<UctNode> tree;
    tree.push_back(UctNode{position, {}, root_moves, 0, 0.0, false, 0, Move{}});
    unsigned max_depth = 0;
    std::size_t iterations_done = 0;
    std::string stop = "iterations";

    while (iterations_done < budget) {
        if (limits.time_limit.has_value() && std::chrono::steady_clock::now() - started >= *limits.time_limit) {
            stop = "time_limit";
            break;
        }
        ++iterations_done;

        // 選択: 未展開の手が無い間は UCB が最大の子へ進む
        std::vector<std::size_t> path{0};
        while (tree[path.back()].untried.empty() && !tree[path.back()].children.empty() &&
               !tree[path.back()].terminal) {
            const UctNode& current = tree[path.back()];
            std::size_t best_child = current.children.front();
            double best_score = -std::numeric_limits<double>::infinity();
            for (std::size_t child : current.children) {
                const double score = uct_value(tree[child], current.visits, exploration_);
                if (score > best_score) {
                    best_score = score;
                    best_child = child;
                }
            }
            path.push_back(best_child);
        }

        // 展開: 未訪問の手を一様に 1 つ選んで子を作る
        UctNode& leaf = tree[path.back()];
        std::optional<Color> loser{};
        bool finished = false;
        if (!leaf.untried.empty() && !leaf.terminal) {
            const std::size_t pick = rng.uniform_index(leaf.untried.size());
            const Move move = leaf.untried[pick];
            leaf.untried[pick] = leaf.untried.back();
            leaf.untried.pop_back();
            Position child_position = leaf.position.after_move(move);
            const unsigned child_depth = leaf.depth + 1;
            const TerminalPositionResult child_terminal = adjudicate_terminal_position(child_position);
            UctNode child{child_position, {}, {}, 0, 0.0, false, child_depth, move};
            if (child_terminal.status == TerminalPositionStatus::Ongoing) {
                child.untried = generate_legal_moves(child_position);
                if (child.untried.empty()) {
                    child.terminal = true;
                    loser = child_position.side_to_move();
                    finished = true;
                }
            } else {
                child.terminal = true;
                loser = child_position.side_to_move();
                finished = true;
            }
            const std::size_t child_index = tree.size();
            tree.push_back(std::move(child));
            tree[path.back()].children.push_back(child_index);
            path.push_back(child_index);
            max_depth = std::max(max_depth, child_depth);
        }

        // 終局でなければ rollout で結果を得る
        if (!finished) {
            loser = random_rollout(tree[path.back()].position, rollout_cap_, rng);
        }

        // 逆伝播: 各節点には、その節点へ着手した側（親の手番側）の報酬を足す
        for (std::size_t index : path) {
            UctNode& node = tree[index];
            ++node.visits;
            if (index != 0) {
                node.value_sum += reward_for(loser, opposite(node.position.side_to_move()));
            }
        }
    }

    // 根の訪問数が最大の子を選ぶ（同点は先頭）
    const UctNode& root = tree.front();
    if (root.children.empty()) {
        return make_result(root_moves.front(), 0, iterations_done, 0, name() + " stop=" + stop + " visits=0");
    }
    std::size_t best_child = root.children.front();
    for (std::size_t child : root.children) {
        if (tree[child].visits > tree[best_child].visits) {
            best_child = child;
        }
    }
    const UctNode& chosen = tree[best_child];
    const double mean = chosen.value_sum / static_cast<double>(chosen.visits);
    // 平均報酬 [-1,1] を 1000 倍して cp とする（固定の尺度）
    const auto score_cp = static_cast<std::int32_t>(std::lround(mean * 1000.0));
    const Move chosen_move = chosen.move;
    return make_result(chosen_move, score_cp, iterations_done, max_depth,
                       name() + " stop=" + stop + " visits=" + std::to_string(chosen.visits));
}

// ---- 証明数探索（PNS） ----

namespace {

// 証明数・反証数の表現上の上限。確定（0 または上限）と未確定（1）の表現に使う（#493 の内部表現）
constexpr std::uint64_t kProofInf = std::numeric_limits<std::uint32_t>::max();

/*
{
  "責務": { "saturating_add": "2 つの数の和を kProofInf で頭打ちにする" },
  "引数": { "a": "加数", "b": "加数" },
  "戻り値": { "sum": "a と b の和。kProofInf を超えるときは kProofInf" }
}
*/
std::uint64_t saturating_add(std::uint64_t a, std::uint64_t b) {
    return std::min(kProofInf, a + b);
}

/*
{
  "責務": { "PnsNode": "証明数探索の 1 節点（局面、親からの着手、証明数・反証数、子）を保持する" },
  "フィールド": {
    "position": "この節点の局面",
    "move": "親からの着手",
    "children": "展開済みの子の節点番号（合法手の順）",
    "expanded": "展開済みか",
    "frontier": "深さの上限に達した未確定の葉か（展開しない）",
    "or_node": "根側の手番の節点か（根側の勝ちを証明する側）",
    "proof": "証明数。0 なら根側の勝ちが証明済み",
    "disproof": "反証数。0 なら根側の勝ちが反証済み",
    "depth": "根からの深さ（手数）"
  }
}
*/
struct PnsNode {
    Position position;
    Move move{};
    std::vector<std::size_t> children;
    bool expanded{false};
    bool frontier{false};
    bool or_node{false};
    std::uint64_t proof{1};
    std::uint64_t disproof{1};
    unsigned depth{0};
};

/*
{
  "責務": { "assign_leaf_values": "節点の証明数・反証数を、終局の確定または未確定の葉として設定する" },
  "処理": [
    "終局（終端判定、または合法手が無い）なら、勝者が根側なら証明済み、それ以外（根側の負け・千日手・持将棋）は反証済みにする",
    "未終局で深さが上限に達した節点は frontier にし、pn=dn=1 とする（展開しない）",
    "その他は pn=dn=1 の展開可能な葉にする"
  ],
  "引数": {
    "node": "設定する節点",
    "root_side": "根側の手番",
    "max_depth": "木の深さの上限"
  },
  "副作用": { "node": "proof、disproof、frontier を設定する" }
}
*/
void assign_leaf_values(PnsNode& node, Color root_side, unsigned max_depth) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(node.position);
    bool finished = terminal.status != TerminalPositionStatus::Ongoing;
    std::optional<Color> winner = terminal.winner;
    if (!finished && generate_legal_moves(node.position).empty()) {
        finished = true;
        winner = opposite(node.position.side_to_move());
    }
    if (finished) {
        node.frontier = false;
        if (winner && *winner == root_side) {
            node.proof = 0;
            node.disproof = kProofInf;
        } else {
            node.proof = kProofInf;
            node.disproof = 0;
        }
        return;
    }
    node.proof = 1;
    node.disproof = 1;
    node.frontier = node.depth >= max_depth;
}

/*
{
  "責務": { "backup": "展開済みの節点の証明数・反証数を、子から再計算する" },
  "処理": [
    "OR 節点は証明数が子の最小、反証数が子の和",
    "AND 節点は証明数が子の和、反証数が子の最小"
  ],
  "引数": {
    "tree": "探索木",
    "index": "再計算する節点番号"
  },
  "副作用": { "tree": "節点の proof と disproof を更新する" }
}
*/
void backup(std::vector<PnsNode>& tree, std::size_t index) {
    if (tree[index].children.empty()) {
        return;
    }
    std::uint64_t proof = 0;
    std::uint64_t disproof = 0;
    if (tree[index].or_node) {
        proof = kProofInf;
        for (std::size_t child : tree[index].children) {
            proof = std::min(proof, tree[child].proof);
            disproof = saturating_add(disproof, tree[child].disproof);
        }
    } else {
        disproof = kProofInf;
        for (std::size_t child : tree[index].children) {
            proof = saturating_add(proof, tree[child].proof);
            disproof = std::min(disproof, tree[child].disproof);
        }
    }
    tree[index].proof = proof;
    tree[index].disproof = disproof;
}

/*
{
  "責務": { "select_leaf": "根から最も証明しやすい経路をたどり、未展開の葉を返す" },
  "処理": [
    "OR 節点は証明数が最小の子、AND 節点は反証数が最小の子へ進む（同点は先頭）",
    "展開済みでない節点に着いたら止める"
  ],
  "引数": {
    "tree": "探索木",
    "path": "たどった節点番号（根から葉まで）の出力先"
  },
  "戻り値": { "index": "選んだ未展開の葉の節点番号" },
  "副作用": { "path": "経路を書き換える" }
}
*/
std::size_t select_leaf(const std::vector<PnsNode>& tree, std::vector<std::size_t>& path) {
    path.clear();
    std::size_t index = 0;
    path.push_back(index);
    while (tree[index].expanded && !tree[index].children.empty()) {
        const bool or_node = tree[index].or_node;
        std::size_t best = tree[index].children.front();
        for (std::size_t child : tree[index].children) {
            const bool better =
                or_node ? tree[child].proof < tree[best].proof : tree[child].disproof < tree[best].disproof;
            if (better) {
                best = child;
            }
        }
        index = best;
        path.push_back(index);
    }
    return index;
}

/*
{
  "責務": { "verify_proof": "証明木が根側の勝ちを正しく示しているかを、Core の終端判定と合法手で検査する" },
  "処理": [
    "証明数 0 でない節点は検査に通らない",
    "未展開の証明済みの葉は、根側の勝ちの終局であることを再判定する",
    "展開済みの節点は子の数が合法手の数と一致すること。OR は証明済みの子が 1 つ検査に通ること、AND は全ての子が検査に通ること"
  ],
  "引数": {
    "tree": "探索木",
    "index": "検査する節点番号",
    "root_side": "根側の手番"
  },
  "戻り値": { "ok": "証明木が正しければ true" }
}
*/
bool verify_proof(const std::vector<PnsNode>& tree, std::size_t index, Color root_side) {
    const PnsNode& node = tree[index];
    if (node.proof != 0) {
        return false;
    }
    if (!node.expanded) {
        const TerminalPositionResult terminal = adjudicate_terminal_position(node.position);
        return terminal.status != TerminalPositionStatus::Ongoing && terminal.winner && *terminal.winner == root_side;
    }
    if (node.children.size() != generate_legal_moves(node.position).size()) {
        return false;
    }
    if (node.or_node) {
        for (std::size_t child : node.children) {
            if (tree[child].proof == 0 && verify_proof(tree, child, root_side)) {
                return true;
            }
        }
        return false;
    }
    for (std::size_t child : node.children) {
        if (!verify_proof(tree, child, root_side)) {
            return false;
        }
    }
    return true;
}

} // namespace

ProofNumberEngine::ProofNumberEngine(std::size_t max_expansions, unsigned max_depth)
    : max_expansions_(max_expansions), max_depth_(max_depth) {}

std::string ProofNumberEngine::name() const {
    return "pure_proof_number_search";
}

SearchResult ProofNumberEngine::search(const Position& position, const SearchLimits& limits) {
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        return make_result(Move{}, 0, 0, 0, name() + " stop=terminal");
    }
    if (generate_legal_moves(position).empty()) {
        return no_move_result(name());
    }

    // 展開数と深さの上限は、既定値と制限の小さい方にする
    std::size_t expansion_cap = max_expansions_;
    if (limits.node_limit) {
        expansion_cap = std::min<std::size_t>(expansion_cap, static_cast<std::size_t>(*limits.node_limit));
    }
    unsigned depth_cap = max_depth_;
    if (limits.depth_limit) {
        depth_cap = std::min(depth_cap, *limits.depth_limit);
    }
    const auto start = std::chrono::steady_clock::now();
    const Color root_side = position.side_to_move();

    std::vector<PnsNode> tree;
    PnsNode root;
    root.position = position;
    root.or_node = true;
    assign_leaf_values(root, root_side, depth_cap);
    tree.push_back(std::move(root));

    std::uint64_t expansions = 0;
    unsigned max_seen_depth = 0;
    std::string stop = "determined";
    std::vector<std::size_t> path;
    while (tree[0].proof != 0 && tree[0].disproof != 0) {
        if (expansions >= expansion_cap) {
            stop = "node_limit";
            break;
        }
        if (limits.time_limit && std::chrono::steady_clock::now() - start >= *limits.time_limit) {
            stop = "time_limit";
            break;
        }
        const std::size_t leaf_index = select_leaf(tree, path);
        if (tree[leaf_index].frontier) {
            stop = "frontier";
            break;
        }

        // 選んだ葉を展開する。子は合法手の順に作る
        const std::vector<Move> moves = generate_legal_moves(tree[leaf_index].position);
        const unsigned child_depth = tree[leaf_index].depth + 1;
        std::vector<std::size_t> child_indices;
        child_indices.reserve(moves.size());
        for (const Move& move : moves) {
            PnsNode child;
            child.position = tree[leaf_index].position.after_move(move);
            child.move = move;
            child.or_node = child.position.side_to_move() == root_side;
            child.depth = child_depth;
            assign_leaf_values(child, root_side, depth_cap);
            child_indices.push_back(tree.size());
            tree.push_back(std::move(child));
        }
        tree[leaf_index].children = child_indices;
        tree[leaf_index].expanded = true;
        max_seen_depth = std::max(max_seen_depth, child_depth);
        ++expansions;

        // 経路の節点を葉から根へ向かって再計算する
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            backup(tree, *it);
        }
    }

    const PnsNode& root_node = tree[0];
    const bool proven = root_node.proof == 0;
    const bool check_ok = proven && verify_proof(tree, 0, root_side);
    if (check_ok) {
        std::size_t chosen = root_node.children.front();
        for (std::size_t child : root_node.children) {
            if (tree[child].proof == 0) {
                chosen = child;
                break;
            }
        }
        return make_result(tree[chosen].move, kMateScore, expansions, max_seen_depth,
                           name() + " stop=" + stop +
                               " proven proof_check=ok expansions=" + std::to_string(expansions));
    }

    // 証明されない、反証された、または検査に通らない場合は静的評価の手に fallback する
    std::string status = "unproven";
    if (root_node.disproof == 0) {
        status = "disproven";
    } else if (proven) {
        status = "proof_check_failed";
    }
    SearchResult result = EvaluationEngine().search(position, limits);
    result.nodes = expansions + result.nodes;
    result.info =
        name() + " stop=" + stop + " " + status + " fallback=evaluation expansions=" + std::to_string(expansions);
    return result;
}

namespace {

// 保護除算で除数がこの絶対値より小さいときは保護値を返す（仮の値（#493））
constexpr double kProtectedEpsilon = 1e-9;
constexpr double kProtectedValue = 1.0;
// GP の定数葉の絶対値の上限（cp）。仮の値（#493）
constexpr double kConstantLimit = 500.0;
// TD・Q・SARSA の表で、未知の局面の値
constexpr double kUnknownValue = 0.0;
// 乱数で選べる二項演算
constexpr std::array<GpOp, 6> kBinaryOps = {GpOp::Add, GpOp::Sub, GpOp::Mul, GpOp::ProtectedDiv, GpOp::Min, GpOp::Max};

/*
{
  "責務": { "GpFeatures": "局面から一度だけ計算する特徴値の組を保持する" },
  "フィールド": {
    "material_diff": "static_evaluate の値（手番側から見た駒価値の差）",
    "mobility": "手番側の合法手の数"
  }
}
*/
struct GpFeatures {
    double material_diff{0.0};
    double mobility{0.0};
};

/*
{
  "責務": { "gp_features": "局面の特徴値を計算する" },
  "引数": { "position": "局面" },
  "戻り値": { "features": "手番側から見た特徴値" }
}
*/
GpFeatures gp_features(const Position& position) {
    GpFeatures features;
    features.material_diff = static_cast<double>(static_evaluate(position));
    features.mobility = static_cast<double>(generate_legal_moves(position).size());
    return features;
}

/*
{
  "責務": { "checked_children": "二項演算の子を 2 つ取り出す。形が合わない式木は拒否する" },
  "引数": { "expr": "二項演算の節" },
  "エラー": { "std::invalid_argument": "子の数が 2 でないとき" }
}
*/
void checked_children(const GpExpr& expr) {
    if (expr.children.size() != 2) {
        throw std::invalid_argument("GP binary operator requires exactly two children");
    }
}

/*
{
  "責務": { "gp_eval_with": "式木を特徴値で評価する（gp_evaluate の本体）" },
  "処理": [
    "葉は特徴または定数を返す",
    "保護除算は除数の絶対値が kProtectedEpsilon 未満なら kProtectedValue を返す",
    "Min と Max は両方の子を評価して比べる"
  ],
  "引数": { "expr": "式木", "features": "局面の特徴値" },
  "戻り値": { "value": "式の値" },
  "エラー": { "std::invalid_argument": "二項演算の子の数が 2 でないとき" }
}
*/
double gp_eval_with(const GpExpr& expr, const GpFeatures& features) {
    switch (expr.op) {
    case GpOp::Feature:
        return expr.feature == GpFeature::MaterialDiff ? features.material_diff : features.mobility;
    case GpOp::Constant:
        return expr.constant;
    default:
        break;
    }
    checked_children(expr);
    const double left = gp_eval_with(expr.children[0], features);
    const double right = gp_eval_with(expr.children[1], features);
    switch (expr.op) {
    case GpOp::Add:
        return left + right;
    case GpOp::Sub:
        return left - right;
    case GpOp::Mul:
        return left * right;
    case GpOp::ProtectedDiv:
        return std::fabs(right) < kProtectedEpsilon ? kProtectedValue : left / right;
    case GpOp::Min:
        return std::min(left, right);
    case GpOp::Max:
        return std::max(left, right);
    default:
        return kUnknownValue;
    }
}

/*
{
  "責務": { "random_leaf": "乱数で葉（特徴か定数）を 1 つ作る" },
  "処理": ["確率 1/2 で定数（範囲 ±kConstantLimit の一様な値）、それ以外は特徴（2 種類の一様な選択）"],
  "引数": { "rng": "乱数源（状態を進める）" },
  "戻り値": { "leaf": "葉の式" }
}
*/
GpExpr random_leaf(Rng& rng) {
    GpExpr leaf;
    if (rng.uniform_index(2) == 0) {
        leaf.op = GpOp::Constant;
        leaf.constant = (rng.next_unit() * 2.0 - 1.0) * kConstantLimit;
    } else {
        leaf.op = GpOp::Feature;
        leaf.feature = rng.uniform_index(2) == 0 ? GpFeature::MaterialDiff : GpFeature::Mobility;
    }
    return leaf;
}

/*
{
  "責務": { "random_tree_within": "段数 levels 以下の式木を乱数で作る" },
  "処理": [
    "levels が 1 以下なら葉を返す",
    "それ以外は確率 1/3 で葉、残りは kBinaryOps から一様に選んだ二項演算と、段数を 1 減らした子 2 つ"
  ],
  "引数": { "rng": "乱数源（状態を進める）", "levels": "式木の深さの上限（葉だけなら 1）" },
  "戻り値": { "expr": "作った式木。深さは levels 以下" }
}
*/
GpExpr random_tree_within(Rng& rng, unsigned levels) {
    if (levels <= 1 || rng.uniform_index(3) == 0) {
        return random_leaf(rng);
    }
    GpExpr node;
    node.op = kBinaryOps[rng.uniform_index(kBinaryOps.size())];
    node.children.push_back(random_tree_within(rng, levels - 1));
    node.children.push_back(random_tree_within(rng, levels - 1));
    return node;
}

/*
{
  "責務": { "gp_node_count": "式木の節の数を返す" },
  "引数": { "expr": "式木" },
  "戻り値": { "count": "葉と節の総数" }
}
*/
std::size_t gp_node_count(const GpExpr& expr) {
    std::size_t count = 1;
    for (const GpExpr& child : expr.children) {
        count += gp_node_count(child);
    }
    return count;
}

/*
{
  "責務": { "nth_node": "前順（根が先頭）で index 番目の節へのポインタを返す" },
  "処理": ["index が 0 なら自分を返し、そうでなければ index を 1 減らして子を順に探す"],
  "引数": { "expr": "探す式木", "index": "前順の位置（探索の途中で減らす）" },
  "戻り値": { "node": "見つかった節。範囲外なら nullptr" },
  "副作用": { "index": "探索の途中で減る" }
}
*/
GpExpr* nth_node(GpExpr& expr, std::size_t& index) {
    if (index == 0) {
        return &expr;
    }
    --index;
    for (GpExpr& child : expr.children) {
        if (GpExpr* found = nth_node(child, index)) {
            return found;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "mutate": "親の式木の 1 つの節を、深さ 2 以下の新しい部分木に置き換えた子を作る" },
  "引数": { "parent": "親の式木", "rng": "乱数源（状態を進める）" },
  "戻り値": { "child": "変異させた子（深さの検査は呼び出し側）" }
}
*/
GpExpr mutate(const GpExpr& parent, Rng& rng) {
    GpExpr child = parent;
    std::size_t index = rng.uniform_index(gp_node_count(child));
    if (GpExpr* target = nth_node(child, index)) {
        *target = random_tree_within(rng, 2);
    }
    return child;
}

/*
{
  "責務": { "crossover": "一方の親の節を、もう一方の親の部分木で置き換えた子を作る" },
  "引数": { "first": "基の親", "second": "部分木を提供する親", "rng": "乱数源（状態を進める）" },
  "戻り値": { "child": "交叉の子（深さの検査は呼び出し側）" }
}
*/
GpExpr crossover(const GpExpr& first, const GpExpr& second, Rng& rng) {
    GpExpr child = first;
    GpExpr donor = second;
    std::size_t target_index = rng.uniform_index(gp_node_count(child));
    std::size_t donor_index = rng.uniform_index(gp_node_count(donor));
    GpExpr* target = nth_node(child, target_index);
    GpExpr* source = nth_node(donor, donor_index);
    if (target != nullptr && source != nullptr) {
        *target = *source;
    }
    return child;
}

/*
{
  "責務": { "tournament_pick": "2 個体をトーナメントで比べ、fitness の小さい方の添字を返す" },
  "引数": { "fitness": "各個体の fitness（小さいほど良い）", "rng": "乱数源（状態を進める）" },
  "戻り値": { "index": "選んだ個体の添字（同点は先に引いた方）" }
}
*/
std::size_t tournament_pick(const std::vector<double>& fitness, Rng& rng) {
    const std::size_t first = rng.uniform_index(fitness.size());
    const std::size_t second = rng.uniform_index(fitness.size());
    return fitness[second] < fitness[first] ? second : first;
}

/*
{
  "責務": { "state_key": "局面の key（SFEN の盤・手番・持ち駒。手数を除く）を返す" },
  "引数": { "position": "局面" },
  "戻り値": { "key": "表の局面 key" },
  "補足": ["手数を除くため、同じ局面が手数の違いで別の値にならない"]
}
*/
std::string state_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    const std::size_t last_space = sfen.rfind(' ');
    return last_space == std::string::npos ? sfen : sfen.substr(0, last_space);
}

/*
{
  "責務": { "move_key": "手の key（移動元・移動先・打つ駒・成り）を返す" },
  "引数": { "move": "手" },
  "戻り値": { "key": "表の手 key" }
}
*/
std::string move_key(const Move& move) {
    std::string key;
    if (move.from.has_value()) {
        key += std::to_string(move.from->file) + std::to_string(move.from->rank);
    } else {
        key += "D" + std::to_string(static_cast<int>(move.drop_piece));
    }
    key += ">" + std::to_string(move.to.file) + std::to_string(move.to.rank);
    if (move.promote) {
        key += "+";
    }
    return key;
}

/*
{
  "責務": { "action_key": "局面と手の組の key を返す" },
  "引数": { "position": "行動前の局面", "move": "手" },
  "戻り値": { "key": "局面 key と手 key を | で結んだ文字列" }
}
*/
std::string action_key(const Position& position, const Move& move) {
    return state_key(position) + "|" + move_key(move);
}

/*
{
  "責務": { "table_value": "表から値を引く。無ければ未知の値" },
  "引数": { "table": "値の表", "key": "key" },
  "戻り値": { "value": "表の値、または kUnknownValue" }
}
*/
double table_value(const std::unordered_map<std::string, double>& table, const std::string& key) {
    const auto found = table.find(key);
    return found == table.end() ? kUnknownValue : found->second;
}

/*
{
  "責務": { "to_score_cp": "評価値を cp の整数に丸める。非有限値は NaN を最小、無限大を ±kInfinity に寄せる" },
  "引数": { "value": "評価値" },
  "戻り値": { "score_cp": "丸めた cp" }
}
*/
std::int32_t to_score_cp(double value) {
    if (std::isnan(value)) {
        return -kInfinity;
    }
    return static_cast<std::int32_t>(std::lround(std::clamp(value, -1e9, 1e9)));
}

/*
{
  "責務": { "greedy_table_search": "表の値が最大の合法手を選ぶ（Q-learning と SARSA の探索）" },
  "処理": ["合法手を列挙し、Q(局面, 手) が厳密に大きい手で更新する。同点は列挙順の先頭"],
  "引数": { "name": "Engine の識別子", "table": "Q の表", "position": "根局面" },
  "戻り値": { "result": "選んだ手と info（選んだ手の Q）。合法手が無ければ no_move_result" }
}
*/
SearchResult greedy_table_search(const std::string& name, const std::unordered_map<std::string, double>& table,
                                 const Position& position) {
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return no_move_result(name);
    }
    std::size_t best = 0;
    double best_value = table_value(table, action_key(position, moves[0]));
    for (std::size_t index = 1; index < moves.size(); ++index) {
        const double value = table_value(table, action_key(position, moves[index]));
        if (value > best_value) {
            best = index;
            best_value = value;
        }
    }
    return make_result(moves[best], 0, moves.size(), 0, name + " q=" + std::to_string(best_value));
}

/*
{
  "責務": { "require_finite": "値が有限であることを確かめる" },
  "引数": { "value": "確かめる値", "message": "失敗時の説明" },
  "エラー": { "std::invalid_argument": "値が有限でないとき" }
}
*/
void require_finite(double value, const char* message) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(message);
    }
}

} // namespace

/*
{
  "責務": { "RandomBranchPointEngine": "（header の宣言を参照）" }
}
*/
RandomBranchPointEngine::RandomBranchPointEngine(unsigned branch_ply, unsigned plies, std::uint64_t seed)
    : branch_ply_(branch_ply), plies_(plies), seed_(seed) {
    if (plies_ == 0) {
        throw std::invalid_argument("RandomBranchPointEngine requires at least one ply");
    }
}

std::string RandomBranchPointEngine::name() const {
    return "pure_random_branch_point";
}

SearchResult RandomBranchPointEngine::search(const Position& position, const SearchLimits& limits) {
    unsigned max_plies = plies_;
    if (limits.depth_limit.has_value()) {
        max_plies = std::min(max_plies, *limits.depth_limit);
    }
    if (max_plies == 0) {
        return make_result(Move{}, 0, 0, 0, name() + " stop=depth_limit");
    }
    Rng rng(seed_);
    Position node = position;
    std::uint64_t nodes = 0;
    unsigned taken = 0;
    bool branched = false;
    std::optional<ScoredMove> root_choice;
    for (unsigned ply = 0; ply < max_plies; ++ply) {
        const std::vector<ScoredMove> scored = scored_root_moves(node);
        nodes += scored.size();
        if (scored.empty()) {
            break;
        }
        const bool is_branch = ply == branch_ply_;
        const ScoredMove chosen = is_branch ? uniform_pick(scored, rng) : argmax_first(scored);
        branched = branched || is_branch;
        if (ply == 0) {
            root_choice = chosen;
        }
        node = node.after_move(chosen.move);
        ++taken;
    }
    if (!root_choice.has_value()) {
        return no_move_result(name());
    }
    const std::string branch_info = branched ? " branch=random" : " branch=none";
    return make_result(root_choice->move, root_choice->score_cp, nodes, taken,
                       name() + " branch_ply=" + std::to_string(branch_ply_) + branch_info +
                           " plies=" + std::to_string(taken));
}

/*
{
  "責務": { "CfrEngine": "（header の宣言を参照）" }
}
*/
CfrEngine::CfrEngine(std::size_t iterations) : iterations_(iterations) {
    if (iterations_ == 0) {
        throw std::invalid_argument("CfrEngine requires at least one iteration");
    }
}

std::string CfrEngine::name() const {
    return "pure_cfr";
}

SearchResult CfrEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<ScoredMove> scored = scored_root_moves(position);
    if (scored.empty()) {
        return no_move_result(name());
    }
    const std::size_t count = scored.size();
    std::vector<double> regret(count, 0.0);
    std::vector<double> strategy(count, 0.0);
    std::vector<double> strategy_sum(count, 0.0);
    for (std::size_t iteration = 0; iteration < iterations_; ++iteration) {
        double positive_total = 0.0;
        for (const double value : regret) {
            positive_total += std::max(value, 0.0);
        }
        for (std::size_t index = 0; index < count; ++index) {
            strategy[index] =
                positive_total > 0.0 ? std::max(regret[index], 0.0) / positive_total : 1.0 / static_cast<double>(count);
        }
        double expected = 0.0;
        for (std::size_t index = 0; index < count; ++index) {
            const double payoff = static_cast<double>(scored[index].score_cp);
            expected += strategy[index] * payoff;
            strategy_sum[index] += strategy[index];
        }
        for (std::size_t index = 0; index < count; ++index) {
            regret[index] += static_cast<double>(scored[index].score_cp) - expected;
        }
    }
    std::size_t best = 0;
    for (std::size_t index = 1; index < count; ++index) {
        if (strategy_sum[index] > strategy_sum[best]) {
            best = index;
        }
    }
    return make_result(scored[best].move, scored[best].score_cp, count, 1,
                       name() + " iterations=" + std::to_string(iterations_));
}

/*
{
  "責務": { "gp_evaluate": "（header の宣言を参照）" }
}
*/
double gp_evaluate(const GpExpr& expr, const Position& position) {
    return gp_eval_with(expr, gp_features(position));
}

GpExpr gp_champion() {
    GpExpr expr;
    expr.op = GpOp::Feature;
    expr.feature = GpFeature::MaterialDiff;
    return expr;
}

unsigned gp_depth(const GpExpr& expr) {
    unsigned deepest = 0;
    for (const GpExpr& child : expr.children) {
        deepest = std::max(deepest, gp_depth(child));
    }
    return deepest + 1;
}

GpExpr gp_random_tree(Rng& rng, unsigned max_depth) {
    if (max_depth == 0) {
        throw std::invalid_argument("gp_random_tree requires max_depth of at least 1");
    }
    return random_tree_within(rng, max_depth);
}

GpEvolutionResult gp_evolve(std::uint64_t seed, const std::function<double(const GpExpr&)>& fitness,
                            std::size_t population, std::size_t generations, unsigned max_depth) {
    if (population == 0) {
        throw std::invalid_argument("gp_evolve requires a positive population");
    }
    if (max_depth == 0) {
        throw std::invalid_argument("gp_evolve requires max_depth of at least 1");
    }
    if (!fitness) {
        throw std::invalid_argument("gp_evolve requires a fitness function");
    }
    Rng rng(seed);
    const auto evaluate = [&fitness](const GpExpr& expr) {
        const double value = fitness(expr);
        return std::isfinite(value) ? value : std::numeric_limits<double>::infinity();
    };
    std::vector<GpExpr> current;
    std::vector<double> current_fitness;
    current.reserve(population);
    current_fitness.reserve(population);
    for (std::size_t index = 0; index < population; ++index) {
        current.push_back(gp_random_tree(rng, max_depth));
        current_fitness.push_back(evaluate(current.back()));
    }

    GpEvolutionResult result;
    for (std::size_t generation = 0;; ++generation) {
        std::size_t best = 0;
        for (std::size_t index = 1; index < current.size(); ++index) {
            if (current_fitness[index] < current_fitness[best]) {
                best = index;
            }
        }
        result.history.push_back(current_fitness[best]);
        if (generation == generations) {
            result.best = current[best];
            result.best_fitness = current_fitness[best];
            return result;
        }
        // 精英保存: 最良の式は次の世代へそのまま残す（history を非増加にする）
        std::vector<GpExpr> next{current[best]};
        std::vector<double> next_fitness{current_fitness[best]};
        while (next.size() < population) {
            const std::size_t first = tournament_pick(current_fitness, rng);
            GpExpr child = rng.uniform_index(2) == 0
                               ? mutate(current[first], rng)
                               : crossover(current[first], current[tournament_pick(current_fitness, rng)], rng);
            if (gp_depth(child) > max_depth) {
                child = current[first];
            }
            next_fitness.push_back(evaluate(child));
            next.push_back(std::move(child));
        }
        current = std::move(next);
        current_fitness = std::move(next_fitness);
    }
}

GpEvaluatorEngine::GpEvaluatorEngine(GpExpr champion) : champion_(std::move(champion)) {}

std::string GpEvaluatorEngine::name() const {
    return "pure_genetic_programming_evaluator";
}

SearchResult GpEvaluatorEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return no_move_result(name());
    }
    std::vector<ScoredMove> scored;
    scored.reserve(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const double value = -gp_evaluate(champion_, position.after_move(moves[index]));
        scored.push_back(ScoredMove{moves[index], to_score_cp(value), index});
    }
    const ScoredMove best = argmax_first(scored);
    return make_result(best.move, best.score_cp, moves.size(), 1, name());
}

TdLambdaEngine::TdLambdaEngine(double alpha, double gamma, double lambda)
    : alpha_(alpha), gamma_(gamma), lambda_(lambda) {
    if (!(alpha_ > 0.0 && alpha_ <= 1.0)) {
        throw std::invalid_argument("TdLambdaEngine requires 0 < alpha <= 1");
    }
    if (!(gamma_ >= 0.0 && gamma_ <= 1.0) || !(lambda_ >= 0.0 && lambda_ <= 1.0)) {
        throw std::invalid_argument("TdLambdaEngine requires 0 <= gamma <= 1 and 0 <= lambda <= 1");
    }
}

std::string TdLambdaEngine::name() const {
    return "pure_td_lambda";
}

SearchResult TdLambdaEngine::search(const Position& position, const SearchLimits&) {
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return no_move_result(name());
    }
    std::size_t best = 0;
    double best_value = -value(position.after_move(moves[0]));
    for (std::size_t index = 1; index < moves.size(); ++index) {
        const double candidate = -value(position.after_move(moves[index]));
        if (candidate > best_value) {
            best = index;
            best_value = candidate;
        }
    }
    return make_result(moves[best], 0, moves.size(), 1, name() + " value=" + std::to_string(best_value));
}

void TdLambdaEngine::learn_episode(const std::vector<Position>& states, double outcome) {
    require_finite(outcome, "TdLambdaEngine::learn_episode requires a finite outcome");
    if (states.empty()) {
        return;
    }
    std::vector<std::string> keys;
    keys.reserve(states.size());
    for (const Position& state : states) {
        keys.push_back(state_key(state));
    }
    // trace は対局ごとに作り直す（終局の reset）。手番の符号を揃えるため減衰は -γλ
    std::unordered_map<std::string, double> trace;
    const double decay = -gamma_ * lambda_;
    for (std::size_t step = 0; step < keys.size(); ++step) {
        for (auto& entry : trace) {
            entry.second *= decay;
        }
        trace[keys[step]] += 1.0;
        const bool last = step + 1 == keys.size();
        const double reward = last ? outcome : 0.0;
        const double next_value = last ? 0.0 : table_value(values_, keys[step + 1]);
        const double delta = reward - gamma_ * next_value - table_value(values_, keys[step]);
        for (const auto& entry : trace) {
            values_[entry.first] += alpha_ * delta * entry.second;
        }
    }
}

double TdLambdaEngine::value(const Position& position) const {
    return table_value(values_, state_key(position));
}

QLearningEngine::QLearningEngine(double alpha, double gamma) : alpha_(alpha), gamma_(gamma) {
    if (!(alpha_ > 0.0 && alpha_ <= 1.0)) {
        throw std::invalid_argument("QLearningEngine requires 0 < alpha <= 1");
    }
    if (!(gamma_ >= 0.0 && gamma_ <= 1.0)) {
        throw std::invalid_argument("QLearningEngine requires 0 <= gamma <= 1");
    }
}

std::string QLearningEngine::name() const {
    return "pure_q_learning";
}

SearchResult QLearningEngine::search(const Position& position, const SearchLimits&) {
    return greedy_table_search(name(), table_, position);
}

void QLearningEngine::update(const Position& state, const Move& move, double reward, const Position* next) {
    require_finite(reward, "QLearningEngine::update requires a finite reward");
    double target = reward;
    if (next != nullptr) {
        // 次の局面の合法手だけで max を取る（合法 mask）。合法手が無ければ終局として報酬だけにする
        const std::vector<Move> next_moves = generate_legal_moves(*next);
        if (!next_moves.empty()) {
            double best = table_value(table_, action_key(*next, next_moves[0]));
            for (std::size_t index = 1; index < next_moves.size(); ++index) {
                best = std::max(best, table_value(table_, action_key(*next, next_moves[index])));
            }
            target = reward - gamma_ * best;
        }
    }
    double& q = table_[action_key(state, move)];
    q += alpha_ * (target - q);
}

double QLearningEngine::q_value(const Position& state, const Move& move) const {
    return table_value(table_, action_key(state, move));
}

SarsaEngine::SarsaEngine(double alpha, double gamma) : alpha_(alpha), gamma_(gamma) {
    if (!(alpha_ > 0.0 && alpha_ <= 1.0)) {
        throw std::invalid_argument("SarsaEngine requires 0 < alpha <= 1");
    }
    if (!(gamma_ >= 0.0 && gamma_ <= 1.0)) {
        throw std::invalid_argument("SarsaEngine requires 0 <= gamma <= 1");
    }
}

std::string SarsaEngine::name() const {
    return "pure_sarsa";
}

SearchResult SarsaEngine::search(const Position& position, const SearchLimits&) {
    return greedy_table_search(name(), policy_, position);
}

void SarsaEngine::begin_episode() {
    policy_ = table_;
}

void SarsaEngine::update(const Position& state, const Move& move, double reward, const Position* next,
                         const Move* next_move) {
    require_finite(reward, "SarsaEngine::update requires a finite reward");
    if ((next == nullptr) != (next_move == nullptr)) {
        throw std::invalid_argument("SarsaEngine::update requires next and next_move together or neither");
    }
    double target = reward;
    if (next != nullptr && next_move != nullptr) {
        target = reward - gamma_ * table_value(table_, action_key(*next, *next_move));
    }
    double& q = table_[action_key(state, move)];
    q += alpha_ * (target - q);
}

double SarsaEngine::q_value(const Position& state, const Move& move) const {
    return table_value(table_, action_key(state, move));
}

} // namespace kadoka::shogi::pure_candidates
