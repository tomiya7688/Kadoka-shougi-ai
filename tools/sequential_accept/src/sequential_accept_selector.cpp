#include "kadoka/sequential_accept/sequential_accept_selector.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <optional>
#include <random>
#include <stdexcept>

namespace kadoka::sequential_accept {

namespace {

/* {"責務": "kMaxChildDepth: child_depth の上限（64）。1候補の探索時間が際限なく伸びないよう抑える", "補足": "not_minus と同じ上限にそろえる"} */
constexpr int kMaxChildDepth = 64;

/* {"責務": "validate_options: 設定が使える値か検査する", "処理": ["1: child_depth が 1 未満または 64 超なら例外にする", "2: node_limit・max_laps・max_questions・node_budget が 1 未満なら例外にする", "3: lap_relaxation が負なら例外にする"], "引数": {"options": "検査する設定"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外ならinvalid_argument"} */
void validate_options(const SequentialAcceptOptions& options) {
    if (options.child_depth <= 0 || options.child_depth > kMaxChildDepth)
        throw std::invalid_argument("child_depth must be in 1..64");
    if (options.node_limit <= 0)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (options.max_laps <= 0)
        throw std::invalid_argument("max_laps must be 1 or more");
    if (options.max_questions == 0)
        throw std::invalid_argument("max_questions must be 1 or more");
    if (options.node_budget <= 0)
        throw std::invalid_argument("node_budget must be 1 or more");
    if (options.lap_relaxation < 0)
        throw std::invalid_argument("lap_relaxation must be 0 or more");
}

/* {"責務": "threshold_for_lap: 周回ごとの下限を返す（周回が進むほど下限を下げる。既定の設定では全周で同じ）", "処理": ["1: 下限から、2周目以降は周ごとに lap_relaxation を引く"], "引数": {"options": "設定", "lap": "周回数（1始まり）"}, "戻り値": {"threshold": "その周の下限（根の視点）"}, "副作用": "なし", "エラー": "なし"} */
int threshold_for_lap(const SequentialAcceptOptions& options, int lap) {
    return options.accept_threshold - options.lap_relaxation * (lap - 1);
}

/* {"責務": "same_move: 2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを判定する", "処理": ["1: 4つの要素を比べる"], "引数": {"a": "比較する手", "b": "比較する手"}, "戻り値": {"same": "一致すればtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {"責務": "mix64: 64bit 値を splitmix64 の仕上げで混ぜる", "処理": ["1: 乗算定数と xor-shift を 2 段かける"], "引数": {"value": "混ぜる値"}, "戻り値": {"mixed": "混ぜた値"}, "副作用": "なし", "エラー": "なし"} */
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

/* {"責務": "shuffled_in_seed_order: 候補列をseedで決まる順へ並べ替える（mt19937_64 による Fisher-Yates）", "処理": ["1: seed で乱数生成器を作る", "2: 末尾から順に、乱数の剰余で選んだ添字と交換する"], "引数": {"moves": "並べ替える候補（変更される）", "seed": "乱数seed"}, "戻り値": {}, "副作用": "movesの順が変わる", "エラー": "なし"} */
void shuffled_in_seed_order(std::vector<Move>& moves, std::uint64_t seed) {
    std::mt19937_64 generator(mix64(seed));
    for (std::size_t i = moves.size(); i > 1; --i) {
        const auto j = static_cast<std::size_t>(generator() % i);
        std::swap(moves[i - 1], moves[j]);
    }
}

} // namespace

/* {"責務": "SequentialAcceptSelector: 評価関数を参照して選択器を作る", "引数": {"evaluator": "候補の評価に使う評価関数（呼び出し中に寿命が尽きないこと）"}, "戻り値": {"selector": "作った選択器"}, "副作用": "なし", "エラー": "なし"} */
SequentialAcceptSelector::SequentialAcceptSelector(const alpha_beta::Evaluator& evaluator) : evaluator_(evaluator) {}

/* {"責務": "select: 局面から順次受理の方式で1手を選び、質問の記録を返す", "処理": ["1: 設定を検証する", "2: 合法手を設定の順に並べる", "3: 質問ごとに上限を確かめ、候補を評価して YES/NO を決める", "4: YES の手を指して止まる。周回の上限や予算に達したら正準順の先頭を fallback にする"], "引数": {"position": "局面（変更しない）", "options": "設定"}, "戻り値": {"result": "選んだ手・停止理由・質問の記録"}, "副作用": "なし（局面は変更しない）", "エラー": "設定が不正ならinvalid_argument"} */
SequentialAcceptResult SequentialAcceptSelector::select(const shogi::Position& position,
                                                        const SequentialAcceptOptions& options) const {
    validate_options(options);

    SequentialAcceptResult result;
    result.order = order_moves(shogi::generate_legal_moves(position), options.order, options.seed);
    if (result.order.empty()) {
        result.reason = StopReason::NoLegalMove;
        return result;
    }

    // fallback は正準順の先頭を指す（候補順の方式によらず同じ手になる）。
    std::vector<Move> canonical = shogi::generate_legal_moves(position);
    canonical_order(canonical);
    const Move fallback_move = canonical.front();

    // 質問を1つずつ行う。YES が出た時点で止まり、後続の候補は評価しない。
    int lap = 1;
    std::size_t index = 0;
    while (true) {
        if (result.questions.size() >= options.max_questions) {
            result.move = fallback_move;
            result.reason = StopReason::QuestionCapFallback;
            break;
        }
        if (result.nodes >= static_cast<std::uint64_t>(options.node_budget)) {
            result.move = fallback_move;
            result.reason = StopReason::BudgetFallback;
            break;
        }

        const Move& move = result.order[index];
        std::uint64_t nodes = 0;
        const auto [score, known] = judge_candidate(position, move, options, nodes);
        result.nodes += nodes;

        const bool accepted = known && score >= threshold_for_lap(options, lap);
        QuestionRecord record;
        record.move = move;
        record.index = index;
        record.lap = lap;
        record.score = known ? score : 0;
        record.known = known;
        record.accepted = accepted;
        record.rejected_before = result.questions.size();
        record.nodes = nodes;
        result.questions.push_back(record);

        if (accepted) {
            result.move = move;
            result.reason = StopReason::Accepted;
            break;
        }

        // 全候補がNOなら先頭へ戻り、周回を1つ増やす。
        ++index;
        if (index == result.order.size()) {
            index = 0;
            ++lap;
            if (lap > options.max_laps) {
                lap = options.max_laps; // 使った周回数は上限で止める
                result.move = fallback_move;
                result.reason = StopReason::LapCapFallback;
                break;
            }
        }
    }
    result.laps = lap;
    result.fallback = result.reason != StopReason::Accepted;
    return result;
}

/* {"責務": "compare_orders: 同じ局面と設定で、正準順・逆順・seed付き順の3つの選択を行い、順序への感度を求める", "処理": ["1: 候補順だけを変えた設定を3つ作る", "2: 各設定で select する", "3: 指した手が3つとも同じかを求める"], "引数": {"position": "局面（変更しない）", "options": "設定（order は3つの比較で上書きする）"}, "戻り値": {"comparison": "3つの結果と一致の有無"}, "副作用": "なし", "エラー": "設定が不正ならinvalid_argument"} */
OrderComparison SequentialAcceptSelector::compare_orders(const shogi::Position& position,
                                                         const SequentialAcceptOptions& options) const {
    validate_options(options);
    OrderComparison comparison;
    SequentialAcceptOptions set = options;
    set.order = OrderMethod::Canonical;
    comparison.canonical = select(position, set);
    set.order = OrderMethod::Reverse;
    comparison.reverse = select(position, set);
    set.order = OrderMethod::Shuffled;
    comparison.shuffled = select(position, set);
    const auto equal_optional = [](const std::optional<Move>& a, const std::optional<Move>& b) {
        if (!a || !b)
            return a.has_value() == b.has_value();
        return same_move(*a, *b);
    };
    comparison.same_move = equal_optional(comparison.canonical.move, comparison.reverse.move) &&
                           equal_optional(comparison.canonical.move, comparison.shuffled.move);
    return comparison;
}

/* {"責務": "judge_candidate: 1候補の着手後の局面をαβ探索し、根の視点の評価値と評価が得られたかを求める", "処理": ["1: 相手に合法手が無ければ詰みとして評価を確定する", "2: 指定の深さまで探索し、1手でも深さが得られたら評価値を使う"], "引数": {"position": "根の局面", "move": "評価する合法手", "options": "設定", "nodes": "使ったノード数を加算する先"}, "戻り値": {"judged": "評価値（根の視点）と、評価が得られたかの組"}, "副作用": "nodesに探索ノード数を加算する", "エラー": "なし"} */
std::pair<int, bool> SequentialAcceptSelector::judge_candidate(const shogi::Position& position, const Move& move,
                                                               const SequentialAcceptOptions& options,
                                                               std::uint64_t& nodes) const {
    const shogi::Position child = position.after_move(move);
    // 相手に合法手が無い時は、この着手で詰んでいる。
    if (shogi::generate_legal_moves(child).empty())
        return {alpha_beta::kMateScore, true};
    const alpha_beta::AlphaBetaSearch searcher(evaluator_);
    alpha_beta::SearchOptions search_options;
    search_options.max_depth = options.child_depth;
    search_options.node_limit = options.node_limit;
    const alpha_beta::SearchResult found = searcher.search(child, search_options);
    nodes += found.nodes;
    // 深さ1も完了しなかった評価は値が無いので、NOとして扱う。
    if (found.depth_reached < 1)
        return {0, false};
    return {-found.score, true};
}

/* {"責務": "canonical_key: 指し手の正準キーを返す（stableな並べ替えの基準）", "処理": ["1: 移動元の位置（打ちは100で最後）、移動先の位置、成りの有無（不成が先、成りが後）、打つ駒の種類の順のタプルにする"], "引数": {"move": "指し手"}, "戻り値": {"key": "移動元・移動先・成り・打つ駒のタプル"}, "副作用": "なし", "エラー": "なし"} */
std::tuple<int, int, int, int> canonical_key(const Move& move) {
    const int from = move.from ? move.from->file * 10 + move.from->rank : 100;
    const int to = move.to.file * 10 + move.to.rank;
    return {from, to, move.promote ? 1 : 0, static_cast<int>(move.drop_piece)};
}

/* {"責務": "canonical_order: 合法手を正準キーの昇順へ並べ替える", "処理": ["1: canonical_key で昇順に安定ソートする"], "引数": {"moves": "並べ替える合法手（変更される）"}, "戻り値": {}, "副作用": "movesの順が変わる", "エラー": "なし"} */
void canonical_order(std::vector<Move>& moves) {
    std::stable_sort(moves.begin(), moves.end(),
                     [](const Move& a, const Move& b) { return canonical_key(a) < canonical_key(b); });
}

/* {"責務": "order_moves: 合法手を指定の方式で並べる", "処理": ["1: 正準順に並べる", "2: Reverseなら逆順にする", "3: Shuffledならseedで Fisher-Yates の並べ替えをする"], "引数": {"moves": "合法手", "method": "候補順の方式", "seed": "Shuffled の乱数seed"}, "戻り値": {"ordered": "並べた候補順"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Move> order_moves(std::vector<Move> moves, OrderMethod method, std::uint64_t seed) {
    canonical_order(moves);
    if (method == OrderMethod::Reverse)
        std::reverse(moves.begin(), moves.end());
    else if (method == OrderMethod::Shuffled)
        shuffled_in_seed_order(moves, seed);
    return moves;
}

/* {"責務": "stop_reason_name: 停止理由の表示名（記録用）を返す", "処理": ["1: 列挙値を英小文字の名前へ変換する"], "引数": {"reason": "停止理由"}, "戻り値": {"name": "英小文字の名前"}, "副作用": "なし", "エラー": "なし"} */
std::string stop_reason_name(StopReason reason) {
    switch (reason) {
    case StopReason::Accepted:
        return "accepted";
    case StopReason::LapCapFallback:
        return "lap_cap_fallback";
    case StopReason::QuestionCapFallback:
        return "question_cap_fallback";
    case StopReason::BudgetFallback:
        return "budget_fallback";
    case StopReason::NoLegalMove:
        return "no_legal_move";
    }
    return "unknown";
}

/* {"責務": "trace_to_json: 選択の記録を可視化用のJSON文字列にする", "処理": ["1: 停止理由・指した手・周回数・fallbackの有無・ノード数を並べる", "2: 質問の記録を順に並べる"], "引数": {"result": "select が返した記録"}, "戻り値": {"json": "1行のJSON文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string trace_to_json(const SequentialAcceptResult& result) {
    std::string out = "{\"reason\":\"" + stop_reason_name(result.reason) + "\"";
    out += ",\"move\":" + (result.move ? "\"" + shogi::move_to_usi(*result.move) + "\"" : std::string("null"));
    out += ",\"laps\":" + std::to_string(result.laps);
    out += ",\"fallback\":" + std::string(result.fallback ? "true" : "false");
    out += ",\"nodes\":" + std::to_string(result.nodes);
    out += ",\"questions\":[";
    for (std::size_t i = 0; i < result.questions.size(); ++i) {
        const QuestionRecord& q = result.questions[i];
        if (i > 0)
            out += ',';
        out += "{\"move\":\"" + shogi::move_to_usi(q.move) + "\",\"index\":" + std::to_string(q.index) +
               ",\"lap\":" + std::to_string(q.lap) + ",\"score\":" + std::to_string(q.score) +
               ",\"known\":" + (q.known ? "true" : "false") + ",\"accepted\":" + (q.accepted ? "true" : "false") +
               ",\"rejected_before\":" + std::to_string(q.rejected_before) + ",\"nodes\":" + std::to_string(q.nodes) +
               "}";
    }
    out += "]}";
    return out;
}

/* {"責務": "pure_options: 純粋版の設定（既定値）を返す", "処理": ["1: 既定の SequentialAcceptOptions を返す（正準順、下限0、周回と質問と予算は仮値（#322 で確定）)"], "引数": {}, "戻り値": {"options": "純粋版の既定設定"}, "副作用": "なし", "エラー": "なし"} */
SequentialAcceptOptions pure_options() {
    return SequentialAcceptOptions{};
}

} // namespace kadoka::sequential_accept
