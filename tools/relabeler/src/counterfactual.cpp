#include "kadoka/relabel/counterfactual.hpp"

#include "kadoka/runtime/player_api.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::relabel {

namespace {

/*
{
  "責務": { "CompletedMove": "完了した評価のうち着手を返したものを、後段の集計用に1件へ束ねる" },
  "フィールド": {
    "evaluation": "元の評価結果への参照",
    "move_usi": "着手のUSI文字列"
  }
}
*/
struct CompletedMove {
    const RelabelEvaluation* evaluation = nullptr;
    std::string move_usi;
};

/*
{
  "責務": { "collect_completed_moves": "完了し着手を返した評価を記録順に集める" },
  "処理": [
    "failedの評価を除く",
    "着手以外（投了など）を返した評価を除く",
    "残った評価の着手をUSI文字列にする"
  ],
  "引数": { "record": "単一サンプルの再評価結果" },
  "戻り値": { "moves": "記録順の完了済み着手一覧" }
}
*/
std::vector<CompletedMove> collect_completed_moves(const RelabelRecord& record) {
    std::vector<CompletedMove> moves;
    moves.reserve(record.evaluations.size());
    for (const RelabelEvaluation& evaluation : record.evaluations) {
        if (evaluation.status != RelabelEvaluationStatus::completed || !evaluation.search_result.has_value())
            continue;
        if (evaluation.search_result->action != shogi::EngineAction::Move)
            continue;
        moves.push_back({&evaluation, shogi::runtime::move_to_usi(evaluation.search_result->best_move)});
    }
    return moves;
}

} /* namespace */

/*
{
  "責務": { "build_counterfactual_entries": "複数推定器の再評価結果から、観測着手以外の候補手を不確かさ付きで取り出す" },
  "処理": [
    "完了し着手を返した評価だけを数える",
    "完了数が2未満なら不確かさを定義できないため空を返す",
    "評価値の最大と最小の差を不確かさとして求める",
    "観測着手と同じ候補手は反事実ではないので除く",
    "候補手ごとに同意率を求め、推定器ごとに1件作る"
  ],
  "引数": { "record": "単一サンプルの再評価結果。元サンプルと各推定器の結果を含む" },
  "戻り値": { "entries": "推定器ごとの反事実エントリ。不確かさの無いエントリは含まない" },
  "副作用": { "record": "変更しない" }
}
*/
std::vector<CounterfactualEntry> build_counterfactual_entries(const RelabelRecord& record) {
    const std::vector<CompletedMove> moves = collect_completed_moves(record);
    /* 不確かさは推定器間の比較で定まるため、1つ以下の推定器では値を保存しない。 */
    if (moves.size() < 2)
        return {};

    std::int64_t min_score = moves.front().evaluation->search_result->score_cp;
    std::int64_t max_score = min_score;
    for (const CompletedMove& move : moves) {
        const std::int64_t score = move.evaluation->search_result->score_cp;
        min_score = std::min(min_score, score);
        max_score = std::max(max_score, score);
    }
    const std::int64_t spread = max_score - min_score;

    std::vector<CounterfactualEntry> entries;
    for (const CompletedMove& move : moves) {
        /* 観測着手と同じ手は実際に選ばれた行動なので、反事実として扱わない。 */
        if (record.source.observed_move_usi.has_value() && move.move_usi == *record.source.observed_move_usi)
            continue;

        /* 同じ候補手を選んだ推定器の数を、完了した推定器数で割って同意率にする。 */
        const auto supporters =
            static_cast<std::size_t>(std::count_if(moves.begin(), moves.end(), [&move](const CompletedMove& other) {
                return other.move_usi == move.move_usi;
            }));

        const RelabelEvaluation& evaluation = *move.evaluation;
        CounterfactualEntry entry;
        entry.dataset_id = record.source.dataset_id;
        entry.dataset_revision = record.source.dataset_revision;
        entry.sample_id = record.source.sample_id;
        entry.observed_action_usi = record.source.observed_move_usi;
        entry.candidate_action_usi = move.move_usi;
        entry.estimated_return_cp = evaluation.search_result->score_cp;
        entry.estimator = evaluation.participant;
        entry.model_version = evaluation.model_version;
        entry.config_hash = evaluation.config_hash;
        entry.reported_nodes = evaluation.search_result->nodes;
        entry.search_budget = record.limits;
        entry.confidence.estimator_count = moves.size();
        entry.confidence.score_spread_cp = spread;
        entry.confidence.agreement = static_cast<double>(supporters) / static_cast<double>(moves.size());
        /* 対局の最終結果は別の列であり、推定値の計算には使わない。 */
        entry.hindsight_result = std::nullopt;
        entries.push_back(std::move(entry));
    }
    return entries;
}

/*
{
  "責務": { "is_storable_counterfactual": "反事実エントリに不確かさが定義されているかを判定し、保存してよいかを返す" },
  "処理": [
    "推定器が2個以上かを確認する（不確かさは推定器間の比較で定まるため）",
    "同意率が0以上1以下かを確認する",
    "評価値の散らばりが負でないかを確認する"
  ],
  "引数": { "entry": "判定する反事実エントリ。手で組んだ値も対象" },
  "戻り値": { "storable": "不確かさが揃っていればtrue。揃っていなければfalse" },
  "副作用": { "entry": "変更しない" }
}
*/
bool is_storable_counterfactual(const CounterfactualEntry& entry) {
    const CounterfactualConfidence& confidence = entry.confidence;
    if (confidence.estimator_count < 2)
        return false;
    if (confidence.agreement < 0.0 || confidence.agreement > 1.0)
        return false;
    return confidence.score_spread_cp >= 0;
}

} /* namespace kadoka::relabel */
