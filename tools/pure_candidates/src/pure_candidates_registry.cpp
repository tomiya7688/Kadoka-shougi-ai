#include "kadoka/pure_candidates/pure_candidates_registry.hpp"

#include "kadoka/pure_candidates/pure_candidates.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::pure_candidates {

namespace {

// 既定設定。個別 Issue は未定のため、#493 の初期値を使う（仮の値ではなく、#493 の確定値として固定する）。
constexpr unsigned kMinimaxDepth = 2;        // #493 初期値: 固定深さ2（minimax・alpha-beta 共通）
constexpr std::uint64_t kSeed = 1;           // #493 初期値: 乱数の固定 seed
constexpr double kEpsilon = 0.1;             // #493 初期値: ε=0.1
constexpr double kTemperatureCp = 100.0;     // #493 初期値: 温度 100cp
constexpr std::size_t kTopK = 3;             // #493 初期値: K=3
constexpr double kUctExploration = 1.4;      // #493 初期値: UCT の c=1.4
constexpr std::size_t kUctIterations = 1000; // #493 初期値: UCT 反復 1000
constexpr std::size_t kUctRolloutCap = 200; // #493 初期値: ロールアウト上限 200 手（個別 Issue 未定）

// 共通の個体設定（ai_league の既存規約に合わせ、node と時間の上限で止める）。
constexpr const char* kOrchestratorMode = "none";               // #493: 単独 AI のため orchestrator は無し
constexpr const char* kTimeControlLimit = "node_or_time_limit"; // #493: SearchLimits の node・time 上限

/*
{
  "責務": { "candidate_search_config": "手法ごとの既定設定を、hash 用の map にする" },
  "引数": { "technique": "手法名" },
  "戻り値": { "config": "正規化前の設定 map" },
  "エラー": { "std::invalid_argument": "未知の手法名" }
}
*/
std::map<std::string, std::string> candidate_search_config(std::string_view technique) {
    const std::string seed = std::to_string(kSeed);
    const std::string depth = std::to_string(kMinimaxDepth);
    const std::string top_k = std::to_string(kTopK);
    if (technique == "minimax") {
        return {{"depth", depth}, {"evaluation", "static_evaluate_v1"}};
    }
    if (technique == "alpha_beta") {
        return {{"depth", depth}, {"evaluation", "static_evaluate_v1"}};
    }
    if (technique == "evaluation") {
        return {{"depth", "1"}, {"evaluation", "static_evaluate_v1"}};
    }
    if (technique == "uniform_random") {
        return {{"seed", seed}};
    }
    if (technique == "epsilon_greedy") {
        return {{"epsilon", "0.1"}, {"seed", seed}};
    }
    if (technique == "softmax_move_sampling") {
        return {{"temperature_cp", "100"}, {"seed", seed}};
    }
    if (technique == "topk_random") {
        return {{"k", top_k}, {"seed", seed}};
    }
    if (technique == "rank_sampling") {
        return {{"weight", "1/rank"}, {"seed", seed}};
    }
    if (technique == "median_rank_random") {
        return {{"k", top_k}, {"seed", seed}};
    }
    if (technique == "median_score_random") {
        return {{"k", top_k}, {"seed", seed}};
    }
    if (technique == "mcts_uct") {
        return {{"exploration", "1.4"},
                {"iterations", std::to_string(kUctIterations)},
                {"rollout_cap", std::to_string(kUctRolloutCap)},
                {"seed", seed}};
    }
    throw std::invalid_argument("unknown pure candidate technique");
}

} // namespace

/*
{
  "責務": { "candidate_techniques": "Registry へ登録する 11 候補の手法名を、固定の順序で返す" },
  "戻り値": { "techniques": "手法名の一覧（ASCII token）" }
}
*/
const std::vector<std::string_view>& candidate_techniques() {
    static const std::vector<std::string_view> techniques = {
        "minimax",
        "alpha_beta",
        "evaluation",
        "uniform_random",
        "epsilon_greedy",
        "softmax_move_sampling",
        "topk_random",
        "rank_sampling",
        "median_rank_random",
        "median_score_random",
        "mcts_uct",
    };
    return techniques;
}

/*
{
  "責務": { "make_candidate_participants": "11 候補の競技個体を作る（kind=classical、layer=raw、family と model_id は pure_<手法>）" },
  "戻り値": { "participants": "11 件の個体（候補一覧の順）" }
}
*/
std::vector<best::Participant> make_candidate_participants() {
    std::vector<best::Participant> participants;
    participants.reserve(candidate_techniques().size());
    for (const std::string_view technique : candidate_techniques()) {
        best::Participant participant;
        // kind は既存 Registry v1 の classical を使う（#493）。pure_candidate 種は v1 に無いため追加しない。
        participant.kind = best::ParticipantKind::classical;
        participant.family = "pure_" + std::string(technique);
        // layer は既存 Registry v1 の raw を使う（#493）。pure 層は v1 に無いため追加しない。
        participant.layer = best::LayerType::raw;
        participant.model_id = participant.family;
        participant.model_version = "v1";
        participant.search_config_hash = best::compute_config_hash(candidate_search_config(technique));
        participant.orchestrator_config_hash = best::compute_config_hash({{"mode", kOrchestratorMode}});
        participant.time_control_config_hash = best::compute_config_hash({{"limit", kTimeControlLimit}});
        participant.id = best::participant_id(participant);
        participants.push_back(std::move(participant));
    }
    return participants;
}

/*
{
  "責務": { "make_candidate_engine": "手法名から既定設定の Engine を作る" },
  "引数": { "technique": "candidate_techniques() に含まれる手法名" },
  "戻り値": { "engine": "既定設定の Engine（name() は pure_<手法>）" },
  "エラー": { "std::invalid_argument": "未知の手法名" }
}
*/
std::unique_ptr<Engine> make_candidate_engine(std::string_view technique) {
    if (technique == "minimax") {
        return std::make_unique<MinimaxEngine>(kMinimaxDepth);
    }
    if (technique == "alpha_beta") {
        return std::make_unique<AlphaBetaEngine>(kMinimaxDepth);
    }
    if (technique == "evaluation") {
        return std::make_unique<EvaluationEngine>();
    }
    if (technique == "uniform_random") {
        return std::make_unique<UniformRandomEngine>(kSeed);
    }
    if (technique == "epsilon_greedy") {
        return std::make_unique<EpsilonGreedyEngine>(kEpsilon, kSeed);
    }
    if (technique == "softmax_move_sampling") {
        return std::make_unique<SoftmaxSamplingEngine>(kTemperatureCp, kSeed);
    }
    if (technique == "topk_random") {
        return std::make_unique<TopKRandomEngine>(kTopK, kSeed);
    }
    if (technique == "rank_sampling") {
        return std::make_unique<RankSamplingEngine>(kSeed);
    }
    if (technique == "median_rank_random") {
        return std::make_unique<MedianRankRandomEngine>(kTopK, kSeed);
    }
    if (technique == "median_score_random") {
        return std::make_unique<MedianScoreRandomEngine>(kTopK, kSeed);
    }
    if (technique == "mcts_uct") {
        return std::make_unique<UctEngine>(kUctExploration, kUctIterations, kUctRolloutCap, kSeed);
    }
    throw std::invalid_argument("unknown pure candidate technique");
}

/*
{
  "責務": { "register_candidate_participants": "11 候補の個体を共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry" },
  "副作用": { "registry": "11 件の個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
void register_candidate_participants(best::ParticipantRegistry& registry) {
    for (const best::Participant& participant : make_candidate_participants()) {
        registry.register_participant(participant);
    }
}

} // namespace kadoka::shogi::pure_candidates
