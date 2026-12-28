#include "kadoka/not_minus/not_minus_selector.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::not_minus {

namespace {

/* {"責務": "kMaxChildDepth: child_depth の上限（64）。1手の評価に使う探索時間が際限なく伸びないよう、探索の深さをこの値以下に抑える", "補足": "stability は child_depth + 1 まで読むため、実際に探索される最大の深さは 65 になる。int の加算に溢れの危険は無い"} */
constexpr int kMaxChildDepth = 64;

/* {"責務": "validate_options: 探索の設定が使える値か検査する", "処理": ["1: child_depthが1未満なら例外にする", "2: child_depthが kMaxChildDepth を超えたら例外にする", "3: node_limitが1未満なら例外にする"], "引数": {"options": "検査する設定"}, "戻り値": {}, "副作用": "なし", "エラー": "child_depthが1未満または64超、node_limitが1未満ならinvalid_argument"} */
void validate_options(const NotMinusOptions& options) {
    if (options.child_depth <= 0)
        throw std::invalid_argument("child_depth must be 1 or more");
    if (options.child_depth > kMaxChildDepth)
        throw std::invalid_argument("child_depth must be 64 or less");
    if (options.node_limit <= 0)
        throw std::invalid_argument("node_limit must be 1 or more");
}

/* {"責務": "find_legal_move: 指し手が局面の合法手の1つかを調べ、合法ならその合法手の表現を返す", "処理": ["1: 合法手を生成する", "2: 移動元・移動先・打つ駒・成りが一致する手を探す"], "引数": {"position": "局面", "move": "調べる手"}, "戻り値": {"legal": "合法手と一致した手（無ければ空）"}, "副作用": "なし", "エラー": "なし"} */
std::optional<Move> find_legal_move(const shogi::Position& position, const Move& move) {
    for (const Move& legal : shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote)
            return legal;
    }
    return std::nullopt;
}

/* {"責務": "mix64: 64bit 値を splitmix64 の仕上げで混ぜる（小さな差も全ビットに広げる）", "処理": ["1: 乗算定数と xor-shift を 2 段かける"], "引数": {"value": "混ぜる値"}, "戻り値": {"mixed": "混ぜた値"}, "副作用": "なし", "エラー": "なし"} */
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

} // namespace

/* {"責務": "NotMinusSelector: 評価関数を参照して選択器を作る", "引数": {"evaluator": "候補の評価に使う評価関数（呼び出し中に寿命が尽きないこと）"}, "戻り値": {"selector": "作った選択器"}, "副作用": "なし", "エラー": "なし"} */
NotMinusSelector::NotMinusSelector(const alpha_beta::Evaluator& evaluator) : evaluator_(evaluator) {}

/* {"責務": "select_with_evaluation: 外から与えた評価値で、ノットマイナスの規則（ランダム順・0以上で即採用・fallback）を適用する", "処理": ["1: 全合法手を列挙し、seedでシャッフルする", "2: 順に評価し、完了した評価値が0以上の最初の手を採用して止まる", "3: 採用が無く全候補が完了していれば、最大評価の手を選ぶ", "4: 未完了の候補があれば、完了した最大評価の手、完了が無ければ順の先頭を選ぶ"], "引数": {"position": "局面（変更しない）", "seed": "候補順を決める乱数源", "evaluate": "候補の評価入力"}, "戻り値": {"result": "選んだ手と記録（nodesは0）"}, "副作用": "evaluate を順に呼ぶ", "エラー": "evaluate が空なら invalid_argument"} */
NotMinusResult select_with_evaluation(const shogi::Position& position, std::uint64_t seed,
                                      const CandidateEvaluation& evaluate) {
    if (!evaluate)
        throw std::invalid_argument("evaluate must not be empty");

    NotMinusResult result;
    result.order = shogi::generate_legal_moves(position);
    shuffled_order(result.order, seed);
    if (result.order.empty()) {
        result.reason = StopReason::NoLegalMove;
        return result;
    }

    bool any_incomplete = false;
    for (std::size_t index = 0; index < result.order.size(); ++index) {
        const Move& move = result.order[index];
        const std::optional<int> score = evaluate(move);
        // 未完了の評価は値を持たないため、記録の評価値は0にして確定扱いにしない。
        const CandidateTrace trace{move, score.value_or(0), score.has_value()};
        result.evaluated.push_back(trace);
        if (!trace.complete)
            any_incomplete = true;

        // 根の視点で0以上の最初の手を即採用し、残りの候補は評価しない。
        if (trace.complete && trace.score >= 0) {
            result.move = move;
            result.reason = StopReason::Accepted;
            result.accepted_index = index;
            result.satisfaction_margin = trace.score;
            return result;
        }
    }

    // 採用が無い時は、完了した評価の中で最大の手を選ぶ（同点は順の先の手）。
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < result.evaluated.size(); ++i) {
        const CandidateTrace& trace = result.evaluated[i];
        if (!trace.complete)
            continue;
        if (!best || trace.score > result.evaluated[*best].score)
            best = i;
    }

    if (best) {
        result.move = result.evaluated[*best].move;
        result.satisfaction_margin = result.evaluated[*best].score;
        result.reason = any_incomplete ? StopReason::IncompleteFallback : StopReason::AllNegativeFallback;
    } else {
        // 完了した評価が1つも無いため、順の先頭の手を選ぶ。
        result.move = result.order.front();
        result.satisfaction_margin = 0;
        result.reason = StopReason::IncompleteFallback;
    }
    return result;
}

/* {"責務": "select: αβ探索を評価入力にして、ノットマイナスの方式で1手を選び、記録を返す", "処理": ["1: 設定を検証する", "2: evaluate_candidate を評価入力にして select_with_evaluation を呼ぶ", "3: 探索ノード数の合計を記録に入れる"], "引数": {"position": "局面（変更しない）", "options": "深さ・ノード上限・seed"}, "戻り値": {"result": "選んだ手・停止理由・候補順と評価の記録"}, "副作用": "なし（局面は変更しない）", "エラー": "child_depth・node_limitが0以下、またはchild_depthが64超ならinvalid_argument"} */
NotMinusResult NotMinusSelector::select(const shogi::Position& position, const NotMinusOptions& options) const {
    validate_options(options);

    std::uint64_t nodes = 0;
    NotMinusResult result = select_with_evaluation(position, options.seed, [&](const Move& move) -> std::optional<int> {
        const CandidateTrace trace = evaluate_candidate(position, move, options.child_depth, options.node_limit, nodes);
        if (!trace.complete)
            return std::nullopt;
        return trace.score;
    });
    result.nodes = nodes;
    return result;
}

/* {"責務": "reanalyze: 全合法手を打ち切らずに評価し、選んだ手の順位・後悔・PositiveMoveDensityを求める（accepted-rank reanalysis）", "処理": ["1: 設定を検証する", "2: 全合法手を child_depth で評価する", "3: 全候補が確定した時だけ、最大評価と選んだ手の順位（1+より大きい評価の数）と後悔を求める"], "引数": {"position": "局面（変更しない）", "options": "深さ・ノード上限（seedは使わない）", "selected": "順位を求める手。空なら順位を求めない"}, "戻り値": {"result": "全候補の評価と順位・後悔・密度"}, "副作用": "なし", "エラー": "設定が不正ならinvalid_argument。selectedが合法手でなければinvalid_argument"} */
ReanalysisResult NotMinusSelector::reanalyze(const shogi::Position& position, const NotMinusOptions& options,
                                             const std::optional<Move>& selected) const {
    validate_options(options);

    ReanalysisResult result;
    const std::vector<Move> moves = shogi::generate_legal_moves(position);
    std::vector<int> confirmed;
    for (const Move& move : moves) {
        const CandidateTrace trace =
            evaluate_candidate(position, move, options.child_depth, options.node_limit, result.nodes);
        result.all.push_back(trace);
        if (trace.complete)
            confirmed.push_back(trace.score);
        else
            result.complete = false;
    }

    if (!confirmed.empty())
        result.best_score = *std::max_element(confirmed.begin(), confirmed.end());
    result.positive_move_density = positive_move_density(confirmed);

    if (selected) {
        const auto found = std::find_if(result.all.begin(), result.all.end(), [&](const CandidateTrace& trace) {
            return trace.move.from == selected->from && trace.move.to == selected->to &&
                   trace.move.drop_piece == selected->drop_piece && trace.move.promote == selected->promote;
        });
        if (found == result.all.end())
            throw std::invalid_argument("selected move must be legal in the position");
        // 全候補が確定した時だけ順位を定める。同点は同じ順位になる。
        if (result.complete && found->complete) {
            const int selected_score = found->score;
            const auto greater = std::count_if(confirmed.begin(), confirmed.end(),
                                               [selected_score](int score) { return score > selected_score; });
            result.selected_rank = static_cast<std::size_t>(1 + greater);
            result.regret = result.best_score - selected_score;
        }
    }
    return result;
}

/* {"責務": "stability: 1手の評価が探索の深さを1つ増やしても0の同じ側に残るかを記録する（threshold stability）", "処理": ["1: 設定と手の合法性を検証する", "2: child_depth と child_depth+1 で評価する", "3: 両方が確定し、0以上か否かが一致すればstableにする"], "引数": {"position": "局面（変更しない）", "move": "評価する合法手", "options": "深さ・ノード上限"}, "戻り値": {"result": "2深さの評価と安定性の記録"}, "副作用": "なし", "エラー": "設定が不正、または手が合法でなければinvalid_argument"} */
StabilityResult NotMinusSelector::stability(const shogi::Position& position, const Move& move,
                                            const NotMinusOptions& options) const {
    validate_options(options);
    const std::optional<Move> legal = find_legal_move(position, move);
    if (!legal)
        throw std::invalid_argument("move must be legal in the position");

    StabilityResult result;
    const CandidateTrace shallow =
        evaluate_candidate(position, *legal, options.child_depth, options.node_limit, result.nodes);
    const CandidateTrace deep =
        evaluate_candidate(position, *legal, options.child_depth + 1, options.node_limit, result.nodes);
    result.shallow_score = shallow.score;
    result.shallow_complete = shallow.complete;
    result.deep_score = deep.score;
    result.deep_complete = deep.complete;
    result.stable = shallow.complete && deep.complete && ((shallow.score >= 0) == (deep.score >= 0));
    if (shallow.complete && deep.complete)
        result.zero_distance = std::min(std::abs(shallow.score), std::abs(deep.score));
    return result;
}

/* {"責務": "benchmark: 複数の局面でselectと再評価を行い、ノットマイナスの指標を集計する", "処理": ["1: 各局面で select する", "2: 同じ局面を reanalyze し、選んだ手の順位と後悔を得る", "3: 指標を平均と割合にまとめる"], "引数": {"positions": "評価する局面の列（変更しない）", "options": "深さ・ノード上限・seed"}, "戻り値": {"summary": "局面ごとの指標の集計"}, "副作用": "なし", "エラー": "設定が不正ならinvalid_argument"} */
BenchmarkSummary NotMinusSelector::benchmark(std::span<const shogi::Position> positions,
                                             const NotMinusOptions& options) const {
    validate_options(options);
    BenchmarkSummary summary;
    summary.positions = positions.size();
    if (positions.empty())
        return summary;

    double sum_evaluated = 0.0;
    double sum_savings = 0.0;
    double sum_margin = 0.0;
    double sum_density = 0.0;
    double sum_rank = 0.0;
    double sum_regret = 0.0;
    std::size_t all_negative = 0;
    std::size_t fallback = 0;
    std::size_t density_count = 0;

    for (const shogi::Position& position : positions) {
        const NotMinusResult selected = select(position, options);
        summary.nodes += selected.nodes;
        sum_evaluated += static_cast<double>(selected.evaluated.size());
        sum_savings += search_savings(selected.evaluated.size(), selected.order.size());
        // 完了した評価が1つも無い局面の仮の余裕は平均に入れず、件数だけ残す。完了した評価がある局面は未完了の候補があっても平均に入れる（#358）。
        const bool has_complete = std::any_of(selected.evaluated.begin(), selected.evaluated.end(),
                                              [](const CandidateTrace& trace) { return trace.complete; });
        if (has_complete)
            sum_margin += selected.satisfaction_margin;
        else
            ++summary.incomplete_count;
        if (selected.reason == StopReason::AllNegativeFallback)
            ++all_negative;
        if (selected.reason == StopReason::AllNegativeFallback || selected.reason == StopReason::IncompleteFallback)
            ++fallback;

        const ReanalysisResult reanalysis = reanalyze(position, options, selected.move);
        summary.nodes += reanalysis.nodes;
        // 再評価が確定した局面だけを密度の平均と件数に入れる。未確定の局面は確定した候補だけの密度になるため除く（#358）。
        if (reanalysis.complete && !reanalysis.all.empty()) {
            sum_density += reanalysis.positive_move_density;
            ++density_count;
        }
        if (reanalysis.selected_rank && reanalysis.regret) {
            sum_rank += static_cast<double>(*reanalysis.selected_rank);
            sum_regret += static_cast<double>(*reanalysis.regret);
            ++summary.ranked_positions;
        }
    }

    const auto count = static_cast<double>(positions.size());
    summary.mean_evaluated = sum_evaluated / count;
    summary.mean_search_savings = sum_savings / count;
    summary.all_negative_rate = static_cast<double>(all_negative) / count;
    summary.fallback_rate = static_cast<double>(fallback) / count;
    // 平均の分母は、完了した評価がある局面数（全体から incomplete_count を引いた数）。
    const std::size_t counted = positions.size() - summary.incomplete_count;
    if (counted > 0)
        summary.mean_satisfaction_margin = sum_margin / static_cast<double>(counted);
    if (density_count > 0)
        summary.mean_positive_density = sum_density / static_cast<double>(density_count);
    if (summary.ranked_positions > 0) {
        const auto ranked = static_cast<double>(summary.ranked_positions);
        summary.mean_selected_rank = sum_rank / ranked;
        summary.mean_regret = sum_regret / ranked;
    }
    return summary;
}

/* {"責務": "evaluate_candidate: 1候補の着手後の局面をαβ探索し、根の視点の評価値と完了の有無を求める", "処理": ["1: 相手に合法手が無ければ詰みとして確定する", "2: 指定の深さで探索し、深さに届いた時だけ確定する"], "引数": {"position": "根の局面", "move": "評価する合法手", "depth": "子局面の探索深さ", "node_limit": "探索ノード数の上限", "nodes": "使ったノード数を加算する先"}, "戻り値": {"trace": "候補の評価値と完了の有無"}, "副作用": "nodesに探索ノード数を加算する", "エラー": "なし"} */
CandidateTrace NotMinusSelector::evaluate_candidate(const shogi::Position& position, const Move& move, int depth,
                                                    std::int64_t node_limit, std::uint64_t& nodes) const {
    CandidateTrace trace{move, 0, false};
    const shogi::Position child = position.after_move(move);

    // 相手に合法手が無い時は、この着手で詰んでいる（探索は不要で、評価は確定している）。
    if (shogi::generate_legal_moves(child).empty()) {
        trace.score = alpha_beta::kMateScore;
        trace.complete = true;
        return trace;
    }

    const alpha_beta::AlphaBetaSearch searcher(evaluator_);
    alpha_beta::SearchOptions search_options;
    search_options.max_depth = depth;
    search_options.node_limit = node_limit;
    const alpha_beta::SearchResult found = searcher.search(child, search_options);
    nodes += found.nodes;
    // 指定の深さまで完了した時だけ確定値とする。ノード上限で途中で切れた値は境界として扱い、確定しない。
    if (found.depth_reached == depth) {
        trace.score = -found.score;
        trace.complete = true;
    }
    return trace;
}

/* {"責務": "shuffled_order: 合法手の列をseedで決まる順へ並べ替える（Fisher-Yatesで重複なし）", "処理": ["1: 乱数生成器をseedで作る", "2: 末尾から順に、剰余 % i による近似の添字（0以上i未満）と交換する。一様ではないが、64bit の乱数では偏りは約 i/2^64 で、影響は無視できる大きさ"], "引数": {"moves": "並べ替える合法手（変更される）", "seed": "乱数seed"}, "戻り値": {}, "副作用": "movesの順が変わる", "エラー": "なし"} */
void shuffled_order(std::vector<Move>& moves, std::uint64_t seed) {
    // mt19937_64 の出力は規格で決まっているため、処理系によらず同じ順になる。
    std::mt19937_64 generator(seed);
    for (std::size_t i = moves.size(); i > 1; --i) {
        const auto j = static_cast<std::size_t>(generator() % i);
        std::swap(moves[i - 1], moves[j]);
    }
}

/* {"責務": "derive_seed: 大域seed・参加者・対局・手数から候補順用のseedを作る。値の組が違えば別のseedになるように混ぜる", "処理": ["1: 大域seedを splitmix64 で混ぜる", "2: 参加者・対局・手数を順に加えるたび、その都度 splitmix64 で混ぜる"], "引数": {"global_seed": "大域seed", "participant_id": "参加者番号", "game_id": "対局番号", "ply": "手数"}, "戻り値": {"seed": "候補順に使うseed"}, "副作用": "なし", "エラー": "なし"} */
std::uint64_t derive_seed(std::uint64_t global_seed, std::uint64_t participant_id, std::uint64_t game_id,
                          std::uint64_t ply) {
    // 単純な加算だと (参加者 1, 対局 0) と (参加者 0, 対局 1) が同じ seed になるため、段ごとに混ぜる。
    std::uint64_t state = mix64(global_seed);
    state = mix64(state ^ participant_id);
    state = mix64(state ^ game_id);
    return mix64(state ^ ply);
}

/* {"責務": "positive_move_density: 評価値のうち0以上の割合を返す（PositiveMoveDensity）", "処理": ["1: 0以上の評価値の個数を数える", "2: 評価値の個数で割る"], "引数": {"scores": "評価値の一覧（根の視点）"}, "戻り値": {"density": "0以上の割合。評価値が無ければ0"}, "副作用": "なし", "エラー": "なし"} */
double positive_move_density(std::span<const int> scores) {
    if (scores.empty())
        return 0.0;
    const auto count = static_cast<double>(std::count_if(scores.begin(), scores.end(), [](int s) { return s >= 0; }));
    return count / static_cast<double>(scores.size());
}

/* {"責務": "exact_bound: 確定した評価値を、下限と上限が同じ値の区間として表す", "処理": ["1: 評価値を下限と上限の両方に入れる"], "引数": {"score": "確定した評価値（根の視点）"}, "戻り値": {"bound": "同じ値の区間"}, "副作用": "なし", "エラー": "なし"} */
ScoreBound exact_bound(const int score) {
    return ScoreBound{score, score};
}

/* {"責務": "classify_bound: 区間が0の境界に対してどの判定になるかを返す（閾値証明の判定。探索はしない）", "処理": ["1: lowerがupperより大きければ不正として例外にする", "2: 下限が0以上ならAccept", "3: 上限が0未満ならReject", "4: どちらでもなければUndecided"], "引数": {"bound": "評価値の区間（lower <= upper）"}, "戻り値": {"verdict": "判定"}, "副作用": "なし", "エラー": "lowerがupperより大きい場合 std::invalid_argument"} */
BoundVerdict classify_bound(const ScoreBound& bound) {
    if (bound.lower > bound.upper)
        throw std::invalid_argument("score bound requires lower <= upper");
    if (bound.lower >= 0)
        return BoundVerdict::Accept;
    if (bound.upper < 0)
        return BoundVerdict::Reject;
    return BoundVerdict::Undecided;
}

/* {"責務": "accept_with_margin: 評価値から余裕を引いた値が0以上かで採用するかを判定する（安全版の判定。余裕0は公式の score >= 0 と同じ）", "処理": ["1: 余裕が0未満なら不正として例外にする", "2: 評価値から余裕を64bitで引き、0以上なら採用する"], "引数": {"score": "評価値（根の視点）", "margin": "0からの余裕（0以上。公式の既定は0）"}, "戻り値": {"accepted": "採用するならtrue"}, "副作用": "なし", "エラー": "marginが負なら std::invalid_argument"} */
bool accept_with_margin(const int score, const int margin) {
    if (margin < 0)
        throw std::invalid_argument("margin must be 0 or more");
    // 符号付き整数の溢れを避けるため64bitで引く（既定の余裕0では score >= 0 と同じ）
    return static_cast<std::int64_t>(score) - static_cast<std::int64_t>(margin) >= 0;
}

/* {"責務": "search_savings: 評価を省略できた割合を返す（SearchSavings）", "処理": ["1: 合法手が0なら0を返す", "2: 1から評価した候補数÷合法手数を引く（0未満は0）"], "引数": {"evaluated": "実際に評価した候補数", "legal": "合法手の数"}, "戻り値": {"savings": "省略した割合（0以上1以下）"}, "副作用": "なし", "エラー": "なし"} */
double search_savings(std::size_t evaluated, std::size_t legal) {
    if (legal == 0)
        return 0.0;
    const double ratio = static_cast<double>(evaluated) / static_cast<double>(legal);
    return std::max(0.0, 1.0 - ratio);
}

/* {"責務": "stop_reason_name: 停止理由の表示名（ログと記録用）を返す", "処理": ["1: 列挙値を対応する英小文字の名前へ変換する"], "引数": {"reason": "停止理由"}, "戻り値": {"name": "英小文字の名前"}, "副作用": "なし", "エラー": "なし"} */
std::string stop_reason_name(StopReason reason) {
    switch (reason) {
    case StopReason::Accepted:
        return "accepted";
    case StopReason::AllNegativeFallback:
        return "all_negative_fallback";
    case StopReason::IncompleteFallback:
        return "incomplete_fallback";
    case StopReason::NoLegalMove:
        return "no_legal_move";
    }
    return "unknown";
}

/* {"責務": "trace_to_json: 選択の記録を#323の可視化が読むJSON文字列にする", "処理": ["1: 停止理由・採用した手・採用添字・満足の余裕・ノード数を並べる", "2: 候補順と評価した接頭辞を、USI文字列と評価値の配列にする"], "引数": {"result": "select が返した記録"}, "戻り値": {"json": "1行のJSON文字列（キー: reason, move, accepted_index, satisfaction_margin, nodes, order, evaluated）"}, "副作用": "なし", "エラー": "なし"} */
std::string trace_to_json(const NotMinusResult& result) {
    std::string out = "{\"reason\":\"" + stop_reason_name(result.reason) + "\"";
    out += ",\"move\":" + (result.move ? "\"" + shogi::move_to_usi(*result.move) + "\"" : std::string("null"));
    out +=
        ",\"accepted_index\":" + (result.accepted_index ? std::to_string(*result.accepted_index) : std::string("null"));
    out += ",\"satisfaction_margin\":" + std::to_string(result.satisfaction_margin);
    out += ",\"nodes\":" + std::to_string(result.nodes);

    out += ",\"order\":[";
    for (std::size_t i = 0; i < result.order.size(); ++i) {
        if (i > 0)
            out += ',';
        out += "\"" + shogi::move_to_usi(result.order[i]) + "\"";
    }
    out += "],\"evaluated\":[";
    for (std::size_t i = 0; i < result.evaluated.size(); ++i) {
        const CandidateTrace& trace = result.evaluated[i];
        if (i > 0)
            out += ',';
        out += "{\"move\":\"" + shogi::move_to_usi(trace.move) + "\",\"score\":" + std::to_string(trace.score) +
               ",\"complete\":" + (trace.complete ? "true" : "false") + "}";
    }
    out += "]}";
    return out;
}

/* {"責務": "pure_reference_options: 参照版の設定（既定値）を返す", "処理": ["1: 既定の NotMinusOptions を返す"], "引数": {}, "戻り値": {"options": "参照版の既定設定"}, "副作用": "なし", "エラー": "なし"} */
NotMinusOptions pure_reference_options() {
    return NotMinusOptions{};
}

} // namespace kadoka::not_minus
