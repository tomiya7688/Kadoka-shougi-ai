#include "kadoka/reevaluation/shogi_relabel_bridge.hpp"

#include "kadoka/reevaluation/active_learning.hpp"
#include "kadoka/usi.hpp"

#include <string>
#include <vector>

namespace kadoka::reevaluation {

/* {
  "責務": "元サンプルのIDを共通の識別子へ写す",
  "処理": ["1: SampleKeyを作る", "2: 検証する"],
  "引数": {"source": "元サンプル"},
  "戻り値": "共通のSampleKey",
  "エラー": "空のIDはstd::invalid_argument"
} */
SampleKey shogi_sample_key(const relabel::RelabelSource& source) {
    SampleKey key{"shogi", source.dataset_id, source.dataset_revision, source.sample_id};
    validate_sample_key(key);
    return key;
}

/* {
  "責務": "評価ごとの成否を共通の結果へ集約する",
  "処理": ["1: 成功と失敗のIDを分ける", "2: 状態を決める"],
  "引数": {"record": "再評価record"},
  "戻り値": "共通の再評価結果",
  "エラー": "空のIDはstd::invalid_argument"
} */
ReevaluationResult to_reevaluation_result(const relabel::RelabelRecord& record) {
    ReevaluationResult result;
    result.key = shogi_sample_key(record.source);
    for (const relabel::RelabelEvaluation& evaluation : record.evaluations) {
        auto& ids = evaluation.status == relabel::RelabelEvaluationStatus::completed ? result.completed_evaluator_ids
                                                                                     : result.failed_evaluator_ids;
        ids.push_back(evaluation.participant.value);
    }
    if (result.completed_evaluator_ids.empty()) {
        result.status = ReevaluationStatus::failed;
        result.error = "no evaluator completed";
    } else {
        result.status =
            result.failed_evaluator_ids.empty() ? ReevaluationStatus::completed : ReevaluationStatus::partial;
    }
    return result;
}

/* {
  "責務": "成功した評価の行動の不一致を返す",
  "処理": ["1: 着手はUSI、投了などは種別番号の文字列にする", "2: 2件以上なら不一致を計算する"],
  "引数": {"record": "再評価record"},
  "戻り値": "不一致またはnullopt"
} */
std::optional<double> relabel_disagreement(const relabel::RelabelRecord& record) {
    std::vector<std::string> actions;
    for (const relabel::RelabelEvaluation& evaluation : record.evaluations) {
        if (evaluation.status != relabel::RelabelEvaluationStatus::completed || !evaluation.search_result)
            continue;
        const shogi::SearchResult& search = *evaluation.search_result;
        actions.push_back(search.action == shogi::EngineAction::Move
                              ? shogi::move_to_usi(search.best_move)
                              : "action:" + std::to_string(static_cast<int>(search.action)));
    }
    if (actions.size() < 2)
        return std::nullopt;
    return action_disagreement(actions);
}

} /* namespace kadoka::reevaluation */
