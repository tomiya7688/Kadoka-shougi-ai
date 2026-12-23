#include "kadoka/sequential_accept/sequential_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::sequential_accept {

namespace {

/* 詰みと反則の評価値（#322 初期値。通常の駒得の範囲を大きく超える値にする） */
constexpr int kDecisiveCp = 100000; /* #322 初期値 */

/* 持ち駒の順（Hands の並び）に対応する駒の価値（#322 初期値、cp） */
constexpr std::array<int, 7> kHandValueCp{100, 300, 300, 400, 500, 800, 1000}; /* #322 初期値 */

/*
{
  "責務": { "piece_value_cp": "盤上の駒種の価値を cp で返す（#322 初期値）" },
  "引数": { "type": "駒種" },
  "戻り値": { "value_cp": "駒の価値。玉は 0" }
}
*/
int piece_value_cp(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 100; /* #322 初期値 */
    case PieceType::Lance:
    case PieceType::Knight:
        return 300; /* #322 初期値 */
    case PieceType::Silver:
        return 400; /* #322 初期値 */
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 500; /* #322 初期値 */
    case PieceType::Bishop:
        return 800; /* #322 初期値 */
    case PieceType::Rook:
        return 1000; /* #322 初期値 */
    case PieceType::Horse:
        return 1000; /* #322 初期値 */
    case PieceType::Dragon:
        return 1200; /* #322 初期値 */
    case PieceType::King:
    case PieceType::None:
        return 0; /* #322 初期値 */
    }
    return 0; /* #322 初期値 */
}

/*
{
  "責務": { "material_cp": "局面の駒割りを、指定の手番側から見た cp で返す" },
  "処理": [
    "盤上の駒を、指定の色なら加算、相手の色なら減算する",
    "持ち駒を、同じ規則で持ち駒の価値を加減する"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "見る側の色"
  },
  "戻り値": { "material": "駒割り（cp）" }
}
*/
int material_cp(const Position& position, Color root) {
    int total = 0;
    for (const Piece& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        const int value = piece_value_cp(piece.type);
        total += piece.color == root ? value : -value;
    }
    const Hands& hands = position.hands();
    for (std::size_t index = 0; index < kHandValueCp.size(); ++index) {
        total += static_cast<int>(hands.black[index]) * kHandValueCp[index] * (root == Color::Black ? 1 : -1);
        total += static_cast<int>(hands.white[index]) * kHandValueCp[index] * (root == Color::White ? 1 : -1);
    }
    return total;
}

/*
{
  "責務": { "canonical_key": "合法手を正準順に並べるための安定したキーを作る" },
  "処理": [
    "移動元のある手を先に、駒打ちを後にする",
    "移動元の筋・段、移動先の筋・段、成りの有無、駒打ちの駒種の順に並べる"
  ],
  "引数": { "move": "合法手" },
  "戻り値": { "key": "比較用の整数の列" }
}
*/
std::array<int, 7> canonical_key(const Move& move) {
    const bool has_from = move.from.has_value();
    return {has_from ? 0 : 1,
            has_from ? static_cast<int>(move.from->file) : 0,
            has_from ? static_cast<int>(move.from->rank) : 0,
            static_cast<int>(move.to.file),
            static_cast<int>(move.to.rank),
            move.promote ? 1 : 0,
            static_cast<int>(move.drop_piece)};
}

/*
{
  "責務": { "same_move": "2 つの手が同じかを全フィールドで比べる" },
  "引数": { "lhs": "一方の手", "rhs": "もう一方の手" },
  "戻り値": { "same": "同じ手なら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "order_name": "順序の種類を info 用の名前にする" },
  "引数": { "order": "順序の種類" },
  "戻り値": { "name": "固定名" }
}
*/
const char* order_name(CandidateOrder order) {
    switch (order) {
    case CandidateOrder::Canonical:
        return "canonical";
    case CandidateOrder::Reverse:
        return "reverse";
    case CandidateOrder::Seeded:
        return "seeded";
    }
    return "unknown";
}

/*
{
  "責務": { "stop_name": "停止理由を info 用の名前にする" },
  "引数": { "reason": "停止理由" },
  "戻り値": { "name": "固定名" }
}
*/
const char* stop_name(StopReason reason) {
    switch (reason) {
    case StopReason::Accepted:
        return "accepted";
    case StopReason::LapCap:
        return "lap_cap";
    case StopReason::QuestionCap:
        return "question_cap";
    case StopReason::TimeLimit:
        return "time_limit";
    case StopReason::Cancel:
        return "cancel";
    case StopReason::NoCandidates:
        return "no_legal_moves";
    }
    return "unknown";
}

/*
{
  "責務": { "repetition_score_cp": "千日手の判定結果を、根の手番から見た評価値にする" },
  "処理": [
    "通常の千日手は 0",
    "連続王手の千日手は、反則側が根の手番なら負け、相手なら勝ち"
  ],
  "引数": {
    "status": "Core の千日手判定",
    "root": "根の手番"
  },
  "戻り値": { "score_cp": "評価値。判定が無ければ空" }
}
*/
std::optional<int> repetition_score_cp(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -kDecisiveCp : kDecisiveCp;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -kDecisiveCp : kDecisiveCp;
    }
    return std::nullopt;
}

/*
{
  "責務": { "candidate_score_cp": "候補の手を指した後の局面を、根の手番から見た評価値にする（受理判定器）" },
  "処理": [
    "指した後の局面が終端なら、勝ちは +decisive、負けは -decisive",
    "history があれば千日手を Core で判定し、結果を評価値にする",
    "相手の全ての合法手について駒割りを調べ、最も悪い値から指す前の駒割りを引いた値を返す"
  ],
  "引数": {
    "root_position": "根の局面",
    "after": "候補の手を指した後の局面",
    "history": "実対局の履歴（空なら千日手を見ない）",
    "root": "根の手番"
  },
  "戻り値": { "score_cp": "評価値。大きいほど良い" },
  "補足": ["2 手先までの駒割りだけを見る。詰みの深い読みと学習は未実装（#322）"]
}
*/
int candidate_score_cp(const Position& root_position, const Position& after, std::span<const Position> history,
                       Color root) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(after);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        if (terminal.winner) {
            return *terminal.winner == root ? kDecisiveCp : -kDecisiveCp;
        }
        if (terminal.loser) {
            return *terminal.loser == root ? -kDecisiveCp : kDecisiveCp;
        }
        return 0;
    }
    if (!history.empty()) {
        std::vector<Position> with_after(history.begin(), history.end());
        with_after.push_back(after);
        const RepetitionResult repetition = adjudicate_repetition(with_after);
        if (const std::optional<int> repeated = repetition_score_cp(repetition.status, root)) {
            return *repeated;
        }
    }
    const std::vector<Move> replies = generate_legal_moves(after);
    int worst = material_cp(after, root);
    for (const Move& reply : replies) {
        const Position next = after.after_move(reply);
        worst = std::min(worst, material_cp(next, root));
    }
    return worst - material_cp(root_position, root);
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "探索を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point start, const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - start >= *limit;
}

} /* namespace */

/*
{
  "責務": { "decide_sequential_move": "Core の合法手を正準順に並べ、逐次 YES/NO で 1 手を決める" },
  "処理": [
    "根が終端なら指さずに終える（info に terminal を書く）",
    "合法手を正準順（移動元・移動先・成り・駒打ちの順）に並べ、先頭を規定の fallback として確保する",
    "受理判定器は、1 手指した後の局面を Core の終端判定・千日手判定で調べ、相手の最善応手後の駒得を評価値にする",
    "sequential_accept::run_sequential_accept で質問し、最初の YES の手を指す",
    "YES が無い停止では fallback（正準順の先頭）を指し、YES として数えない"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "node_limit は質問数の上限、time_limit は時間上限。depth_limit は使わない",
    "history": "実対局の局面履歴。空なら千日手の判定を省く。末尾は position と一致する",
    "config": "順序・閾値・上限の設定",
    "cancel": "中断旗。立っていれば次の質問の前に止まる"
  },
  "戻り値": { "decision": "選んだ手、評価値、停止理由、質問の記録" },
  "副作用": { "なし": "局面・履歴・中断旗を読むだけ" },
  "補足": [
    "合法手・終端・千日手は Core だけを使う（#322）",
    "時間切れ・中断・質問上限でも合法手を返す"
  ]
}
*/
SequentialDecision decide_sequential_move(const Position& position, const SearchLimits& limits,
                                          std::span<const Position> history, const SequentialConfig& config,
                                          const std::atomic<bool>& cancel) {
    SequentialDecision decision;
    SearchResult& result = decision.result;
    const auto started = std::chrono::steady_clock::now();

    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_sequential_accept_reject_v1 stop=terminal";
        return decision;
    }

    /* 合法手は Core の列挙を正準順に並べ、先頭を規定の fallback として最初に確保する */
    std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_sequential_accept_reject_v1 stop=no_legal_moves";
        return decision;
    }
    std::stable_sort(moves.begin(), moves.end(),
                     [](const Move& lhs, const Move& rhs) { return canonical_key(lhs) < canonical_key(rhs); });
    result.best_move = moves.front();

    /* node_limit は質問数の上限として扱い、質問数の硬い上限と合わせて小さい方を使う */
    SequentialConfig effective = config;
    if (limits.node_limit) {
        const std::uint64_t cap = *limits.node_limit;
        effective.max_questions = static_cast<std::uint32_t>(std::min<std::uint64_t>(effective.max_questions, cap));
    }

    const Color root = position.side_to_move();
    const AcceptJudge judge = [&](std::size_t ordered_position, const RejectionHistory&) {
        const Position after = position.after_move(moves[ordered_position]);
        return candidate_score_cp(position, after, history, root);
    };
    const StopCheck stop = [&]() -> std::optional<StopReason> {
        if (cancel.load(std::memory_order_relaxed)) {
            return StopReason::Cancel;
        }
        if (elapsed_over(started, limits.time_limit)) {
            return StopReason::TimeLimit;
        }
        return std::nullopt;
    };

    decision.trace = run_sequential_accept(moves.size(), effective, judge, stop);
    const SequentialTrace& trace = decision.trace;
    bool fallback = true;
    if (trace.accepted_position) {
        result.best_move = moves[*trace.accepted_position];
        result.score_cp = trace.log.back().score_cp;
        fallback = false;
    }
    result.nodes = trace.questions;
    result.depth = trace.laps;
    result.info = std::string("pure_sequential_accept_reject_v1 stop=") + stop_name(trace.reason) +
                  " questions=" + std::to_string(trace.questions) + " laps=" + std::to_string(trace.laps) +
                  " rejected=" + std::to_string(trace.rejections.rejected_count) +
                  " order=" + order_name(config.order) + " fallback=" + (fallback ? "1" : "0");
    return decision;
}

/*
{
  "責務": { "measure_order_sensitivity": "同じ局面群で 2 つの順序が選ぶ手の食い違いの割合を測る（順序依存性の測定）" },
  "処理": [
    "各局面で、順序 a と順序 b のそれぞれの設定で decide_sequential_move を呼ぶ",
    "best_move が異なった局面の数を、局面数で割る"
  ],
  "引数": {
    "positions": "測定する局面の列",
    "base": "順序以外の設定",
    "first": "順序 a",
    "second": "順序 b",
    "limits": "探索の上限"
  },
  "戻り値": { "rate": "食い違った局面の割合 [0,1]。局面が無ければ 0" }
}
*/
double measure_order_sensitivity(std::span<const Position> positions, const SequentialConfig& base,
                                 CandidateOrder first, CandidateOrder second, const SearchLimits& limits) {
    if (positions.empty()) {
        return 0.0;
    }
    const std::atomic<bool> never_cancel{false};
    std::size_t differing = 0;
    for (const Position& position : positions) {
        SequentialConfig a = base;
        a.order = first;
        SequentialConfig b = base;
        b.order = second;
        const SequentialDecision left = decide_sequential_move(position, limits, {}, a, never_cancel);
        const SequentialDecision right = decide_sequential_move(position, limits, {}, b, never_cancel);
        const Move& lm = left.result.best_move;
        const Move& rm = right.result.best_move;
        if (!same_move(lm, rm)) {
            ++differing;
        }
    }
    return static_cast<double>(differing) / static_cast<double>(positions.size());
}

/*
{
  "責務": { "SequentialAcceptEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "順序・閾値・上限の設定。既定値は #322 の初期値" }
}
*/
SequentialAcceptEngine::SequentialAcceptEngine(SequentialConfig config) : config_(config) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_sequential_accept_reject_v1" }
}
*/
std::string SequentialAcceptEngine::name() const {
    return std::string(kSequentialRegistryId);
}

/*
{
  "責務": { "search": "履歴なしで逐次 YES/NO により手を選ぶ" },
  "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
  "戻り値": { "result": "best_move は合法手。info に停止理由と質問数を書く" }
}
*/
SearchResult SequentialAcceptEngine::search(const Position& position, const SearchLimits& limits) {
    return decide_sequential_move(position, limits, {}, config_, cancel_).result;
}

/*
{
  "責務": { "history_aware": "千日手の判定に履歴を使うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool SequentialAcceptEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する。千日手の判定に実対局の履歴を使う" },
  "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult SequentialAcceptEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    if (!detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return decide_sequential_move(request.position, request.limits, request.history.positions, config_, cancel_).result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで質問は打ち切られる" }
}
*/
void SequentialAcceptEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void SequentialAcceptEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool SequentialAcceptEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} /* namespace kadoka::shogi::sequential_accept */
