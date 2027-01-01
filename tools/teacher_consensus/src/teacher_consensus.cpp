#include "kadoka/teacher_consensus/teacher_consensus.hpp"

#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::teacher_consensus {
namespace {

/*
{
  "責務": { "validate_input": "候補手数・教師ID・値の長さ・有限性・尺度の範囲を検証する" },
  "処理": [
    "1: 候補手数と教師数を検証する",
    "2: 教師IDの空と重複を検証する",
    "3: 値の長さと有限性を検証し、wdlの範囲を確かめる",
    "4: 失敗教師の値が全て欠損であることを確かめる"
  ],
  "引数": {
    "input": "検証する合意計算の入力"
  },
  "戻り値": {},
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {
    "invalid_argument": "契約違反の入力を検出した場合"
  }
}
*/
void validate_input(const ConsensusInput& input) {
    if (input.candidate_count == 0)
        throw std::invalid_argument("candidate_count must be at least 1");
    if (input.teachers.empty())
        throw std::invalid_argument("at least one teacher is required");

    std::set<std::string> ids;
    for (const TeacherColumn& teacher : input.teachers) {
        if (teacher.teacher_id.empty())
            throw std::invalid_argument("teacher_id must not be empty");
        if (!ids.insert(teacher.teacher_id).second)
            throw std::invalid_argument("teacher_id must be unique");
        if (teacher.values.size() != input.candidate_count)
            throw std::invalid_argument("teacher values must match candidate_count");

        for (const std::optional<double>& value : teacher.values) {
            if (!value)
                continue;
            if (teacher.failed)
                throw std::invalid_argument("a failed teacher must not have values");
            if (!std::isfinite(*value))
                throw std::invalid_argument("teacher values must be finite");
            if (teacher.scale == ScaleKind::wdl && (*value < 0.0 || *value > 1.0))
                throw std::invalid_argument("wdl values must be within [0, 1]");
        }
    }
}

/*
{
  "責務": { "rank_teacher": "1教師の候補手を教師内順位と尺度別regretへ変換する" },
  "処理": [
    "1: 失敗教師なら全て欠損のまま返す",
    "2: 教師内の最良値を求める",
    "3: 同点を同順位とする順位（1+より大きい値の数）を求める",
    "4: 最良値からの差をregretとし、1位の候補手を集める"
  ],
  "引数": {
    "column": "1教師の入力",
    "candidate_count": "候補手数"
  },
  "戻り値": {
    "result": "教師内順位・尺度別regret・1位の候補手"
  },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {},
  "補足": [
    "値は尺度を混ぜず、この教師の中だけで比較する"
  ]
}
*/
TeacherResult rank_teacher(const TeacherColumn& column, std::size_t candidate_count) {
    TeacherResult result;
    result.teacher_id = column.teacher_id;
    result.scale = column.scale;
    result.failed = column.failed;
    result.ranks.assign(candidate_count, std::nullopt);
    result.regrets.assign(candidate_count, std::nullopt);
    if (column.failed)
        return result;

    std::optional<double> best;
    for (const std::optional<double>& value : column.values) {
        if (value && (!best || *value > *best))
            best = value;
    }
    if (!best)
        return result;

    for (std::size_t candidate = 0; candidate < candidate_count; ++candidate) {
        const std::optional<double>& value = column.values[candidate];
        if (!value)
            continue;
        std::size_t greater = 0;
        for (const std::optional<double>& other : column.values) {
            if (other && *other > *value)
                ++greater;
        }
        result.ranks[candidate] = greater + 1;
        result.regrets[candidate] = *best - *value;
        if (greater == 0)
            result.top_candidates.push_back(candidate);
    }
    return result;
}

} // namespace

/*
{
  "責務": { "build_teacher_consensus": "教師列を検証し、教師内順位・尺度別regret・合意度を計算する" },
  "処理": [
    "1: 入力を検証する",
    "2: 教師ごとに順位とregretを求める",
    "3: 評価教師の1位集合から、1位に入った教師数が最大の候補手を選ぶ（同数は添字の小さい方）",
    "4: その候補手を1位に含む評価教師数と、評価教師数に対する割合を求める"
  ],
  "引数": {
    "input": "候補手数と教師列"
  },
  "戻り値": {
    "report": "教師ごとの結果と合意度"
  },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {
    "invalid_argument": "入力の契約違反（validate_input を参照）"
  },
  "補足": [
    "合意候補が無い（評価教師が無い、または全教師で1位が無い）場合は agreement を nullopt にする"
  ]
}
*/
ConsensusReport build_teacher_consensus(const ConsensusInput& input) {
    validate_input(input);

    ConsensusReport report;
    report.teachers.reserve(input.teachers.size());
    std::vector<std::size_t> top_counts(input.candidate_count, 0);
    for (const TeacherColumn& column : input.teachers) {
        TeacherResult result = rank_teacher(column, input.candidate_count);
        if (result.failed) {
            ++report.failed_teachers;
        } else {
            ++report.evaluated_teachers;
            for (const std::size_t candidate : result.top_candidates)
                ++top_counts[candidate];
        }
        report.teachers.push_back(std::move(result));
    }

    /* 同数の候補手は添字の小さい方を選ぶ（0票の候補手は選ばない）。 */
    std::size_t best_count = 0;
    for (std::size_t candidate = 0; candidate < input.candidate_count; ++candidate) {
        if (top_counts[candidate] > best_count) {
            best_count = top_counts[candidate];
            report.consensus_candidate = candidate;
        }
    }

    if (report.consensus_candidate) {
        const std::size_t consensus = *report.consensus_candidate;
        for (const TeacherResult& result : report.teachers) {
            if (result.failed)
                continue;
            for (const std::size_t candidate : result.top_candidates) {
                if (candidate == consensus) {
                    ++report.agreeing_teachers;
                    break;
                }
            }
        }
        report.agreement =
            static_cast<double>(report.agreeing_teachers) / static_cast<double>(report.evaluated_teachers);
    }
    return report;
}

} // namespace kadoka::teacher_consensus
