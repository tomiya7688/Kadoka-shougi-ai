#include "kadoka/pure_best_first/core_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::pure_best_first {

namespace {

// Engine 名。Registry の family と一致させる。
constexpr const char* kEngineName = "pure_best_first_search";

// 探索で使う Core の局面と手の型の別名。
using CoreState = shogi::Position;
using CoreMove = shogi::Move;

/*
{
  "責務": { "check_config": "探索の初期設定の深さ上限が範囲内かを確かめる" },
  "処理": ["深さ上限が 1 以上 kMaxSearchDepth 以下かを確かめる"],
  "引数": { "config": "確かめる設定" },
  "戻り値": { "なし": "範囲外なら例外を投げる" },
  "エラー": { "std::invalid_argument": "深さ上限が範囲外" }
}
*/
void check_config(const PureBestFirstConfig& config) {
    if (config.max_depth < 1 || config.max_depth > kMaxSearchDepth)
        throw std::invalid_argument("pure best first max_depth must be within 1..kMaxSearchDepth");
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
  "責務": { "RepetitionStats": "千日手判定の呼び出し回数（履歴全体での判定と、差分判定で省いた回数）を数える" },
  "フィールド": {
    "full_checks": "履歴全体で adjudicate_repetition を呼んだ回数",
    "skipped": "同一局面が4回未満と分かり、履歴全体の判定を省いた回数"
  }
}
*/
struct RepetitionStats {
    std::uint64_t full_checks = 0;
    std::uint64_t skipped = 0;
};

/*
{
  "責務": { "repetition_state_hash": "千日手の同一性（盤面・両者の持ち駒・手番。手数は無視）の64bit hashを求める" },
  "処理": ["盤面の各マスの駒種と色、持ち駒、手番をFNV-1aで畳み込む"],
  "引数": { "position": "局面" },
  "戻り値": { "hash": "同一性が等しい局面で必ず等しくなる値（衝突は判定を省かないだけで安全）" },
  "副作用": "なし"
}
*/
std::uint64_t repetition_state_hash(const CoreState& position) {
    std::uint64_t hash = 1469598103934665603ULL;
    const auto mix = [&hash](std::uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ULL;
    };
    for (const shogi::Piece& piece : position.board()) {
        mix(static_cast<std::uint64_t>(piece.type));
        // 空きマスの色は同一性に含めない（Core の同一性判定と同じ）
        mix(piece.empty() ? 2U : static_cast<std::uint64_t>(piece.color));
    }
    for (const std::uint8_t count : position.hands().black)
        mix(count);
    for (const std::uint8_t count : position.hands().white)
        mix(count + 256U);
    mix(static_cast<std::uint64_t>(position.side_to_move()));
    return hash;
}

/*
{
  "責務": { "make_core_callbacks": "Core の局面に対する探索の関数（合法手・遷移・終局・評価）を作る" },
  "処理": [
    "合法手は Core の合法手生成、遷移は after_move を使う",
    "終局は履歴（探索対象より前の履歴と探索経路）を合わせて判定する",
    "差分判定の時は、履歴の同一性hashの出現回数を前もって数え、経路末尾の局面が4回未満しか現れない子では履歴全体の千日手判定を省く",
    "評価は固定の駒価値（MaterialEvaluator）を手番側の視点で返す"
  ],
  "引数": {
    "history": "探索要求の履歴（末尾が根の局面）",
    "incremental": "千日手判定を差分判定にするか",
    "stats": "千日手判定の呼び出し回数の集計先"
  },
  "戻り値": { "callbacks": "探索に渡す関数の組" },
  "副作用": { "stats": "判定の呼び出し回数を加算する" }
}
*/
Callbacks<CoreState, CoreMove> make_core_callbacks(std::span<const CoreState> history, bool incremental,
                                                   const std::shared_ptr<RepetitionStats>& stats) {
    std::vector<CoreState> prior(history.begin(), history.end());
    std::unordered_map<std::uint64_t, std::uint32_t> prior_counts;
    if (incremental) {
        for (const CoreState& position : prior)
            prior_counts[repetition_state_hash(position)] += 1;
    }
    Callbacks<CoreState, CoreMove> callbacks;
    callbacks.legal_moves = [](const CoreState& position) { return shogi::generate_legal_moves(position); };
    callbacks.apply = [](const CoreState& position, const CoreMove& move) { return position.after_move(move); };
    callbacks.terminal = [prior, prior_counts, incremental,
                          stats](const std::vector<CoreState>& path) -> std::optional<TerminalResult> {
        const shogi::Color mover = path.back().side_to_move();
        if (incremental) {
            // 詰み・合法手なしは履歴に依存しないので先に判定する
            const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(path.back());
            if (terminal.status != shogi::TerminalPositionStatus::Ongoing && terminal.loser.has_value())
                return *terminal.loser == mover ? TerminalResult::Loss : TerminalResult::Win;
            // 末尾局面の出現回数（履歴 + 経路。経路の先頭は履歴末尾と同じなので除く）が4回未満なら千日手ではない
            const std::uint64_t latest = repetition_state_hash(path.back());
            std::uint32_t count = 0;
            const auto found = prior_counts.find(latest);
            if (found != prior_counts.end())
                count = found->second;
            for (std::size_t index = 1; index < path.size(); ++index) {
                if (repetition_state_hash(path[index]) == latest)
                    count += 1;
            }
            if (count < 4) {
                stats->skipped += 1;
                return std::nullopt;
            }
        }
        stats->full_checks += 1;
        // 経路の先頭は根で、履歴の末尾と同じ局面なので、履歴に続きの局面だけを足す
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
    case StopReason::Exhausted:
        return "exhausted";
    case StopReason::DepthLimit:
        return "depth_limit";
    case StopReason::NodeBudget:
        return "node_budget";
    case StopReason::Deadline:
        return "deadline";
    case StopReason::Cancelled:
        return "cancelled";
    }
    return "unknown";
}

/*
{
  "責務": { "search_config_values": "参加者を識別する探索設定を、固定の名前と値の組にする" },
  "処理": ["評価器・深さ上限・展開上限・千日手の判定方式・seed を並べる"],
  "引数": { "config": "探索の初期設定" },
  "戻り値": { "values": "設定 hash の入力" },
  "副作用": "なし"
}
*/
std::map<std::string, std::string> search_config_values(const PureBestFirstConfig& config) {
    return {
        {"evaluator", "material"},
        {"max_depth", std::to_string(config.max_depth)},
        {"expansion_budget", std::to_string(config.expansion_budget)},
        {"repetition", config.incremental_repetition ? "incremental" : "full"},
        {"seed", "none"},
    };
}

} // namespace

PureBestFirstSearchEngine::PureBestFirstSearchEngine(PureBestFirstConfig config) : config_(config) {
    check_config(config_);
}

std::string PureBestFirstSearchEngine::name() const {
    return kEngineName;
}

shogi::SearchResult PureBestFirstSearchEngine::search(const shogi::Position& position,
                                                      const shogi::SearchLimits& limits) {
    const std::span<const shogi::Position> single(&position, 1);
    const shogi::SearchRequest request{position, limits, shogi::SearchHistoryView{single}};
    return search(request);
}

shogi::SearchResult PureBestFirstSearchEngine::search(const shogi::SearchRequest& request) {
    const std::span<const shogi::Position> history = request.history.positions;
    if (history.empty())
        throw std::invalid_argument("search request history must not be empty");
    if (!shogi::detail::same_position(history.back(), request.position))
        throw std::invalid_argument("search request history must end at the searched position");
    if (request.limits.depth_limit.has_value() && *request.limits.depth_limit == 0)
        throw std::invalid_argument("depth_limit must be at least 1");

    // 制限を探索の上限へ変換する。深さは設定と制限の小さい方を使い、展開回数は制限を優先する
    // 深さ制限は unsigned のまま設定値と比べてから int へ変換する（2^31 以上の値で負になるのを防ぐ）
    Options options;
    options.max_depth = config_.max_depth;
    if (request.limits.depth_limit.has_value())
        options.max_depth = static_cast<int>(std::min(static_cast<unsigned long long>(*request.limits.depth_limit),
                                                      static_cast<unsigned long long>(options.max_depth)));
    options.expansion_budget =
        request.limits.node_limit.has_value() ? *request.limits.node_limit : config_.expansion_budget;
    if (request.limits.time_limit.has_value())
        options.time_limit = request.limits.time_limit;

    const auto stats = std::make_shared<RepetitionStats>();
    const auto callbacks = make_core_callbacks(history, config_.incremental_repetition, stats);
    const auto outcome = BestFirstSearch<CoreState, CoreMove>::search(request.position, callbacks, options);

    shogi::SearchResult result;
    result.best_move = outcome.best_move.value_or(CoreMove{});
    result.score_cp = to_score_cp(outcome.value);
    result.nodes = outcome.expansions;
    // 共通契約の depth は読み終えた深さ（αβ の depth_reached と同じ意味）。設定上限などは info で区別する
    result.depth = static_cast<unsigned>(outcome.completed_depth);
    result.info = "pure_best_first_search max_depth=" + std::to_string(options.max_depth) +
                  " expansion_budget=" + std::to_string(options.expansion_budget) +
                  " completed_depth=" + std::to_string(outcome.completed_depth) +
                  " expanded_depth=" + std::to_string(outcome.expanded_depth) +
                  " generated_depth=" + std::to_string(outcome.generated_depth) +
                  " expansions=" + std::to_string(outcome.expansions) +
                  " nodes_created=" + std::to_string(outcome.nodes_created) +
                  " evaluated_nodes=" + std::to_string(outcome.evaluated_nodes) +
                  " elapsed_us=" + std::to_string(outcome.elapsed.count()) + " time_limit_ms=" +
                  (options.time_limit.has_value() ? std::to_string(options.time_limit->count()) : "none") +
                  " stop=" + stop_reason_name(outcome.stop) +
                  " repetition=" + (config_.incremental_repetition ? "incremental" : "full") +
                  " search_config_hash=" + best::compute_config_hash(search_config_values(config_)) +
                  " repetition_full_checks=" + std::to_string(stats->full_checks) +
                  " repetition_skipped=" + std::to_string(stats->skipped) + " seed=none(no randomness)";
    return result;
}

bool PureBestFirstSearchEngine::history_aware() const {
    return true;
}

best::Participant make_registry_participant(const PureBestFirstConfig& config) {
    check_config(config);
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = kEngineName;
    participant.layer = best::LayerType::raw;
    participant.model_id = "none";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(search_config_values(config));
    participant.orchestrator_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"orchestrator", "none"},
    });
    participant.time_control_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"time_control", "expansion_budget_only"},
    });
    participant.id = best::participant_id(participant);
    const auto errors = best::validate_participant(participant);
    if (!errors.empty())
        throw std::invalid_argument("pure best first participant is invalid: " + errors.front());
    return participant;
}

} // namespace kadoka::pure_best_first
