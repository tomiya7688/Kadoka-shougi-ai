#include "kadoka/expert_connection/yukimura_adapter.hpp"

#include "kadoka/usi.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <exception>
#include <string>

namespace kadoka::expert_connection {

namespace {

/* {
  "責務": "failed_evidence: 探索に失敗した時の根の証拠を作る",
  "処理": ["1: 根手を空、停止理由を Failed、評価値を 0 にした証拠を返す"],
  "引数": { "expert_id": "expert の識別子", "model_version": "重みの版" },
  "戻り値": "失敗の根の証拠",
  "副作用": "なし",
  "エラー": "なし"
} */
RootEvidence failed_evidence(const std::string& expert_id, const std::string& model_version) {
    RootEvidence item;
    item.expert_id = expert_id;
    item.move.clear();
    item.scale = ScoreScale::Centipawn;
    item.bound = Bound::Estimate;
    item.score = 0.0;
    item.completed_depth = 0;
    item.nodes = 0;
    item.stop = StopReason::Failed;
    item.fallback = false;
    item.model_version = model_version;
    return item;
}

} // namespace

RootEvidence make_yukimura_root_evidence(const yukimura::YukiExpert& expert, const shogi::Position& position,
                                         std::int64_t budget_ms) {
    const yukimura::ExpertManifest manifest = expert.manifest();
    const std::string expert_id(manifest.id);
    const std::string model_version = std::to_string(manifest.network_version);

    // 予算が 0 以下の時は探索しない（ExpertRunner 側の扱いは #443 で定める）。
    if (budget_ms <= 0)
        return failed_evidence(expert_id, model_version);

    yukimura::ChoiceResult choice;
    yukimura::TimeProfile profile;
    try {
        profile = yukimura::profile_for_time(budget_ms);
        choice = expert.choose(position, profile, budget_ms);
    } catch (const std::exception&) {
        return failed_evidence(expert_id, model_version);
    }

    // 合法手が無い、または USI 表記できない手は失敗として扱う。
    if (!choice.best_move.has_value())
        return failed_evidence(expert_id, model_version);
    const std::string move = shogi::move_to_usi(*choice.best_move);
    if (move.empty())
        return failed_evidence(expert_id, model_version);

    RootEvidence item;
    item.expert_id = expert_id;
    item.move = move;
    // 仮の尺度（#518）: score は整数の固定小数点の NNUE 出力で、単位の確定は #305 待ち。
    item.scale = ScoreScale::Centipawn;
    // NNUE の評価値は推定であり、証明された値ではないため Exact にしない。
    item.bound = Bound::Estimate;
    item.score = static_cast<double>(choice.score);
    item.completed_depth = static_cast<unsigned>(choice.depth_reached);
    item.nodes = static_cast<std::uint64_t>(choice.nodes);
    // 仮の値（#518）: ChoiceResult に停止理由が無いため、深さの上限に届いたかで完了と期限切れを分ける。
    item.stop = choice.depth_reached >= profile.max_depth ? StopReason::Completed : StopReason::Deadline;
    item.fallback = false;
    item.model_version = model_version;
    return item;
}

} // namespace kadoka::expert_connection
