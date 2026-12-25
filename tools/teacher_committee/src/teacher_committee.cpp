#include "kadoka/teacher_committee/teacher_committee.hpp"

#include "kadoka/score_fusion/score_fusion.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::teacher_committee {
namespace {

/* {
  "責務": "sorted_by_participant: 教師へのポインタを participant の昇順に並べる（入力順に結果が依存しないようにする）",
  "処理": [
    "1: 入力の参照を集める",
    "2: participant の昇順に並べ替える"
  ],
  "引数": {
    "teachers": "教師の一覧"
  },
  "戻り値": "sorted: 昇順に並んだ教師へのポインタ",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<const TeacherEvaluation*> sorted_by_participant(std::span<const TeacherEvaluation> teachers) {
    std::vector<const TeacherEvaluation*> sorted;
    sorted.reserve(teachers.size());
    for (const auto& teacher : teachers)
        sorted.push_back(&teacher);
    std::sort(sorted.begin(), sorted.end(), [](const TeacherEvaluation* lhs, const TeacherEvaluation* rhs) {
        return lhs->participant < rhs->participant;
    });
    return sorted;
}

/* {
  "責務": "validate_teachers: 教師の個体ID・重み・値を検査し、重みの合計が使える値かを確かめる",
  "処理": [
    "1: 個体IDが空でなく重複しないか確かめる",
    "2: 重みが0以上の有限値か確かめる",
    "3: 値があれば有限値か確かめる",
    "4: 重みの合計が有限かつ0より大きいか確かめる"
  ],
  "引数": {
    "sorted": "participant の昇順に並んだ教師"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正ならinvalid_argument"
} */
void validate_teachers(const std::vector<const TeacherEvaluation*>& sorted) {
    double total_weight = 0.0;
    for (std::size_t index = 0; index < sorted.size(); ++index) {
        const TeacherEvaluation& teacher = *sorted[index];
        if (teacher.participant.empty())
            throw std::invalid_argument("teacher participant must not be empty");
        // 昇順なので、重複する個体IDは隣に並ぶ。
        if (index > 0 && sorted[index - 1]->participant == teacher.participant)
            throw std::invalid_argument("teacher participant must be unique");
        if (!std::isfinite(teacher.weight) || teacher.weight < 0.0)
            throw std::invalid_argument("teacher weight must be finite and non-negative");
        if (teacher.value.has_value() && !std::isfinite(*teacher.value))
            throw std::invalid_argument("teacher value must be finite when present");
        total_weight += teacher.weight;
    }
    // 重みの合計が0以下（教師が0人を含む）や非有限では、重み付き平均を定義できない。
    if (!std::isfinite(total_weight) || total_weight <= 0.0)
        throw std::invalid_argument("teacher weight sum must be finite and greater than 0");
}

} // namespace

TeacherCommitteeResult aggregate_teacher_values(std::span<const TeacherEvaluation> teachers) {
    const auto sorted = sorted_by_participant(teachers);
    validate_teachers(sorted);

    TeacherCommitteeResult result;
    result.teacher_count = sorted.size();

    // 欠損の除外と重み付き平均は既存の WeightedFusion に任せ、同じ計算を二重に持たない。
    std::vector<score_fusion::FusionInput> inputs;
    inputs.reserve(sorted.size());
    for (const TeacherEvaluation* teacher : sorted) {
        if (teacher->value.has_value())
            ++result.evaluated_count;
        else
            ++result.missing_count;
        score_fusion::FusionInput input;
        input.value = teacher->value;
        input.scale = 1.0;
        input.weight = teacher->weight;
        input.confidence = 1.0;
        inputs.push_back(input);
    }

    const score_fusion::WeightedFusion fusion;
    const std::optional<double> target = fusion.fuse(inputs);
    // 値を持つ重み正の教師が無ければ、教師目標も不一致度も作らない。
    if (!target.has_value())
        return result;
    result.target = target;

    // 同じ重みで教師目標からの重み付き分散を求める。重み0の教師は寄与しない。
    double weight_sum = 0.0;
    double squared_sum = 0.0;
    for (const TeacherEvaluation* teacher : sorted) {
        if (!teacher->value.has_value() || teacher->weight <= 0.0)
            continue;
        const double diff = *teacher->value - *target;
        weight_sum += teacher->weight;
        squared_sum += teacher->weight * diff * diff;
    }
    // target が作れた時点で有効な重みは正なので、0で割ることはない。
    result.disagreement = squared_sum / weight_sum;
    return result;
}

CommitteeRoute route_committee_result(const TeacherCommitteeResult& result, double max_agreement_disagreement) {
    // 閾値が負や非有限だと、合意と不一致の境界が定義できない。
    if (!std::isfinite(max_agreement_disagreement) || max_agreement_disagreement < 0.0)
        throw std::invalid_argument("agreement threshold must be finite and non-negative");
    // 教師目標が無ければ、学習にも探索にも振り分けない。
    if (!result.target.has_value())
        return CommitteeRoute::NoTarget;
    // aggregate_teacher_values が返す結果では target と disagreement は常に対になる。欠けていれば不整合。
    if (!result.disagreement.has_value())
        throw std::invalid_argument("disagreement must be present when target is present");
    return *result.disagreement <= max_agreement_disagreement ? CommitteeRoute::HighConfidence
                                                              : CommitteeRoute::HardPosition;
}

} // namespace kadoka::teacher_committee
