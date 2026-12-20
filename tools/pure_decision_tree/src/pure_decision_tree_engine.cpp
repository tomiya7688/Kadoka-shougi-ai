#include "kadoka/decision_tree/pure_decision_tree_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/decision_tree/features.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::decision_tree {

namespace {

// 千日手の判定に必要な最小の履歴件数（同一局面 4 回出現には 13 局面が要る）
constexpr std::size_t kRepetitionMinHistory = 13;

// 終局で決まる値の大きさ（探索の詰み点と同じ値を使い、対照群と揃える）
constexpr std::int32_t kDecidedValue = static_cast<std::int32_t>(alpha_beta::kMateScore);

// 候補の 1 手先の評価で使う探索の深さ（木は 1 手先だけを評価する）
constexpr unsigned kEvaluatedDepth = 1;

/*
{
  "責務": { "elapsed_over": "探索の開始から時間上限を超えたかを調べる" },
  "引数": {
    "started": "探索の開始時刻",
    "limit": "時間上限（無ければ超えない）"
  },
  "戻り値": { "over": "上限を超えていれば true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point started,
                  const std::optional<std::chrono::milliseconds>& limit) {
    return limit && std::chrono::steady_clock::now() - started >= *limit;
}

/*
{
  "責務": { "decided_value": "後継局面が終局か千日手で決まるなら、根の手番側の値を返す" },
  "処理": [
    "Core の終端判定で勝敗が決まれば、勝者が根の手番側なら +kDecidedValue、敗者なら -kDecidedValue",
    "履歴が千日手の判定に足りるなら、後継を履歴に足して Core の千日手判定を使う",
    "連続王手の千日手は、反則側を敗者として同じ符号で返す。通常の千日手は 0"
  ],
  "引数": {
    "child": "根の手を指した後の局面",
    "mover": "根の手番側",
    "history": "根までの履歴（根の局面を含む）"
  },
  "戻り値": { "value": "決まった値（手番側の視点、cp 相当）。決まらなければ空" },
  "副作用": { "なし": "履歴は複製して使う" }
}
*/
std::optional<std::int32_t> decided_value(const Position& child, Color mover, std::span<const Position> history) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        if (terminal.loser) {
            return *terminal.loser == mover ? -kDecidedValue : kDecidedValue;
        }
        if (terminal.winner) {
            return *terminal.winner == mover ? kDecidedValue : -kDecidedValue;
        }
        return 0;
    }
    if (history.size() + 1 < kRepetitionMinHistory) {
        return std::nullopt;
    }
    std::vector<Position> path(history.begin(), history.end());
    path.push_back(child);
    const RepetitionResult repetition = adjudicate_repetition(path);
    switch (repetition.status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return mover == Color::Black ? -kDecidedValue : kDecidedValue;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return mover == Color::White ? -kDecidedValue : kDecidedValue;
    }
    return std::nullopt;
}

/*
{
  "責務": { "model_digest": "木の保存テキストから FNV-1a 64 bit の 16 進ダイジェストを作る" },
  "引数": { "model": "学習済みの木" },
  "戻り値": { "digest": "16 桁の 16 進文字列" },
  "補足": ["同じ木・同じ保存形式なら同じ値になる。Registry の設定 hash に使う"]
}
*/
std::string model_digest(const DecisionTree& model) {
    constexpr std::uint64_t kOffset = 14695981039346656037ULL;
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    std::uint64_t hash = kOffset;
    for (unsigned char byte : model.serialize()) {
        hash ^= byte;
        hash *= kPrime;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string digest(16, '0');
    for (int i = 15; i >= 0; --i) {
        digest[static_cast<std::size_t>(i)] = kHex[hash & 0xFU];
        hash >>= 4U;
    }
    return digest;
}

} // namespace

/*
{
  "責務": { "PureDecisionTreeEngine": "学習済みの木と設定を受けて Engine を作る" },
  "引数": {
    "model": "学習済みの木",
    "config": "予算・乱数・換算の設定"
  },
  "副作用": { "なし": "木は複製して保持する" },
  "エラー": { "std::invalid_argument": "木が空、特徴数が違う、または score_scale_cp が 0 以下" }
}
*/
PureDecisionTreeEngine::PureDecisionTreeEngine(DecisionTree model, PureDecisionTreeConfig config)
    : model_(std::move(model)), config_(config) {
    if (model_.node_count() == 0) {
        throw std::invalid_argument("pure_decision_tree needs a trained model");
    }
    if (model_.feature_count() != kFeatureCount) {
        throw std::invalid_argument("pure_decision_tree model feature count differs from the schema");
    }
    if (config_.score_scale_cp <= 0) {
        throw std::invalid_argument("pure_decision_tree score_scale_cp must be positive");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_decision_tree" }
}
*/
std::string PureDecisionTreeEngine::name() const {
    return kPureDecisionTreeId;
}

/*
{
  "責務": { "search": "固定の木で後継を評価し、最善の合法手を返す（履歴なし）" },
  "処理": ["局面 1 つだけを履歴として search_with_history に渡す"],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult PureDecisionTreeEngine::search(const Position& position, const SearchLimits& limits) {
    return search_with_history(position, limits, std::span<const Position>(&position, 1));
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool PureDecisionTreeEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する" },
  "処理": ["履歴の末尾が局面と一致するか確かめ、一致すれば search_with_history に渡す"],
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult PureDecisionTreeEngine::search(const SearchRequest& request) {
    const std::span<const Position> history = request.history.positions;
    if (history.empty() || !detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("pure_decision_tree history must end at the searched position");
    }
    return search_with_history(request.position, request.limits, history);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる" }
}
*/
void PureDecisionTreeEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void PureDecisionTreeEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool PureDecisionTreeEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "search_with_history": "履歴を受け取る探索本体。根手を木の予測で比べ、最善の合法手を返す" },
  "処理": [
    "根の終端と合法手を確かめ、先頭の合法手を fallback として確保する",
    "候補の順を seed で決め、各後継について終局・千日手を先に判定する",
    "決まらない後継は木の予測 y を -y（根の手番側の視点）にして cp へ写す",
    "各後継の評価の前に中断・時間・node の上限を確かめ、上限で止まれば評価を終えた手の最善を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限",
    "history": "局面履歴。末尾は position と一致する"
  },
  "戻り値": { "result": "best_move は合法手。nodes は評価した後継数。score_cp は手番側の評価値" },
  "副作用": { "状態": "なし。探索器の内部状態は残さない" },
  "補足": ["評価が 1 つも終わらない時は先頭の合法手を返す（合法 fallback）"]
}
*/
SearchResult PureDecisionTreeEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                         std::span<const Position> history) {
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();

    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_decision_tree stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_decision_tree stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    result.depth = kEvaluatedDepth;

    // node_limit が無ければ既定の評価数を上限にし、探索を必ず終わらせる
    const std::uint64_t node_budget = limits.node_limit.value_or(config_.default_node_limit);
    const Color mover = position.side_to_move();

    // 候補の評価順を seed で決める。同点は先に評価した手が残る
    std::vector<std::size_t> order(moves.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::mt19937_64 rng(config_.seed);
    std::shuffle(order.begin(), order.end(), rng);

    std::uint64_t nodes = 0;
    std::optional<std::size_t> best_index;
    std::int32_t best_value = 0;
    std::string stop = "all_moves";
    for (std::size_t slot = 0; slot < order.size(); ++slot) {
        if (cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        if (nodes >= node_budget) {
            stop = "node_limit";
            break;
        }
        const std::size_t index = order[slot];
        const Position child = position.after_move(moves[index]);
        std::int32_t value = 0;
        if (const std::optional<std::int32_t> decided = decided_value(child, mover, history)) {
            value = *decided;
        } else {
            // 木の予測は後継の手番側の視点なので、符号を反転して根の手番側の値にする
            const std::array<double, kFeatureCount> features = extract_features(child);
            const double prediction = model_.predict(features);
            value = static_cast<std::int32_t>(std::llround(-prediction * config_.score_scale_cp));
        }
        ++nodes;
        if (!best_index || value > best_value) {
            best_index = index;
            best_value = value;
        }
    }

    result.nodes = nodes;
    if (best_index) {
        result.best_move = moves[*best_index];
        result.score_cp = best_value;
    } else {
        // 評価が 1 つも終わらなかった時は合法手の先頭を返す（合法 fallback）
        result.score_cp = 0;
    }
    result.info = "pure_decision_tree stop=" + stop + " legal=" + std::to_string(moves.size()) +
                  " evaluated=" + std::to_string(nodes);
    return result;
}

/*
{
  "責務": { "make_pure_decision_tree_participant": "学習済みの木と設定から Registry の競技個体を作る" },
  "処理": [
    "family・model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "木のダイジェストと特徴 schema・設定を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": {
    "model": "学習済みの木",
    "config": "個体の予算・乱数・換算・学習設定"
  },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" }
}
*/
best::Participant make_pure_decision_tree_participant(const DecisionTree& model, const PureDecisionTreeConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = kPureDecisionTreeId;
    participant.layer = best::LayerType::raw;
    participant.model_id = kPureDecisionTreeId;
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"feature_schema", std::string(kFeatureSchema)},
        {"model_digest", model_digest(model)},
        {"max_depth", std::to_string(config.max_depth)},
        {"min_samples_leaf", std::to_string(config.min_samples_leaf)},
        {"seed", std::to_string(config.seed)},
        {"default_node_limit", std::to_string(config.default_node_limit)},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"repetition", "core_adjudicate_repetition"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_pure_decision_tree_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "model": "学習済みの木",
    "config": "個体の設定"
  },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_pure_decision_tree_participant(best::ParticipantRegistry& registry,
                                                          const DecisionTree& model,
                                                          const PureDecisionTreeConfig& config) {
    best::Participant participant = make_pure_decision_tree_participant(model, config);
    registry.register_participant(participant);
    return participant;
}

} // namespace kadoka::shogi::decision_tree
