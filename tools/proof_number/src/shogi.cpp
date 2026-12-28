#include "kadoka/proof_number/shogi.hpp"

#include "kadoka/impasse.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>

namespace kadoka::proof_number {
namespace {

/* {"責務": "is_declared: 状態の末尾が入玉宣言かを返す", "引数": {"state": "履歴"}, "戻り値": {"declared": "宣言済みならtrue"}} */
bool is_declared(const std::string& state) {
    return state.ends_with(";win");
}

/* {"責務": "last_position: 末尾の局面だけを読む", "引数": {"state": "宣言していない履歴"}, "戻り値": {"position": "現在局面"}} */
shogi::Position last_position(const std::string& state) {
    const std::size_t separator = state.rfind(';');
    return shogi::Position::from_sfen(separator == std::string::npos ? std::string_view(state)
                                                                     : std::string_view(state).substr(separator + 1));
}

/* {"責務": "parse_history: 状態を局面列にする", "引数": {"state": "履歴"}, "戻り値": {"history": "局面列"}} */
std::vector<shogi::Position> parse_history(const std::string& state) {
    std::vector<shogi::Position> history;
    std::size_t begin = 0;
    while (begin <= state.size()) {
        const std::size_t end = std::min(state.find(';', begin), state.size());
        history.push_back(shogi::Position::from_sfen(std::string_view(state).substr(begin, end - begin)));
        begin = end + 1;
    }
    return history;
}

/* {"責務": "winner: 手番の色を結果にする", "引数": {"color": "勝者"}, "戻り値": {"outcome": "勝敗"}} */
Outcome winner(const shogi::Color color) {
    return color == shogi::Color::Black ? Outcome::FirstWins : Outcome::SecondWins;
}

} // namespace

/* {"責務": "rule_version: 版を返す", "引数": {}, "戻り値": {"version": "版"}} */
std::string ShogiProofGame::rule_version() const {
    return "kadoka.shogi.v1";
}

/* {"責務": "side_to_move: 手番を返す", "引数": {"state": "履歴"}, "戻り値": {"side": "手番"}} */
Side ShogiProofGame::side_to_move(const std::string& state) const {
    // 宣言後は相手の手番とする
    const bool declared = is_declared(state);
    const shogi::Position position = last_position(declared ? state.substr(0, state.size() - 4) : state);
    const bool black = (position.side_to_move() == shogi::Color::Black) != declared;
    return black ? Side::First : Side::Second;
}

/* {"責務": "legal_moves: 合法手を返す", "引数": {"state": "履歴"}, "戻り値": {"moves": "手"}} */
std::vector<std::string> ShogiProofGame::legal_moves(const std::string& state) const {
    std::vector<std::string> moves;
    if (terminal(state))
        return moves;
    const shogi::Position position = last_position(state);
    for (const shogi::Move& move : shogi::generate_legal_moves(position))
        moves.push_back(shogi::move_to_usi(move));
    const auto declaration = shogi::adjudicate_entering_king_declaration(position, position.side_to_move());
    if (declaration.verdict != shogi::EnteringKingDeclarationVerdict::Loss)
        moves.emplace_back("win");
    return moves;
}

/* {"責務": "apply: 履歴を伸ばす", "引数": {"state": "履歴", "move": "手"}, "戻り値": {"next": "状態"}, "エラー": {"std::invalid_argument": "合法でない手"}} */
std::string ShogiProofGame::apply(const std::string& state, const std::string& move) const {
    if (move == "win")
        return state + ";win";
    const shogi::Position position = last_position(state);
    const auto parsed = shogi::move_from_usi(position, move);
    if (!parsed)
        throw std::invalid_argument("合法でない手です: " + move);
    return state + ";" + position.after_move(*parsed).to_sfen();
}

/* {"責務": "terminal: 終局を裁定する", "引数": {"state": "履歴"}, "戻り値": {"outcome": "結果または対局中"}} */
std::optional<Outcome> ShogiProofGame::terminal(const std::string& state) const {
    if (is_declared(state)) {
        const shogi::Position position = last_position(state.substr(0, state.size() - 4));
        const auto declaration = shogi::adjudicate_entering_king_declaration(position, position.side_to_move());
        if (declaration.verdict == shogi::EnteringKingDeclarationVerdict::Replay)
            return Outcome::Draw;
        return winner(position.side_to_move());
    }
    const std::vector<shogi::Position> history = parse_history(state);
    switch (shogi::adjudicate_repetition(history).status) {
    case shogi::RepetitionStatus::Draw:
        return Outcome::Draw;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        return Outcome::SecondWins;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        return Outcome::FirstWins;
    case shogi::RepetitionStatus::None:
        break;
    }
    const auto position_result = shogi::adjudicate_terminal_position(history.back());
    if (position_result.winner)
        return winner(*position_result.winner);
    if (shogi::adjudicate_500_move_impasse(history) == shogi::Move500ImpasseStatus::Replay)
        return Outcome::Draw;
    return std::nullopt;
}

/* {"責務": "shogi_state: 局面列を状態にする", "引数": {"history": "局面列"}, "戻り値": {"state": "状態"}, "エラー": {"std::invalid_argument": "空の履歴"}} */
std::string shogi_state(const std::span<const shogi::Position> history) {
    if (history.empty())
        throw std::invalid_argument("履歴が空です");
    std::string state;
    for (const shogi::Position& position : history)
        state += (state.empty() ? "" : ";") + position.to_sfen();
    return state;
}

/* {"責務": "ElementalMathEngine: 設定を保持する", "引数": {"config": "設定"}, "戻り値": {}} */
ElementalMathEngine::ElementalMathEngine(SearchConfig config) : config_(std::move(config)) {}

/* {"責務": "default_config: 初期設定を返す", "引数": {}, "戻り値": {"config": "設定"}} */
SearchConfig ElementalMathEngine::default_config() {
    SearchConfig config;
    config.variant = Variant::PnBudget;
    config.simulations = 2'000; // #436 仮の値
    config.rollout_limit = 64;  // #436 仮の値
    return config;
}

/* {"責務": "name: 名前を返す", "引数": {}, "戻り値": {"name": "名前"}} */
std::string ElementalMathEngine::name() const {
    return "elemental_math";
}

/* {"責務": "history_aware: 履歴を使う", "引数": {}, "戻り値": {"aware": "true"}} */
bool ElementalMathEngine::history_aware() const {
    return true;
}

/* {"責務": "search: 局面だけで探索する", "引数": {"position": "局面", "limits": "制限"}, "戻り値": {"result": "結果"}} */
shogi::SearchResult ElementalMathEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::vector<shogi::Position> history{position};
    return search(shogi::SearchRequest{position, limits, {history}});
}

/* {"責務": "search: 履歴付きで探索する", "引数": {"request": "探索要求"}, "戻り値": {"result": "結果"}, "エラー": {"std::invalid_argument": "履歴の不一致"}} */
shogi::SearchResult ElementalMathEngine::search(const shogi::SearchRequest& request) {
    if (request.history.positions.empty() ||
        !shogi::detail::same_position(request.history.positions.back(), request.position))
        throw std::invalid_argument("search request history must end at the searched position");
    const ShogiProofGame game;
    const std::string root = shogi_state(request.history.positions);
    SearchConfig config = config_;
    if (request.limits.node_limit)
        config.max_nodes = std::max<std::size_t>(1, static_cast<std::size_t>(*request.limits.node_limit));
    if (request.limits.time_limit)
        config.time_limit = request.limits.time_limit;
    // 深さ制限は推定のrolloutにだけ使い、命題の期限にはしない
    if (request.limits.depth_limit)
        config.rollout_limit = *request.limits.depth_limit;
    const PropositionSpec spec{Predicate::ForcedWin, game.side_to_move(root), std::nullopt, game.rule_version(), root};
    const SearchReport report = proof_number::search(game, spec, config);
    shogi::SearchResult result;
    result.nodes = report.nodes;
    if (report.move.empty()) {
        result.action = shogi::EngineAction::Resign;
    } else if (report.move == "win") {
        result.action = shogi::EngineAction::DeclareEnteringKing;
    } else {
        result.best_move = shogi::move_from_usi(request.position, report.move).value();
    }
    const bool verified = report.certificate && verify_certificate(game, *report.certificate).has_value();
    const bool won = verified && report.status == ProofStatus::Proven;
    result.score_cp = won ? 30'000 : static_cast<std::int32_t>((report.value - 0.5) * 2'000.0); // #436 仮の換算
    static constexpr const char* kStops[] = {"solved",   "simulations", "node_limit",
                                             "deadline", "cancelled",   "no_legal_move"};
    result.info = std::string("proof=") +
                  (won        ? "proven"
                   : verified ? "disproven"
                              : "unknown") +
                  " stop=" + kStops[static_cast<int>(report.stop)] +
                  " simulations=" + std::to_string(report.simulations) +
                  " proof_simulations=" + std::to_string(report.proof_simulations);
    return result;
}

/* {"責務": "make_registry_participant: 参加者を作る", "引数": {"config": "設定"}, "戻り値": {"participant": "参加者"}} */
best::Participant make_registry_participant(const SearchConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "elemental_math";
    participant.layer = best::LayerType::raw;
    participant.model_id = "none";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"variant", std::to_string(static_cast<int>(config.variant))},
        {"simulations", std::to_string(config.simulations)},
        {"max_nodes", std::to_string(config.max_nodes)},
        {"exploration", std::to_string(config.exploration)},
        {"pn_weight", std::to_string(config.pn_weight)},
        {"proof_fraction", std::to_string(config.proof_fraction)},
        {"dynamic_budget", config.dynamic_budget ? "1" : "0"},
        {"rollout_limit", std::to_string(config.rollout_limit)},
        {"seed", std::to_string(config.seed)},
    });
    participant.orchestrator_config_hash =
        best::compute_config_hash(std::map<std::string, std::string>{{"orchestrator", "none"}});
    participant.time_control_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"time_limit_ms", config.time_limit ? std::to_string(config.time_limit->count()) : "none"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/* {"責務": "proof_safety_rule: 誤証明の安全指標を返す", "引数": {}, "戻り値": {"rule": "規則"}} */
best::SafetyMetricRule proof_safety_rule() {
    return {"false_proofs", best::MetricDirection::lower_is_better, 0.0};
}

/* {"責務": "champion_after_rollback: 取り消しを除いた公式モデルを返す", "引数": {"history": "履歴", "initial": "初期モデル", "revoked_versions": "取り消すid@version"}, "戻り値": {"champion": "公式モデル"}} */
best::ArtifactReference champion_after_rollback(const best::ChampionGateHistory& history,
                                                const best::ArtifactReference& initial,
                                                const std::set<std::string>& revoked_versions) {
    best::ArtifactReference champion = initial;
    for (const best::GateDecision& decision : history.entries()) {
        const best::ArtifactReference& candidate = decision.candidate.model;
        if (decision.decision == best::GateDecisionKind::promote &&
            !revoked_versions.contains(candidate.id + "@" + candidate.version))
            champion = candidate;
    }
    return champion;
}

} // namespace kadoka::proof_number
