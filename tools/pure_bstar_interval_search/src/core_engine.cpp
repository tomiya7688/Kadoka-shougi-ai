#include "kadoka/pure_bstar/core_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::pure_bstar {

namespace {

/*
{
  "責務": { "kEngineName": "Engine 名。Registry の family と一致させる" }
}
*/
constexpr const char* kEngineName = "pure_bstar_interval_search";

/*
{
  "責務": { "CoreState": "探索で使う Core の局面の型の別名" }
}
*/
using CoreState = shogi::Position;

/*
{
  "責務": { "CoreMove": "探索で使う Core の手の型の別名" }
}
*/
using CoreMove = shogi::Move;

/*
{
  "責務": { "check_config": "探索の初期設定の深さ上限と経験的幅が範囲内かを確かめる" },
  "処理": [
    "深さ上限が 1 以上 kMaxSearchDepth 以下かを確かめる",
    "経験的幅が 0 以上の有限値かを確かめる"
  ],
  "引数": { "config": "確かめる設定" },
  "戻り値": { "なし": "範囲外なら例外を投げる" },
  "エラー": { "std::invalid_argument": "深さ上限または経験的幅が範囲外" }
}
*/
void check_config(const PureBStarConfig& config) {
    if (config.max_depth < 1 || config.max_depth > kMaxSearchDepth)
        throw std::invalid_argument("pure bstar max_depth must be within 1..kMaxSearchDepth");
    if (!std::isfinite(config.empirical_half_width) || config.empirical_half_width < 0.0)
        throw std::invalid_argument("pure bstar empirical_half_width must be finite and non-negative");
}

/*
{
  "責務": { "terminal_for_mover": "終局の判定結果を、経路末尾の手番側の視点へ変換する" },
  "処理": [
    "局面が詰みか合法手なしなら、敗者が手番側かで勝ち負けを決める",
    "千日手の判定を使い、連続王手の反則側なら敗け、通常の千日手なら引き分けにする",
    "どれにも当たらなければ終局でない（空）とする"
  ],
  "引数": {
    "history": "初期局面から経路末尾までの局面列（千日手判定に使う）",
    "mover": "経路末尾の手番"
  },
  "戻り値": { "result": "手番側の視点の終局結果。終局でなければ空" },
  "副作用": "なし"
}
*/
std::optional<TerminalResult> terminal_for_mover(std::span<const CoreState> history, shogi::Color mover) {
    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(history.back());
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing && terminal.loser.has_value()) {
        return *terminal.loser == mover ? TerminalResult::Loss : TerminalResult::Win;
    }
    const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(history);
    switch (repetition.status) {
    case shogi::RepetitionStatus::None:
        return std::nullopt;
    case shogi::RepetitionStatus::Draw:
        return TerminalResult::Draw;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        return mover == shogi::Color::Black ? TerminalResult::Loss : TerminalResult::Win;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        return mover == shogi::Color::White ? TerminalResult::Loss : TerminalResult::Win;
    }
    return std::nullopt;
}

/*
{
  "責務": { "make_core_callbacks": "Core の局面に対する探索の関数（合法手・遷移・終局・静的評価）を作る" },
  "処理": [
    "合法手は Core の合法手生成、遷移は after_move を使う",
    "終局は探索対象より前の履歴と探索経路を合わせて、履歴つきで判定する",
    "評価は固定の駒価値（MaterialEvaluator）を手番側の視点で返す"
  ],
  "引数": { "history": "探索要求の履歴（末尾が根の局面）" },
  "戻り値": { "callbacks": "探索に渡す関数の組" },
  "副作用": "なし"
}
*/
Callbacks<CoreState, CoreMove> make_core_callbacks(std::span<const CoreState> history) {
    const std::vector<CoreState> prior(history.begin(), history.end());
    Callbacks<CoreState, CoreMove> callbacks;
    callbacks.legal_moves = [](const CoreState& position) { return shogi::generate_legal_moves(position); };
    callbacks.apply = [](const CoreState& position, const CoreMove& move) { return position.after_move(move); };
    callbacks.terminal = [prior](const std::vector<CoreState>& path) -> std::optional<TerminalResult> {
        const shogi::Color mover = path.back().side_to_move();
        /* { "処理": "経路の先頭は根で履歴の末尾と同じ局面なので、履歴に続きの局面だけを足す" } */
        std::vector<CoreState> full = prior;
        full.insert(full.end(), path.begin() + 1, path.end());
        return terminal_for_mover(std::span<const CoreState>(full), mover);
    };
    callbacks.evaluate = [](const CoreState& position) {
        const alpha_beta::MaterialEvaluator evaluator;
        return static_cast<double>(evaluator.evaluate(position));
    };
    return callbacks;
}

/*
{
  "責務": { "to_score_cp": "根視点の評価値を Engine の整数の評価値へ丸める" },
  "処理": ["範囲に収まるように丸め、int32 の範囲に収める"],
  "引数": { "value": "根視点の評価値" },
  "戻り値": { "score": "整数の評価値" }
}
*/
std::int32_t to_score_cp(double value) {
    const double bounded = std::clamp(std::round(value), -static_cast<double>(std::numeric_limits<std::int32_t>::max()),
                                      static_cast<double>(std::numeric_limits<std::int32_t>::max()));
    return static_cast<std::int32_t>(bounded);
}

/*
{
  "責務": { "stop_reason_name": "停止理由を info 欄の名前へ変換する" },
  "処理": ["停止理由ごとに固定の名前を返す"],
  "引数": { "stop": "停止理由" },
  "戻り値": { "name": "停止理由の名前" }
}
*/
std::string stop_reason_name(StopReason stop) {
    switch (stop) {
    case StopReason::Separated:
        return "separated";
    case StopReason::Exhausted:
        return "exhausted";
    case StopReason::NodeBudget:
        return "node_budget";
    case StopReason::Deadline:
        return "deadline";
    case StopReason::Cancelled:
        return "cancelled";
    }
    return "unknown";
}

} // namespace

PureBStarIntervalEngine::PureBStarIntervalEngine(PureBStarConfig config) : config_(config) {
    check_config(config_);
}

std::string PureBStarIntervalEngine::name() const {
    return kEngineName;
}

shogi::SearchResult PureBStarIntervalEngine::search(const shogi::Position& position,
                                                    const shogi::SearchLimits& limits) {
    const std::span<const shogi::Position> single(&position, 1);
    const shogi::SearchRequest request{position, limits, shogi::SearchHistoryView{single}};
    return search(request);
}

shogi::SearchResult PureBStarIntervalEngine::search(const shogi::SearchRequest& request) {
    const std::span<const shogi::Position> history = request.history.positions;
    if (history.empty())
        throw std::invalid_argument("search request history must not be empty");
    if (!shogi::detail::same_position(history.back(), request.position))
        throw std::invalid_argument("search request history must end at the searched position");
    if (request.limits.depth_limit.has_value() && *request.limits.depth_limit == 0)
        throw std::invalid_argument("depth_limit must be at least 1");

    /* { "処理": "制限を探索の上限へ変換する。深さは設定と制限の小さい方、展開回数は制限を優先する" } */
    Options options;
    options.max_depth = config_.max_depth;
    if (request.limits.depth_limit.has_value())
        options.max_depth = static_cast<int>(std::min(static_cast<unsigned long long>(*request.limits.depth_limit),
                                                      static_cast<unsigned long long>(options.max_depth)));
    options.expansion_budget =
        request.limits.node_limit.has_value() ? *request.limits.node_limit : config_.expansion_budget;
    options.empirical_half_width = config_.empirical_half_width;
    if (request.limits.time_limit.has_value())
        options.time_limit = request.limits.time_limit;

    const auto callbacks = make_core_callbacks(history);
    const auto outcome = BStarIntervalSearch<CoreState, CoreMove>::search(request.position, callbacks, options);

    shogi::SearchResult result;
    result.best_move = outcome.best_move.value_or(CoreMove{});
    result.score_cp = to_score_cp(outcome.value);
    result.nodes = outcome.expansions;
    result.depth = static_cast<unsigned>(options.max_depth);
    result.info = "pure_bstar_interval_search max_depth=" + std::to_string(options.max_depth) +
                  " expansion_budget=" + std::to_string(options.expansion_budget) +
                  " expansions=" + std::to_string(outcome.expansions) +
                  " nodes_created=" + std::to_string(outcome.nodes_created) +
                  " stop=" + stop_reason_name(outcome.stop) +
                  " proven=" + std::string(outcome.proven ? "true" : "false") +
                  " overlap=" + std::to_string(outcome.overlap_count) +
                  " tree_heap_bytes=" + std::to_string(outcome.tree_heap_bytes) +
                  " heap_measured=" + std::string(outcome.heap_measured ? "true" : "false") +
                  " lower=" + std::to_string(to_score_cp(outcome.root_interval.lower)) +
                  " upper=" + std::to_string(to_score_cp(outcome.root_interval.upper)) + " seed=none(no randomness)";
    return result;
}

bool PureBStarIntervalEngine::history_aware() const {
    return true;
}

best::Participant make_registry_participant(const PureBStarConfig& config) {
    check_config(config);
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = kEngineName;
    participant.layer = best::LayerType::raw;
    participant.model_id = "none";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"evaluator", "material"},
        {"max_depth", std::to_string(config.max_depth)},
        {"expansion_budget", std::to_string(config.expansion_budget)},
        {"empirical_half_width", std::to_string(config.empirical_half_width)},
        {"seed", "none"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"orchestrator", "none"},
    });
    participant.time_control_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"time_control", "expansion_budget_only"},
    });
    participant.id = best::participant_id(participant);
    const auto errors = best::validate_participant(participant);
    if (!errors.empty())
        throw std::invalid_argument("pure bstar participant is invalid: " + errors.front());
    return participant;
}

} // namespace kadoka::pure_bstar
