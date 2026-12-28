#include "kadoka/diffusearch/diffusearch_engine.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::diffusearch {

namespace {

/*
{
  "責務": { "result_name": "対局結果を保存用の名前にする" },
  "引数": { "result": "対局結果" },
  "戻り値": { "name": "固定名" }
}
*/
const char* result_name(runtime::GameResult result) {
    switch (result) {
    case runtime::GameResult::BlackWin:
        return "black_win";
    case runtime::GameResult::WhiteWin:
        return "white_win";
    case runtime::GameResult::Draw:
        return "draw";
    case runtime::GameResult::ReplayRequired:
        return "replay_required";
    case runtime::GameResult::Unresolved:
        return "unresolved";
    }
    return "unknown";
}

/*
{
  "責務": { "ablation_name": "遮断の種類を記録用の名前にする" },
  "引数": { "ablation": "遮断" },
  "戻り値": { "name": "固定名" }
}
*/
const char* ablation_name(FutureAblation ablation) {
    switch (ablation) {
    case FutureAblation::None:
        return "none";
    case FutureAblation::BlockFuture:
        return "block_future";
    case FutureAblation::ShuffleFuture:
        return "shuffle_future";
    }
    return "unknown";
}

} // namespace

/*
{
  "責務": { "DiffuSearchEngine::DiffuSearchEngine": "モデルと推論設定を受けて Engine を作る" },
  "引数": { "model": "モデル", "config": "推論の設定" },
  "エラー": { "std::invalid_argument": "model が null、または passes・samples が 0" }
}
*/
DiffuSearchEngine::DiffuSearchEngine(std::shared_ptr<const DiffusionModel> model, InferenceConfig config)
    : model_(std::move(model)), config_(config) {
    if (!model_) {
        throw std::invalid_argument("diffusearch engine needs a model");
    }
    if (config_.passes == 0 || config_.samples == 0) {
        throw std::invalid_argument("diffusearch passes and samples must be at least 1");
    }
}

/*
{
  "責務": { "DiffuSearchEngine::name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "dare_mo_shiranai_sekai" }
}
*/
std::string DiffuSearchEngine::name() const {
    return std::string(kDiffuSearchRegistryId);
}

/*
{
  "責務": { "DiffuSearchEngine::search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": { "position": "局面", "limits": "上限" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult DiffuSearchEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "DiffuSearchEngine::history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool DiffuSearchEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "DiffuSearchEngine::search_with_outcome": "探索し、診断つきの推論結果を返す" },
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "outcome": "推論結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
DenoiseOutcome DiffuSearchEngine::search_with_outcome(const SearchRequest& request) const {
    return run_denoise(*model_, request.position, request.history.positions, request.limits, config_, cancel_);
}

/*
{
  "責務": { "DiffuSearchEngine::search": "履歴つきの探索要求を処理し、Core の合法手から現在手を選ぶ" },
  "処理": ["run_denoise の結果から最有力の合法手を選ぶ", "未来の再生診断を info へ書く。診断は着手の選択に影響しない"],
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "result": "探索結果。終局・合法手なしは既定の手と停止理由だけ" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が一致しない" }
}
*/
SearchResult DiffuSearchEngine::search(const SearchRequest& request) {
    const DenoiseOutcome outcome = search_with_outcome(request);
    SearchResult result;
    if (outcome.legal_moves.empty()) {
        result.info = std::string(kDiffuSearchRegistryId) + " stop=" + outcome.stop;
        return result;
    }
    result.best_move = outcome.legal_moves[outcome.best_index];
    result.score_cp = outcome.value_cp.value_or(0);
    result.nodes = outcome.passes_done;
    result.depth = model_->config().layout.horizon;
    result.info = std::string(kDiffuSearchRegistryId) + " stop=" + outcome.stop +
                  " passes=" + std::to_string(outcome.passes_done) +
                  " samples=" + std::to_string(outcome.samples_done) +
                  " horizon=" + std::to_string(model_->config().layout.horizon) +
                  " seed=" + std::to_string(config_.seed) + " ablation=" + ablation_name(config_.ablation);
    if (outcome.replay_valid) {
        result.info += " replay_legal_prefix=" + std::to_string(outcome.replay.legal_prefix) +
                       " replay_failure=" + std::to_string(static_cast<int>(outcome.replay.failure));
    }
    return result;
}

/*
{
  "責務": { "DiffuSearchEngine::request_cancel": "中断を要求する" },
  "副作用": { "cancel_": "true になる" }
}
*/
void DiffuSearchEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "DiffuSearchEngine::clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void DiffuSearchEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "DiffuSearchEngine::cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "立っていれば true" }
}
*/
bool DiffuSearchEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "make_diffusearch_participant": "モデルと推論設定から競技個体を作る" },
  "引数": { "model": "モデル", "config": "推論の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_diffusearch_participant(const DiffusionModel& model, const InferenceConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = std::string(kDiffuSearchRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kDiffuSearchRegistryId);
    participant.model_version = model.fingerprint();
    const FutureLayout layout = model.config().layout;
    participant.search_config_hash = best::compute_config_hash({
        {"passes", std::to_string(config.passes)},
        {"samples", std::to_string(config.samples)},
        {"seed", std::to_string(config.seed)},
        {"ablation", ablation_name(config.ablation)},
        {"decode_order", std::to_string(static_cast<int>(config.decode_order))},
        {"consistency", std::to_string(static_cast<int>(config.consistency))},
        {"sample_selection", std::to_string(static_cast<int>(config.sample_selection))},
        {"mixing", std::to_string(static_cast<int>(model.config().mixing))},
        {"variant", std::to_string(static_cast<int>(layout.variant))},
        {"horizon", std::to_string(layout.horizon)},
        {"hidden", std::to_string(model.config().hidden)},
        {"tree_search", "none"},
        {"legal_mask", "core_generate_legal_moves"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_diffusearch_participant": "個体を作って共通 Registry へ登録する" },
  "引数": { "registry": "登録先", "model": "モデル", "config": "推論の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" }
}
*/
best::Participant register_diffusearch_participant(best::ParticipantRegistry& registry, const DiffusionModel& model,
                                                   const InferenceConfig& config) {
    best::Participant participant = make_diffusearch_participant(model, config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_diffusearch_league": "個体を Registry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": { "entrants": "個体と Engine", "options": "対局計画", "limits": "対局上限", "opening": "開始局面" },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
LeagueRun run_diffusearch_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                 const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("diffusearch league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("diffusearch league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);
    LeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const runtime::MatchResult played = runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        LeagueGameLog entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = result_name(played.outcome.result);
        entry.plies = played.accepted_moves.size();
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        run.games.push_back(std::move(entry));
    }
    return run;
}

} // namespace kadoka::shogi::diffusearch
