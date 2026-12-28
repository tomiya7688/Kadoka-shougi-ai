#include "kadoka/merry_slime/expert_runner.hpp"

#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::merry_slime {

void ExpertRunner::register_expert(ExpertSpec spec, ExpertCall call) {
    // 1: 宣言の識別子・系統・版が空でないことを確かめる（Issue #443）
    if (spec.id.empty() || spec.family.empty() || spec.version.empty())
        throw std::invalid_argument("expert runner: id, family and version must be non-empty");
    // 2: 取消可能で、費用が0以上の有限値であることを確かめる（Issue #443）
    if (!spec.cancellable)
        throw std::invalid_argument("expert runner: non-cancellable experts cannot be registered");
    if (!std::isfinite(spec.cost_ms) || spec.cost_ms < 0.0)
        throw std::invalid_argument("expert runner: cost_ms must be finite and non-negative");
    // 3: 実行関数が空でないことを確かめる（Issue #443）
    if (!call)
        throw std::invalid_argument("expert runner: call must not be empty");
    // 4: 識別子が既存の登録と重複しないことを確かめる（Issue #443）
    if (find(spec.id) != nullptr)
        throw std::invalid_argument("expert runner: duplicate expert id");
    // 5: 登録する（Issue #443）
    experts_.push_back(Registered{std::move(spec), std::move(call)});
}

ExpertRunReport ExpertRunner::run(const BudgetPlan& plan) const {
    // 1: 実時間の時計で run(plan, clock) に委ねる（Issue #443、#498）
    return run(plan, SteadyClock{});
}

ExpertRunReport ExpertRunner::run(const BudgetPlan& plan, const Clock& clock) const {
    ExpertRunReport report;
    for (const ExpertShare& share : plan.shares) {
        ExpertRunRecord record;
        record.expert_id = share.expert_id;

        // 1: 割り当てごとに登録を探す。無ければ失敗として記録する（Issue #443）
        const Registered* target = find(share.expert_id);
        if (target == nullptr) {
            record.status = EvidenceStatus::Failed;
            record.reason = "未登録の専門AI";
            report.records.push_back(record);
            continue;
        }

        // 2: 実行関数の呼び出しの前後の時刻を共通時計で読み、例外は失敗として扱う（Issue #443、#498）
        ExpertCallResult result;
        std::string failure;
        const double started_ms = clock.now_ms();
        try {
            result = target->call(share);
        } catch (const std::exception& error) {
            failure = std::string("実行中の例外: ") + error.what();
        } catch (...) {
            failure = "実行中の不明な例外";
        }
        record.measured_ms = clock.now_ms() - started_ms;
        record.elapsed_ms = result.elapsed_ms;
        record.nodes_used = result.nodes_used;

        // 3〜6: 失敗・不整合・超過を順に判定し、完了した評価だけを採用する（Issue #443、#498）
        if (!failure.empty()) {
            record.status = EvidenceStatus::Failed;
            record.reason = failure;
        } else if (!std::isfinite(result.elapsed_ms) || result.elapsed_ms < 0.0) {
            record.status = EvidenceStatus::Failed;
            record.reason = "使った時間が不正";
        } else {
            bool mismatched = false;
            for (const RootEvidence& evidence : result.evidences)
                mismatched = mismatched || evidence.expert_id != share.expert_id;
            if (mismatched) {
                record.status = EvidenceStatus::Failed;
                record.reason = "別の専門AIの評価を含む";
            } else if (result.elapsed_ms > share.time_ms) {
                record.status = EvidenceStatus::TimedOut;
                record.reason = "時間超過";
            } else if (result.nodes_used > share.nodes) {
                record.status = EvidenceStatus::TimedOut;
                record.reason = "ノード超過";
            } else {
                record.status = EvidenceStatus::Completed;
                record.evidence_count = result.evidences.size();
                report.evidences.insert(report.evidences.end(), result.evidences.begin(), result.evidences.end());
            }
        }
        report.records.push_back(record);
    }
    return report;
}

const ExpertRunner::Registered* ExpertRunner::find(const std::string& id) const {
    // 1〜2: 登録を宣言順に調べ、一致するものを返す（Issue #443）
    for (const Registered& registered : experts_) {
        if (registered.spec.id == id)
            return &registered;
    }
    return nullptr;
}

} // namespace kadoka::merry_slime
