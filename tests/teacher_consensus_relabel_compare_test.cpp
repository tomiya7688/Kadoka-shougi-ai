#include "kadoka/relabel/relabeler.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/teacher_consensus/teacher_consensus.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::teacher_consensus::build_teacher_consensus;
using kadoka::teacher_consensus::ConsensusInput;
using kadoka::teacher_consensus::ConsensusReport;
using kadoka::teacher_consensus::ScaleKind;
using kadoka::teacher_consensus::TeacherColumn;

/* 初期局面の合法手から選んだ固定の候補手です。 */
constexpr std::array<const char*, 5> kCandidates{"7g7f", "2g2f", "5g5f", "3g3f", "6i7h"};
constexpr std::size_t kTeacherCount = 3;

/*
{
  "責務": { "TeacherPlan": "1試行で1教師が返す失敗の有無と候補手ごとの評価値を保持する" },
  "フィールド": {
    "failed": "backendが例外を送出するか",
    "values": "候補手ごとの教師固有の尺度の値（同じ教師内で重複しない）"
  }
}
*/
struct TeacherPlan {
    bool failed = false;
    std::array<std::int32_t, kCandidates.size()> values{};
};

/*
{
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "runtime_error": "条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "make_plan": "固定seedの乱数から1教師分の評価計画を作る（Issue #563）" },
  "処理": [
    "1: 10分の1の確率で失敗にする",
    "2: 0から4の順位を標準に依存しないFisher-Yatesで並べ替える",
    "3: 教師ごとの尺度（cp、8倍のcp、詰み相当の大きな値）へ写す"
  ],
  "引数": { "rng": "固定seedの乱数生成器", "teacher": "教師番号（0から2）" },
  "戻り値": { "plan": "生成した評価計画" },
  "副作用": { "rng": "乱数の状態を進める" }
}
*/
TeacherPlan make_plan(std::mt19937& rng, const std::size_t teacher) {
    TeacherPlan plan;
    plan.failed = rng() % 10 == 0;
    std::array<std::int32_t, kCandidates.size()> order{0, 1, 2, 3, 4};
    for (std::size_t i = order.size() - 1; i > 0; --i)
        std::swap(order[i], order[rng() % (i + 1)]);
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (teacher == 0)
            plan.values[i] = order[i] * 50 - 100;
        else if (teacher == 1)
            plan.values[i] = (order[i] * 50 - 100) * 8;
        else
            plan.values[i] = 30000 - (4 - order[i]);
    }
    return plan;
}

/*
{
  "責務": { "make_backend": "評価計画の最良候補手と値を返すbackendを作る" },
  "処理": [ "1: 失敗計画なら例外を送出する", "2: 値が最大の候補手と値をSearchResultに入れる" ],
  "引数": { "plan": "参照する評価計画（backendより長く生存する）" },
  "戻り値": { "backend": "決定論的なテストbackend" },
  "エラー": { "runtime_error": "失敗計画の評価を呼んだとき" }
}
*/
kadoka::shogi::runtime::FunctionAIBackend make_backend(const TeacherPlan& plan) {
    return {kadoka::shogi::runtime::AIBackendKind::Native, "planned",
            [&plan](const kadoka::shogi::Position&, const kadoka::shogi::SearchLimits&) {
                if (plan.failed)
                    throw std::runtime_error("planned failure");
                const auto best = static_cast<std::size_t>(std::max_element(plan.values.begin(), plan.values.end()) -
                                                           plan.values.begin());
                kadoka::shogi::SearchResult result;
                result.best_move = kadoka::shogi::runtime::move_from_usi(kCandidates[best]);
                result.score_cp = plan.values[best];
                return result;
            }};
}

/*
{
  "責務": { "run_comparison": "固定seed 563 で既存relabelingの記録と尺度別集約を比較する" },
  "処理": [
    "1: 200試行で3教師の評価計画を作り、既存の evaluate_relabel_sample を実行する",
    "2: 既存recordの着手の多数決（同数は候補添字の小さい方）と成功数を求める",
    "3: recordの成否を失敗区分に写し、候補手ごとの値から合意を計算して一致を確かめる",
    "4: cpの生平均で選ぶ手が合意と異なる件数を数え、集計を1行で出力する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "標準出力": "集計を1行表示する" },
  "エラー": { "runtime_error": "互換性または一致の期待が崩れたとき" }
}
*/
void run_comparison() {
    using namespace kadoka;
    const shogi::Position initial = shogi::Position::startpos();
    const relabel::RelabelSource source{.dataset_id = "teacher-consensus-compare",
                                        .dataset_revision = "r1",
                                        .sample_id = "startpos",
                                        .position_sfen = initial.to_sfen(),
                                        .observed_move_usi = "2g2f",
                                        .observed_score_cp = 24};
    std::mt19937 rng(563u);
    std::size_t with_consensus = 0;
    std::size_t agreeing_sum = 0;
    std::size_t completed_sum = 0;
    std::size_t raw_mean_differs = 0;
    for (std::size_t trial = 0; trial < 200; ++trial) {
        std::array<TeacherPlan, kTeacherCount> plans{};
        for (std::size_t teacher = 0; teacher < kTeacherCount; ++teacher)
            plans[teacher] = make_plan(rng, teacher);
        auto first = make_backend(plans[0]);
        auto second = make_backend(plans[1]);
        auto third = make_backend(plans[2]);
        const std::vector<relabel::RelabelEvaluator> evaluators{
            {{"sha256:" + std::string(64, '1')}, "v1", "cp", &first},
            {{"sha256:" + std::string(64, '2')}, "v1", "cp8", &second},
            {{"sha256:" + std::string(64, '3')}, "v1", "mate", &third},
        };
        const relabel::RelabelRecord record = relabel::evaluate_relabel_sample(source, evaluators);
        require(record.evaluations.size() == kTeacherCount && record.source.observed_move_usi == "2g2f" &&
                    record.source.observed_score_cp == 24,
                "existing record must keep every evaluation and the original labels");

        std::array<std::size_t, kCandidates.size()> votes{};
        std::array<double, kCandidates.size()> sums{};
        std::size_t completed = 0;
        ConsensusInput input{kCandidates.size(), {}};
        for (std::size_t teacher = 0; teacher < kTeacherCount; ++teacher) {
            const relabel::RelabelEvaluation& evaluation = record.evaluations[teacher];
            TeacherColumn column;
            column.teacher_id = evaluation.participant.value;
            column.scale = teacher == 2 ? ScaleKind::mate : ScaleKind::cp;
            column.failed = evaluation.status == relabel::RelabelEvaluationStatus::failed;
            require(column.failed == plans[teacher].failed, "record status must match the planned failure");
            column.values.assign(kCandidates.size(), std::nullopt);
            if (!column.failed) {
                ++completed;
                const std::string move = shogi::runtime::move_to_usi(evaluation.search_result->best_move);
                for (std::size_t candidate = 0; candidate < kCandidates.size(); ++candidate) {
                    column.values[candidate] = plans[teacher].values[candidate];
                    sums[candidate] += plans[teacher].values[candidate];
                    if (move == kCandidates[candidate])
                        ++votes[candidate];
                }
            }
            input.teachers.push_back(std::move(column));
        }

        const ConsensusReport report = build_teacher_consensus(input);
        require(report.evaluated_teachers == completed && report.failed_teachers == kTeacherCount - completed,
                "teacher counts must match the record statuses");
        if (completed == 0) {
            require(!report.consensus_candidate, "no completed evaluation must give no consensus");
            continue;
        }
        const auto majority = static_cast<std::size_t>(std::max_element(votes.begin(), votes.end()) - votes.begin());
        require(report.consensus_candidate == std::optional<std::size_t>{majority},
                "consensus must equal the majority of recorded best moves");
        require(report.agreeing_teachers == votes[majority], "agreement count must equal the recorded majority");

        const auto raw_mean = static_cast<std::size_t>(std::max_element(sums.begin(), sums.end()) - sums.begin());
        if (raw_mean != majority)
            ++raw_mean_differs;
        ++with_consensus;
        agreeing_sum += votes[majority];
        completed_sum += completed;
    }
    std::cout << "teacher_consensus relabel compare seed 563: trials=200 with_consensus=" << with_consensus
              << " agreeing_sum=" << agreeing_sum << " completed_sum=" << completed_sum
              << " raw_mean_differs=" << raw_mean_differs << '\n';
}

} // namespace

/*
{
  "責務": { "main": "既存relabelingとの比較を実行し、失敗時は非0で終了する" },
  "引数": {},
  "戻り値": { "exit_code": "一致すれば0" },
  "エラー": { "runtime_error": "main内で捕捉して終了コードにする" }
}
*/
int main() {
    try {
        run_comparison();
    } catch (const std::exception& error) {
        std::cerr << "teacher_consensus_relabel_compare_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
