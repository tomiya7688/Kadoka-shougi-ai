/* {"責務": "maru_belief_gap の実装。まるの決定記録と RelabelRecord を結び付ける", "依存": ["maru_belief_gap.hpp", "kadoka/usi.hpp"]} */

#include "kadoka/relabel/maru_belief_gap.hpp"

#include "kadoka/usi.hpp"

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

/* {"責務": "analyze_maru_belief_gap の実装: 完了した強いAIの最善手とまるの手を個体ごとに比べる", "処理": ["1: まるの手を USI にする", "2: 各評価の完了と最善手・評価値を取り出す", "3: 最善手が一致したかと件数を記録する"], "引数": {"trace": "まるの決定記録", "record": "再評価の結果"}, "戻り値": {"gap": "一致と評価値の記録"}, "副作用": "なし", "エラー": "なし"} */
MaruBeliefGap analyze_maru_belief_gap(const obake_maru::MaruTrace& trace, const RelabelRecord& record) {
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
