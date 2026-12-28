/* {"責務": "maru_belief_gap の実装。まるの決定記録と RelabelRecord を結び付ける", "依存": ["maru_belief_gap.hpp", "kadoka/usi.hpp"]} */

#include "kadoka/relabel/maru_belief_gap.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <utility>

namespace kadoka::relabel {

/* {"責務": "make_maru_relabel_source の実装: まるの選んだ手を観測着手にした元サンプルを組み立てる", "処理": ["1: 識別子と局面を入れる", "2: 選んだ手があれば USI にして観測着手にする", "3: 観測評価値は空のままにする"], "引数": {"dataset_id": "元データ集合ID", "dataset_revision": "元revision", "sample_id": "元サンプルID", "position_sfen": "観測局面", "trace": "まるの決定記録"}, "戻り値": {"source": "元サンプル"}, "副作用": "なし", "エラー": "なし"} */
RelabelSource make_maru_relabel_source(std::string dataset_id, std::string dataset_revision, std::string sample_id,
                                       std::string position_sfen, const obake_maru::MaruTrace& trace) {
    RelabelSource source{};
    source.dataset_id = std::move(dataset_id);
    source.dataset_revision = std::move(dataset_revision);
    source.sample_id = std::move(sample_id);
    source.position_sfen = std::move(position_sfen);
    if (trace.selected_move) {
        source.observed_move_usi = shogi::move_to_usi(*trace.selected_move);
    }
    return source;
}

namespace {

/* {"責務": "is_legal_usi: USI の手が局面の合法手かを判定する", "処理": ["1: Core の合法手の USI と比べる"], "引数": {"position": "局面", "usi": "指し手"}, "戻り値": {"legal": "合法ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool is_legal_usi(const shogi::Position& position, const std::string& usi) {
    const auto legal = shogi::generate_legal_moves(position);
    return std::any_of(legal.begin(), legal.end(),
                       [&usi](const shogi::Move& move) { return shogi::move_to_usi(move) == usi; });
}

/* {"責務": "rank_strong_best: 強いAIの最善手のまる内の順位と採点差を個体の記録へ入れる", "処理": ["1: 最善手の採点済み候補を探す", "2: より高い合計の採点済み候補と、同点で先に生成された候補を数えて順位にする", "3: 選んだ手の合計との差を入れる"], "引数": {"trace": "まるの決定記録", "item": "個体の記録"}, "戻り値": {}, "副作用": "item を変更する", "エラー": "なし"} */
void rank_strong_best(const obake_maru::MaruTrace& trace, MaruBeliefEvaluatorGap& item) {
    const obake_maru::CandidateTrace* best = nullptr;
    const obake_maru::CandidateTrace* chosen = nullptr;
    for (const obake_maru::CandidateTrace& candidate : trace.candidates) {
        if (candidate.evaluated && shogi::move_to_usi(candidate.move) == *item.strong_best_usi) {
            best = &candidate;
        }
        if (candidate.evaluated && candidate.selected) {
            chosen = &candidate;
        }
    }
    if (best == nullptr) {
        return;
    }
    std::size_t rank = 1;
    for (const obake_maru::CandidateTrace& candidate : trace.candidates) {
        if (candidate.evaluated &&
            (candidate.total > best->total || (candidate.total == best->total && &candidate < best))) {
            ++rank;
        }
    }
    item.strong_best_maru_rank = rank;
    if (chosen != nullptr) {
        item.maru_preference_margin = chosen->total - best->total;
    }
}

/* {"責務": "measure_loss: 着手前後の同じ個体の評価値から、まるの手の損失を求める", "処理": ["1: 同じ添字で個体・版・設定が一致し完了した評価を探す", "2: 最善手の値と着手後の相手側の値（手番側視点の score_cp）を足す"], "引数": {"before": "着手前の評価", "after": "着手後の再評価結果", "index": "個体の添字"}, "戻り値": {"loss": "損失（cp。求められなければ空）"}, "副作用": "なし", "エラー": "なし"} */
std::optional<std::int64_t> measure_loss(const RelabelEvaluation& before, const RelabelRecord& after,
                                         std::size_t index) {
    if (index >= after.evaluations.size()) {
        return std::nullopt;
    }
    const RelabelEvaluation& next = after.evaluations[index];
    if (next.participant.value != before.participant.value || next.model_version != before.model_version ||
        next.config_hash != before.config_hash || next.status != RelabelEvaluationStatus::completed ||
        !next.search_result) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(before.search_result->score_cp) + next.search_result->score_cp;
}

} // namespace

/* {"責務": "make_maru_followup_source の実装: 合法な手だけ着手後の元サンプルを作る", "処理": ["1: 手が無い・違法なら空", "2: 着手後の SFEN とサンプルIDを入れる"], "引数": {"source": "まるの元サンプル"}, "戻り値": {"after": "着手後の元サンプル"}, "副作用": "なし", "エラー": "不正局面は from_sfen の例外"} */
std::optional<RelabelSource> make_maru_followup_source(const RelabelSource& source) {
    if (!source.observed_move_usi) {
        return std::nullopt;
    }
    const shogi::Position position = shogi::Position::from_sfen(source.position_sfen);
    if (!is_legal_usi(position, *source.observed_move_usi)) {
        return std::nullopt;
    }
    RelabelSource after{};
    after.dataset_id = source.dataset_id;
    after.dataset_revision = source.dataset_revision;
    after.sample_id = source.sample_id + "#after";
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        if (shogi::move_to_usi(move) == *source.observed_move_usi) {
            after.position_sfen = position.after_move(move).to_sfen();
        }
    }
    return after;
}

/* {"責務": "analyze_maru_belief_gap の実装: 完了した強いAIの最善手とまるの手を個体ごとに比べる", "処理": ["1: まるの手を USI にする", "2: 各評価の完了と最善手・評価値を取り出す", "3: 最善手が一致したかと件数を記録する"], "引数": {"trace": "まるの決定記録", "record": "再評価の結果", "after": "着手後の再評価（無ければ nullptr）"}, "戻り値": {"gap": "一致と評価値の記録"}, "副作用": "なし", "エラー": "不正局面は from_sfen の例外"} */
MaruBeliefGap analyze_maru_belief_gap(const obake_maru::MaruTrace& trace, const RelabelRecord& record,
                                      const RelabelRecord* after) {
    MaruBeliefGap gap{};
    gap.sample_id = record.source.sample_id;
    gap.maru_fallback = trace.fallback;
    for (const obake_maru::CandidateTrace& candidate : trace.candidates) {
        if (candidate.selected) {
            gap.maru_total = candidate.total;
        }
    }
    if (trace.selected_move) {
        gap.maru_move_usi = shogi::move_to_usi(*trace.selected_move);
        gap.maru_move_illegal =
            !is_legal_usi(shogi::Position::from_sfen(record.source.position_sfen), *gap.maru_move_usi);
    }

    gap.evaluators.reserve(record.evaluations.size());
    for (std::size_t index = 0; index < record.evaluations.size(); ++index) {
        const RelabelEvaluation& evaluation = record.evaluations[index];
        MaruBeliefEvaluatorGap item{};
        item.participant_index = index;
        item.completed =
            evaluation.status == RelabelEvaluationStatus::completed && evaluation.search_result.has_value();
        if (item.completed) {
            item.strong_best_usi = shogi::move_to_usi(evaluation.search_result->best_move);
            item.strong_score_cp = evaluation.search_result->score_cp;
            item.agrees_with_maru = gap.maru_move_usi.has_value() && *item.strong_best_usi == *gap.maru_move_usi;
            rank_strong_best(trace, item);
            if (after != nullptr && !gap.maru_move_illegal) {
                item.maru_loss_cp = measure_loss(evaluation, *after, index);
            }
            ++gap.completed_evaluators;
            if (item.agrees_with_maru) {
                ++gap.agreeing_evaluators;
            }
        }
        gap.evaluators.push_back(std::move(item));
    }
    return gap;
}

} // namespace kadoka::relabel
