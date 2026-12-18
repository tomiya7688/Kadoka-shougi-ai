#include "kadoka/obake_maru/maru_engine.hpp"

#include "kadoka/obake_maru/maru_fruit_thought.hpp"
#include "kadoka/runtime/turn_runner.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "derive_decision_seed": "設定の seed・局面・再試行回数から、1 回の決定に使う seed を導く" },
  "処理": [
    "局面の SFEN を FNV-1a で 64bit の値にする",
    "設定の seed と XOR する",
    "再試行回数を黄金比の定数で足す"
  ],
  "引数": {
    "seed": "設定の seed",
    "position": "決定する局面",
    "retry_index": "同じ局面での拒否済み回数"
  },
  "戻り値": { "seed": "決定に使う seed。同じ入力なら同じ値" }
}
*/
std::uint64_t derive_decision_seed(std::uint64_t seed, const Position& position, std::uint32_t retry_index) {
    // 局面の SFEN を FNV-1a で 64bit にする（手数を含むので、同じ盤面でも手数が違えば別の鍵）
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char c : position.to_sfen()) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 0x100000001b3ULL;
    }
    std::uint64_t mixed = seed ^ hash;
    mixed += static_cast<std::uint64_t>(retry_index) * 0x9E3779B97F4A7C15ULL;
    return mixed;
}

/*
{
  "責務": { "MaruEngine::MaruEngine": "設定を受け取り、候補生成器と採点器を用意する" },
  "引数": { "config": "まるの設定" },
  "エラー": { "std::invalid_argument": "設定が範囲外" }
}
*/
MaruEngine::MaruEngine(MaruConfig config) : config_(std::move(config)), scorer_(config_) {
    validate_maru_config(config_);
}

/*
{
  "責務": { "MaruEngine::name": "エンジンの名前を返す" },
  "戻り値": { "name": "obake_maru" }
}
*/
std::string MaruEngine::name() const {
    return "obake_maru";
}

/*
{
  "責務": { "MaruEngine::search": "局面 1 つについて、まるの提案手を決める（違法手を含み得る）" },
  "処理": [
    "拒否済み回数から決定 seed を作り、乱数を初期化する",
    "予算に観測と候補生成の消費を払う",
    "拒否済みの候補を除き、残りを順に採点する",
    "2 件目以降の採点の前に Fruit Thought が発火し得る",
    "予算が尽きたら、その時点までに採点した候補から選ぶ",
    "得点が最も高い候補を提案とし、Thought Trace を残す"
  ],
  "引数": {
    "position": "決定する局面",
    "limits": "node_limit があれば予算の上限にする。time_limit は使わない"
  },
  "戻り値": { "result": "best_move が提案手。採点できた候補が無ければ空の Move" },
  "副作用": { "last_trace_": "今回の Thought Trace に置き換える" },
  "補足": [
    "採点が 1 件もできなかった場合は no_candidate とし、提案は空の Move にする（Runtime が拒否する）",
    "同点の候補は、採点した順で先のものを選ぶ"
  ]
}
*/
SearchResult MaruEngine::search(const Position& position, const SearchLimits& limits) {
    const std::uint32_t retry_index = static_cast<std::uint32_t>(retry_.rejection_count(position));
    const std::uint64_t seed = derive_decision_seed(config_.seed, position, retry_index);
    MaruRandom rng(seed);

    // 予算は step 数。node_limit があれば、それを上限にする（time_limit は使わない）
    std::uint32_t total_budget = config_.budget_steps;
    if (limits.node_limit.has_value() && *limits.node_limit < total_budget) {
        total_budget = static_cast<std::uint32_t>(*limits.node_limit);
    }
    MaruBudget budget(total_budget);

    // 記録の初期値
    MaruThoughtTrace trace;
    trace.algorithm_version = config_.algorithm_version;
    trace.config_version = config_.config_version;
    trace.seed = seed;
    trace.retry_index = retry_index;
    trace.budget_total = budget.total();

    SearchResult result;
    bool interrupted = false;

    // 観測と候補生成の消費。払えなければ候補なしで終える
    if (!budget.try_consume(config_.observe_step_cost) || !budget.try_consume(config_.generate_step_cost)) {
        interrupted = true;
    }

    std::vector<MaruCandidate> generated;
    if (!interrupted) {
        generated = generator_.generate(position, config_, rng);
    }
    trace.generated_count = generated.size();

    // 候補の記録を作り、拒否済みでないものだけを評価対象にする
    std::vector<MaruCandidate> pending;
    std::vector<std::size_t> pending_entry;
    for (const MaruCandidate& candidate : generated) {
        MaruCandidateTrace entry;
        entry.move_usi = move_to_usi(candidate.move);
        entry.rejected_by_maru =
            retry_.is_rejected(position, candidate.move) || retry_.is_excluded_by_learning(position, candidate.move);
        if (!entry.rejected_by_maru) {
            pending.push_back(candidate);
            pending_entry.push_back(trace.candidates.size());
        }
        trace.candidates.push_back(std::move(entry));
    }

    // 候補を順に採点する。2 件目以降の前に Fruit Thought が発火し得る
    std::vector<MaruScore> scores;
    std::vector<std::size_t> scored_pending;
    for (std::size_t k = 0; !interrupted && k < pending.size(); ++k) {
        if (k > 0 && config_.fruit_thought_enabled && rng.next_below(1000) < config_.fruit_fire_permille) {
            bool fruit_interrupted = false;
            const std::vector<MaruFruitEvent> events = run_fruit_episode(config_, rng, budget, fruit_interrupted);
            trace.fruit_thoughts.insert(trace.fruit_thoughts.end(), events.begin(), events.end());
            if (fruit_interrupted) {
                interrupted = true;
                break;
            }
        }
        // 採点の消費。払えなければ、その時点までの候補から選ぶ
        if (!budget.try_consume(config_.scoring_step_cost)) {
            interrupted = true;
            break;
        }
        MaruScore score = scorer_.score(position, pending[k], rng);
        MaruCandidateTrace& entry = trace.candidates[pending_entry[k]];
        entry.scored = true;
        entry.contributions = score.contributions;
        entry.total = score.total;
        entry.noise = score.noise;
        entry.reason = reason_name(score.reason);
        scores.push_back(std::move(score));
        scored_pending.push_back(k);
    }

    trace.scored_count = scores.size();
    trace.budget_remaining = budget.remaining();

    // 採点した候補の中から、得点が最も高いものを選ぶ（同点は先に採点したもの）
    if (scores.empty()) {
        trace.decision_status = "no_candidate";
        result.info = trace.to_json();
        last_trace_ = std::move(trace);
        return result;
    }
    std::size_t best = 0;
    for (std::size_t i = 1; i < scores.size(); ++i) {
        if (scores[i].total > scores[best].total) {
            best = i;
        }
    }
    const MaruCandidate& selected = pending[scored_pending[best]];
    const std::string selected_usi = move_to_usi(selected.move);
    trace.candidates[pending_entry[scored_pending[best]]].selected = true;
    trace.selected_move_usi = selected_usi;
    trace.decision_status = interrupted ? "partial" : "complete";

    result.best_move = selected.move;
    result.score_cp = static_cast<std::int32_t>(std::lround(scores[best].total));
    result.nodes = static_cast<std::uint64_t>(budget.total() - budget.remaining());
    result.depth = 0;
    result.info = trace.to_json();
    result.action = EngineAction::Move;
    last_trace_ = std::move(trace);
    return result;
}

/*
{
  "責務": { "MaruEngine::report_rejection": "Core に拒否された提案を、その局面の拒否記録へ加える" },
  "処理": ["局面と指し手を拒否記録へ入れる"],
  "引数": {
    "position": "拒否された時の局面",
    "move": "拒否された提案手"
  },
  "副作用": { "retry_": "拒否記録が 1 件増える" }
}
*/
void MaruEngine::report_rejection(const Position& position, const Move& move) {
    retry_.record_rejection(position, move);
}

/*
{
  "責務": { "MaruEngine::reset_retry_state": "拒否記録を全て消す" },
  "副作用": { "retry_": "空になる" }
}
*/
void MaruEngine::reset_retry_state() {
    retry_.clear();
}

/*
{
  "責務": { "MaruRuntimeBackend::name": "バックエンドの名前を返す" },
  "戻り値": { "name": "MaruEngine の名前" }
}
*/
std::string MaruRuntimeBackend::name() const {
    return engine_->name();
}

/*
{
  "責務": { "MaruRuntimeBackend::decide": "局面について MaruEngine の提案を返す" },
  "処理": ["MaruEngine::search を呼ぶ"],
  "引数": {
    "position": "決定する局面",
    "limits": "探索の制限"
  },
  "戻り値": { "result": "MaruEngine の提案（違法手を含み得る）" }
}
*/
SearchResult MaruRuntimeBackend::decide(const Position& position, const SearchLimits& limits) {
    return engine_->search(position, limits);
}

/*
{
  "責務": { "run_maru_turn": "まるの提案を Core（run_ai_turn）で検証し、拒否されたら同じ局面で提案し直す" },
  "処理": [
    "上限回数まで、MaruRuntimeBackend 経由で run_ai_turn を呼ぶ",
    "適用されたら、次の局面と Core 提出結果 accepted を返す",
    "拒否されたら、拒否記録を作って MaruEngine の拒否記録へ入れ、提案し直す",
    "合法手がなければ NoLegalMoves を返す",
    "上限に達したら RetryLimitReached を返す"
  ],
  "引数": {
    "engine": "まるの MaruEngine",
    "position": "現在の局面（変更しない）",
    "limits": "探索の制限",
    "game_ref": "対局の参照（拒否記録へ入れる）"
  },
  "戻り値": { "outcome": "結果・次の局面・拒否記録・思考記録" },
  "副作用": {
    "engine": "拒否記録が増える。適用されれば、その局面の拒否記録は以後参照されない",
    "position": "変更しない（canonical state は Core が決める）"
  },
  "エラー": { "std::logic_error": "Runtime が MaruEngine から想定外の状態（投了など）を受け取った場合" }
}
*/
MaruTurnOutcome run_maru_turn(MaruEngine& engine, const Position& position, const SearchLimits& limits,
                              const std::string& game_ref) {
    MaruTurnOutcome outcome;
    MaruRuntimeBackend backend(engine);
    const std::uint32_t max_attempts = engine.config().max_attempts_per_turn;

    for (std::uint32_t attempt = 1; attempt <= max_attempts; ++attempt) {
        outcome.attempts = attempt;
        // 合法性の判定は Core（run_ai_turn の内部）が行う
        const runtime::TurnResult turn = runtime::run_ai_turn(backend, position, limits);
        outcome.trace = engine.last_trace();

        if (turn.status == runtime::TurnStatus::MoveApplied) {
            const Move applied = turn.search_result->best_move;
            outcome.trace.mark_core_status(move_to_usi(applied), "accepted");
            outcome.status = MaruTurnStatus::Applied;
            outcome.applied_move = applied;
            outcome.next_position = turn.next_position;
            return outcome;
        }
        if (turn.status == runtime::TurnStatus::NoLegalMoves) {
            outcome.status = MaruTurnStatus::NoLegalMoves;
            return outcome;
        }
        if (turn.status != runtime::TurnStatus::IllegalMove || !turn.search_result.has_value()) {
            // まるは投了や入玉宣言を返さないので、ここへ来るのは想定外
            throw std::logic_error("obake_maru returned an unexpected turn status");
        }

        // Core に拒否された提案を記録し、同じ局面で提案し直す
        const Move proposed = turn.search_result->best_move;
        const std::string usi = move_to_usi(proposed);
        outcome.trace.mark_core_status(usi, "illegal");

        MaruRejectedActionRecord record;
        record.game_ref = game_ref;
        record.ply = position.ply();
        record.observation_sfen = position.to_sfen();
        record.proposed_usi = usi;
        record.accepted = false;
        record.rejection_category = usi.empty() ? "no_proposal" : "illegal_move";
        record.retry_index = static_cast<std::uint32_t>(engine.retry_state().rejection_count(position));
        record.provenance.engine_name = engine.name();
        record.provenance.algorithm_version = engine.config().algorithm_version;
        record.provenance.config_version = engine.config().config_version;
        record.provenance.seed = outcome.trace.seed;
        outcome.rejected_actions.push_back(std::move(record));

        engine.report_rejection(position, proposed);
    }

    outcome.status = MaruTurnStatus::RetryLimitReached;
    return outcome;
}

} // namespace kadoka::shogi::obake_maru
