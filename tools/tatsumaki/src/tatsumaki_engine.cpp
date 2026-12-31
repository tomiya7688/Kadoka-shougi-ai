#include "kadoka/tatsumaki/tatsumaki_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::tatsumaki {

namespace {

/*
{
  "責務": { "validate_config": "たつまきの設定が探索できる範囲かを確かめる" },
  "処理": [
    "深さ・ノード上限は 1 以上、加点の係数・上限と安全下限は 0 以上",
    "区切りを validate_thresholds で確かめる",
    "anchor の重みの合計が正であることを確かめる"
  ],
  "引数": { "config": "確かめる設定" },
  "エラー": { "std::invalid_argument": "範囲外の設定" }
}
*/
void validate_config(const TatsumakiConfig& config) {
    if (config.search_depth < 1 || config.node_budget < 1) {
        throw std::invalid_argument("tatsumaki search depth and node budget must be at least 1");
    }
    if (config.affinity_weight_cp < 0 || config.affinity_bonus_cap_cp < 0 || config.safety_floor_cp < 0 ||
        config.recovery_bonus_cp < 0 || config.recovery_bonus_cap_cp < 0 || config.branch_bonus_cp < 0) {
        throw std::invalid_argument("tatsumaki bonus, cap and safety floor must not be negative");
    }
    validate_thresholds(config.thresholds);
    int total = 0;
    for (const Anchor& anchor : config.model.anchors) {
        total += anchor.weight;
    }
    if (total <= 0) {
        throw std::invalid_argument("tatsumaki anchor weights must sum to a positive value");
    }
}

/*
{
  "責務": { "static_strength": "駒価値の静的評価を、根の手番側の視点へ写す" },
  "処理": ["指した後の局面は相手番なので、相手の視点の評価値の符号を反転する"],
  "引数": { "child": "指した後の局面（相手番）" },
  "戻り値": { "strength": "手番側（根）の視点の cp" }
}
*/
int static_strength(const Position& child) {
    const alpha_beta::MaterialEvaluator evaluator;
    return -evaluator.evaluate(child);
}

/*
{
  "責務": { "terminal_strength": "Core の終端判定と千日手判定を、根の手番側の強さへ写す" },
  "処理": [
    "終端が勝敗を決めるなら、勝ちは +kMateScore、負けは -kMateScore",
    "千日手の反則負けは勝敗へ写し、通常の千日手は引分として 0",
    "決まらなければ nullopt（探索で評価する）"
  ],
  "引数": {
    "child": "指した後の局面",
    "mover": "根の手番",
    "history": "根までの履歴",
    "child_history": "指した後の履歴（history に child を足したもの）"
  },
  "戻り値": { "strength": "決まった強さ。決まらなければ nullopt" },
  "補足": ["千日手と終端は Core の判定だけを使い、独自の判定を作らない"]
}
*/
std::optional<int> terminal_strength(const Position& child, Color mover, std::span<const Position> child_history) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        if (terminal.winner) {
            return *terminal.winner == mover ? alpha_beta::kMateScore : -alpha_beta::kMateScore;
        }
        return 0;
    }
    const RepetitionResult repetition = adjudicate_repetition(child_history);
    switch (repetition.status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return mover == Color::Black ? -alpha_beta::kMateScore : alpha_beta::kMateScore;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return mover == Color::White ? -alpha_beta::kMateScore : alpha_beta::kMateScore;
    }
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "choose_candidate": "候補手の強さから安全下限を適用し、OpeningScore が最大の手を選ぶ" },
  "処理": [
    "詰みで勝つ手があれば、列挙順で最初のその手を選ぶ",
    "最善の強さから safety_floor_cp を超えて低い手を rejected にする",
    "opening_score_cp を設定し、rejected でない手の中で最大の手（同点は先頭）を返す"
  ],
  "引数": { "candidates": "候補手の内訳（更新される）", "safety_floor_cp": "安全下限（cp）" },
  "戻り値": { "index": "選んだ手の添字" },
  "エラー": { "std::invalid_argument": "候補が空、または安全下限が負" }
}
*/
std::size_t choose_candidate(std::vector<CandidateScore>& candidates, int safety_floor_cp) {
    if (candidates.empty()) {
        throw std::invalid_argument("tatsumaki choose_candidate needs at least one candidate");
    }
    if (safety_floor_cp < 0) {
        throw std::invalid_argument("tatsumaki safety floor must not be negative");
    }
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (candidates[index].mate_win) {
            return index;
        }
    }
    int best_strength = std::numeric_limits<int>::min();
    for (const CandidateScore& candidate : candidates) {
        best_strength = std::max(best_strength, candidate.strength_cp);
    }
    std::size_t chosen = 0;
    bool found = false;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        CandidateScore& candidate = candidates[index];
        candidate.rejected = candidate.strength_cp < best_strength - safety_floor_cp;
        candidate.opening_score_cp = candidate.strength_cp + candidate.affinity_bonus_cp + candidate.recovery_bonus_cp +
                                     candidate.branch_bonus_cp;
        if (candidate.rejected) {
            continue;
        }
        if (!found || candidate.opening_score_cp > candidates[chosen].opening_score_cp) {
            chosen = index;
            found = true;
        }
    }
    return chosen;
}

/*
{
  "責務": { "run_tatsumaki": "根の合法手を強さと親和度で評価し、安全下限の内で OpeningScore が最大の手を選ぶ探索本体" },
  "処理": [
    "履歴の末尾と局面の一致、設定の範囲を検証する",
    "合法手が無ければ指さずに終える",
    "根の Territory を履歴から判定する",
    "各合法手で終端・千日手を確かめ、勝ちが決まれば mate_found として残りは静的評価で埋める",
    "それ以外は αβ 探索で強さを求め、時間・中断を各候補の前に確かめる。未評価は静的評価",
    "親和度の加点（上限付き）と、RECOVERABLE の時の復帰加点を設定して choose_candidate で選ぶ"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の履歴。末尾は position と一致すること",
    "limits": "time_limit は全体の時間上限、node_limit は全体のノード上限の目安、depth_limit は深さの上限",
    "config": "たつまきの設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果と根手ごとの内訳と停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または設定が範囲外" }
}
*/
TatsumakiOutcome run_tatsumaki(const Position& position, std::span<const Position> history, const SearchLimits& limits,
                               const TatsumakiConfig& config, const std::atomic<bool>& cancel) {
    validate_config(config);
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("tatsumaki history must end at the searched position");
    }

    TatsumakiOutcome outcome;
    const Color mover = position.side_to_move();
    const std::vector<Move> moves = generate_legal_moves(position);
    outcome.trace = classify_territory(history, mover, config.model, config.thresholds);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "tatsumaki stop=no_legal_moves";
        return outcome;
    }

    // 1 手あたりの αβ 予算。node_limit が来たら合法手数で割って配る（#337 暫定）。
    std::int64_t node_per_move = config.node_budget;
    if (limits.node_limit) {
        const auto share = static_cast<std::int64_t>(*limits.node_limit / moves.size());
        node_per_move = std::max<std::int64_t>(1, std::min(node_per_move, share));
    }
    int depth = config.search_depth;
    if (limits.depth_limit) {
        depth = std::min(depth, std::max(1, static_cast<int>(*limits.depth_limit)));
    }
    std::optional<std::chrono::steady_clock::time_point> deadline;
    if (limits.time_limit) {
        deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }

    std::string stop;
    std::uint64_t nodes = 0;
    outcome.candidates.reserve(moves.size());
    for (const Move& move : moves) {
        CandidateScore candidate;
        candidate.move = move;
        const Position child = position.after_move(move);
        candidate.affinity = kamaitachi_affinity(child, mover, config.model);

        if (stop.empty()) {
            if (cancel.load(std::memory_order_relaxed)) {
                stop = "cancel";
            } else if (deadline && std::chrono::steady_clock::now() >= *deadline) {
                stop = "time_limit";
            }
        }

        std::vector<Position> child_history(history.begin(), history.end());
        child_history.push_back(child);
        const std::optional<int> decided = terminal_strength(child, mover, child_history);
        if (decided) {
            candidate.strength_cp = *decided;
            candidate.evaluated = true;
            candidate.mate_win = *decided == alpha_beta::kMateScore;
            if (candidate.mate_win && stop.empty()) {
                stop = "mate_found";
            }
        } else if (stop.empty()) {
            // 残り時間を αβ の上限へ写す。0 以下なら未評価として静的評価を使う。
            std::optional<std::int64_t> remaining_ms;
            if (deadline) {
                const auto left =
                    std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now());
                remaining_ms = std::max<std::int64_t>(1, left.count());
            }
            alpha_beta::SearchOptions options;
            options.max_depth = depth;
            options.node_limit = node_per_move;
            options.time_limit_ms = remaining_ms;
            const alpha_beta::MaterialEvaluator evaluator;
            const alpha_beta::AlphaBetaSearch searcher(evaluator);
            const alpha_beta::SearchResult found = searcher.search(child, options);
            nodes += found.nodes;
            if (found.depth_reached >= 1) {
                candidate.strength_cp = -found.score;
                candidate.evaluated = true;
            } else {
                candidate.strength_cp = static_strength(child);
            }
        } else {
            candidate.strength_cp = static_strength(child);
        }
        outcome.candidates.push_back(candidate);
    }

    const double root_affinity = outcome.trace.affinity;
    for (CandidateScore& candidate : outcome.candidates) {
        if (!config.territory_enabled) {
            continue;
        }
        // 分岐方策は領域から外れた後の局面だけで使う。安全下限は choose_candidate が適用する。
        if (config.branch_policy && outcome.trace.deviation_ply) {
            const double learned = config.branch_policy->value(position_key(position), move_to_usi(candidate.move));
            candidate.branch_bonus_cp = static_cast<int>(std::llround(config.branch_bonus_cp * learned));
        }
        // 親和度の加点は上限で打ち切る（#337 暫定の上限）。
        const long long weighted = std::llround(static_cast<double>(config.affinity_weight_cp) * candidate.affinity);
        candidate.affinity_bonus_cp = static_cast<int>(std::min<long long>(weighted, config.affinity_bonus_cap_cp));
        // 復帰は RECOVERABLE の時だけ、親和度を上げる手に与える（無理な復帰は安全下限で拒否される）。
        if (outcome.trace.state == TerritoryState::Recoverable && candidate.affinity > root_affinity) {
            // 親和度の上昇量（0〜1）に係数を掛ける。係数は #337 の暫定値。
            const long long recovered =
                std::llround(static_cast<double>(config.recovery_bonus_cp) * (candidate.affinity - root_affinity));
            candidate.recovery_bonus_cp =
                static_cast<int>(std::min<long long>(recovered, config.recovery_bonus_cap_cp));
        }
    }

    const std::size_t chosen = choose_candidate(outcome.candidates, config.safety_floor_cp);
    const CandidateScore& picked = outcome.candidates[chosen];
    std::size_t rejected = 0;
    for (const CandidateScore& candidate : outcome.candidates) {
        rejected += candidate.rejected ? 1U : 0U;
    }
    if (stop.empty()) {
        stop = "completed";
    }
    outcome.stop = stop;
    outcome.result.best_move = picked.move;
    outcome.result.score_cp = picked.strength_cp;
    outcome.result.nodes = nodes;
    outcome.result.depth = static_cast<unsigned>(depth);
    outcome.result.info = "tatsumaki state=" + std::string(to_string(outcome.trace.state)) + " stop=" + outcome.stop +
                          " rejected=" + std::to_string(rejected) +
                          " candidates=" + std::to_string(outcome.candidates.size());
    return outcome;
}

/*
{
  "責務": { "TatsumakiEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "たつまきの設定" },
  "エラー": { "std::invalid_argument": "設定が範囲外" }
}
*/
TatsumakiEngine::TatsumakiEngine(TatsumakiConfig config) : config_(std::move(config)) {
    validate_config(config_);
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "tatsumaki" }
}
*/
std::string TatsumakiEngine::name() const {
    return "tatsumaki";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして run_tatsumaki へ渡す" },
  "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult TatsumakiEngine::search(const Position& position, const SearchLimits& limits) {
    const std::span<const Position> history(&position, 1);
    return run_tatsumaki(position, history, limits, config_, cancel_).result;
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool TatsumakiEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する。Territory の判定と千日手に実対局の履歴を渡す" },
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult TatsumakiEngine::search(const SearchRequest& request) {
    return run_tatsumaki(request.position, request.history.positions, request.limits, config_, cancel_).result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる" }
}
*/
void TatsumakiEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void TatsumakiEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool TatsumakiEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::shogi::tatsumaki
