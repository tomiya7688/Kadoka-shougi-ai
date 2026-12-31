#include "kadoka/court/core_adapter.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::court {
namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

/* 駒の価値。PieceType の順（#333 初期値） */
constexpr std::array<int, 15> kValues{0, 100, 300, 400, 500, 600,  800, 1000,
                                      0, 600, 600, 600, 600, 1000, 1200}; /* #333 初期値 */
/* 駒取りだけを読み足す深さの上限（#333 初期値） */
constexpr int kQuiescencePlies = 4;

/*
{
  "責務": { "material": "指定側から見た盤上と持ち駒の駒得を返す" },
  "引数": { "position": "局面", "side": "基準の側" },
  "戻り値": { "balance": "駒得" }
}
*/
int material(const Position& position, const Color side) {
    int balance = 0;
    for (const auto& piece : position.board()) {
        if (!piece.empty())
            balance += (piece.color == side ? 1 : -1) * kValues[static_cast<std::size_t>(piece.type)];
    }
    const Color other = kadoka::shogi::opposite(side);
    for (std::size_t i = 0; i < 7; ++i) {
        const auto type = static_cast<kadoka::shogi::PieceType>(i + 1);
        balance += (position.hand_count(side, type) - position.hand_count(other, type)) * kValues[i + 1];
    }
    return balance;
}

/*
{
  "責務": { "quiescence": "手番側が駒取りを続けるか止めるかを読んだ駒得を返す" },
  "引数": { "position": "局面", "depth": "残りの深さ", "alpha": "下限", "beta": "上限" },
  "戻り値": { "balance": "手番側から見た駒得" }
}
*/
int quiescence(const Position& position, const int depth, int alpha, const int beta) {
    const int stand = material(position, position.side_to_move());
    alpha = std::max(alpha, stand);
    if (depth == 0 || alpha >= beta)
        return alpha;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        if (position.at(move.to).empty())
            continue;
        alpha = std::max(alpha, -quiescence(position.after_move(move), depth - 1, -beta, -alpha));
        if (alpha >= beta)
            break;
    }
    return alpha;
}

/*
{
  "責務": { "settled": "手番側から見た、駒取りを解決した後の駒得を返す" },
  "引数": { "position": "局面" },
  "戻り値": { "balance": "駒得" }
}
*/
int settled(const Position& position) {
    return quiescence(position, kQuiescencePlies, -1000000, 1000000);
}

/*
{
  "責務": { "mates_with": "王手の初手から指定手数以内に受けが無いかを全応手で調べる" },
  "引数": { "position": "攻め方の手番の局面", "move": "攻め方の手", "plies": "詰みまでの手数の上限" },
  "戻り値": { "mate": "強制詰みなら true" },
  "補足": ["攻め方は王手だけを読む。千日手は考慮しない"]
}
*/
bool mates_with(const Position& position, const Move& move, const unsigned plies) {
    const Position after = position.after_move(move);
    if (!kadoka::shogi::is_in_check(after, after.side_to_move()))
        return false;
    const auto defenses = kadoka::shogi::generate_legal_moves(after);
    if (defenses.empty())
        return true;
    if (plies < 3)
        return false;
    return std::all_of(defenses.begin(), defenses.end(), [&](const Move& defense) {
        const Position next = after.after_move(defense);
        const auto attacks = kadoka::shogi::generate_legal_moves(next);
        return std::any_of(attacks.begin(), attacks.end(),
                           [&](const Move& attack) { return mates_with(next, attack, plies - 2); });
    });
}

/*
{
  "責務": { "has_mate": "手番側に指定手数以内の詰みがあるかを返す" },
  "引数": { "position": "局面", "plies": "手数の上限" },
  "戻り値": { "mate": "あれば true" }
}
*/
bool has_mate(const Position& position, const unsigned plies) {
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    return std::any_of(moves.begin(), moves.end(), [&](const Move& move) { return mates_with(position, move, plies); });
}

/*
{
  "責務": { "legal_move": "USI表記が合法手なら Move を返す" },
  "引数": { "position": "局面", "usi": "表記" },
  "戻り値": { "move": "合法手。非合法なら空" }
}
*/
std::optional<Move> legal_move(const Position& position, const std::string_view usi) {
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        if (kadoka::shogi::move_to_usi(move) == usi)
            return move;
    }
    return std::nullopt;
}

/*
{
  "責務": { "loses_after": "相手の応手の後、受け側が駒損を避けられないかを返す" },
  "引数": { "before": "候補手の前の局面", "replied": "相手の応手後の局面", "loss": "駒損の閾値" },
  "戻り値": { "lost": "駒取りを解決しても閾値以上の損なら true" }
}
*/
bool loses_after(const Position& before, const Position& replied, const int loss) {
    return material(before, before.side_to_move()) - settled(replied) >= loss;
}

/*
{
  "責務": { "core_identity": "Core の役割の identity を作る" },
  "引数": { "role": "役割", "id": "識別子" },
  "戻り値": { "identity": "identity" }
}
*/
RoleIdentity core_identity(const Role role, const std::string& id) {
    return RoleIdentity{role, id, "v1", "none", false, false};
}

/*
{
  "責務": { "CoreWorker": "駒取り解決後の駒得が大きい順に合法手を提案する" }
}
*/
class CoreWorker final : public WorkerRole {
  public:
    /*
    {
      "責務": { "identity": "identity を返す" },
      "戻り値": { "identity": "identity" }
    }
    */
    [[nodiscard]] RoleIdentity identity() const override {
        return core_identity(Role::worker, "core_material_worker");
    }

    /*
    {
      "責務": { "propose": "差し戻されていない最善の手を返す。同点は生成順" },
      "引数": { "position_key": "SFEN", "attempt": "番号", "rejected": "除外する手" },
      "戻り値": { "candidate": "候補" },
      "エラー": { "std::logic_error": "提案できる手が無い" }
    }
    */
    [[nodiscard]] Candidate propose(const std::string& position_key, std::size_t,
                                    const std::vector<std::string>& rejected) const override {
        const Position position = Position::from_sfen(position_key);
        std::vector<std::pair<int, std::string>> ranked;
        for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
            const std::string usi = kadoka::shogi::move_to_usi(move);
            if (std::find(rejected.begin(), rejected.end(), usi) == rejected.end())
                ranked.emplace_back(-settled(position.after_move(move)), usi);
        }
        if (ranked.empty())
            throw std::logic_error("worker has no move left");
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        return Candidate{ranked.front().second, 0.5, {}}; /* #333 仮の確信度（学習型 Worker は持たない） */
    }
};

/*
{
  "責務": { "CoreExplainer": "詰まされないことと駒損が無いことを主張する" }
}
*/
class CoreExplainer final : public ExplainerRole {
  public:
    /*
    {
      "責務": { "identity": "identity を返す" },
      "戻り値": { "identity": "identity" }
    }
    */
    [[nodiscard]] RoleIdentity identity() const override {
        return core_identity(Role::explainer, "core_certificate_explainer");
    }

    /*
    {
      "責務": { "explain": "2件の戦術的な主張を返す。真偽は検証器が判定する" },
      "引数": { "position_key": "SFEN", "candidate": "候補", "revision": "番号" },
      "戻り値": { "explanation": "戦術証明" }
    }
    */
    [[nodiscard]] Explanation explain(const std::string&, const Candidate& candidate, std::size_t) const override {
        return Explanation{ExplanationRepresentation::tactical_certificate,
                           true,
                           {Claim{"legal", "合法な手です", "pv:" + candidate.move},
                            Claim{"no_mate", "直後に詰まされません", "no_mate:" + candidate.move}}};
    }
};

/*
{
  "責務": { "CoreCritic": "相手の応手を反証線として提出する" }
}
*/
class CoreCritic final : public CriticRole {
  public:
    /*
    {
      "責務": { "CoreCritic": "読む詰み手数と駒損の閾値を受け取る" },
      "引数": { "config": "設定", "id": "識別子" }
    }
    */
    CoreCritic(const CoreCourtConfig& config, std::string id) : config_(config), id_(std::move(id)) {}

    /*
    {
      "責務": { "identity": "identity を返す" },
      "戻り値": { "identity": "identity" }
    }
    */
    [[nodiscard]] RoleIdentity identity() const override {
        return core_identity(Role::critic, id_);
    }

    /*
    {
      "責務": { "cross_examine": "詰みの初手か駒損になる応手を1件だけ出す（最小の反例）" },
      "引数": { "position_key": "SFEN", "candidate": "候補", "explanation": "説明" },
      "戻り値": { "objections": "反例。無ければ空" }
    }
    */
    [[nodiscard]] std::vector<Objection> cross_examine(const std::string& position_key, const Candidate& candidate,
                                                       const Explanation&) const override {
        const Position before = Position::from_sfen(position_key);
        const auto move = legal_move(before, candidate.move);
        if (!move)
            return {};
        const Position after = before.after_move(*move);
        for (const auto& reply : kadoka::shogi::generate_legal_moves(after)) {
            const bool mate = mates_with(after, reply, config_.mate_plies);
            if (mate || loses_after(before, after.after_move(reply), config_.material_loss_cp))
                return {Objection{"o1", ObjectionKind::tactical_refutation, "", kadoka::shogi::move_to_usi(reply)}};
        }
        return {};
    }

  private:
    CoreCourtConfig config_;
    std::string id_;
};

} /* namespace */

/*
{
  "責務": { "CoreClaimVerifier::verify": "証拠の形式ごとに盤面で判定する" },
  "引数": { "position_key": "SFEN", "claim": "主張" },
  "戻り値": { "status": "判定" }
}
*/
ClaimStatus CoreClaimVerifier::verify(const std::string& position_key, const Claim& claim) const {
    const auto colon = claim.evidence_ref.find(':');
    if (colon == std::string::npos)
        return ClaimStatus::unverifiable;
    const std::string kind = claim.evidence_ref.substr(0, colon);
    if (kind != "pv" && kind != "no_mate" && kind != "material")
        return ClaimStatus::unverifiable;
    const Position before = Position::from_sfen(position_key);
    Position position = before;
    std::istringstream moves(claim.evidence_ref.substr(colon + 1));
    std::size_t count = 0;
    for (std::string usi; std::getline(moves, usi, ',');) {
        const auto move = legal_move(position, usi);
        if (!move)
            return ClaimStatus::refuted;
        position = position.after_move(*move);
        ++count;
    }
    if (count == 0)
        return ClaimStatus::refuted;
    if (kind == "pv")
        return ClaimStatus::verified;
    if (count != 1)
        return ClaimStatus::unverifiable;
    const bool holds = kind == "no_mate"
                           ? !has_mate(position, config_.mate_plies)
                           : material(before, before.side_to_move()) + settled(position) < config_.material_loss_cp;
    return holds ? ClaimStatus::verified : ClaimStatus::refuted;
}

/*
{
  "責務": { "CoreRefutationVerifier::replay": "手順の合法性を確かめ、相手の初手を全応手で検証する" },
  "引数": { "position_key": "SFEN", "candidate": "候補", "objection": "異議" },
  "戻り値": { "status": "判定" }
}
*/
RefutationStatus CoreRefutationVerifier::replay(const std::string& position_key, const Candidate& candidate,
                                                const Objection& objection) const {
    const Position before = Position::from_sfen(position_key);
    const auto first = legal_move(before, candidate.move);
    if (!first)
        return RefutationStatus::invalid;
    const Position after = before.after_move(*first);
    Position position = after;
    std::optional<Move> reply;
    std::istringstream moves(objection.refutation_line);
    for (std::string usi; moves >> usi;) {
        const auto move = legal_move(position, usi);
        if (!move)
            return RefutationStatus::invalid;
        if (!reply)
            reply = move;
        position = position.after_move(*move);
    }
    if (!reply)
        return RefutationStatus::invalid;
    if (mates_with(after, *reply, config_.mate_plies) ||
        loses_after(before, after.after_move(*reply), config_.material_loss_cp))
        return RefutationStatus::proven;
    return RefutationStatus::unproven;
}

/*
{
  "責務": { "CourtEngine::search": "Core の役割を組んで審理する" },
  "引数": { "position": "局面", "limits": "制限" },
  "戻り値": { "result": "着手" }
}
*/
kadoka::shogi::SearchResult CourtEngine::search(const Position& position, const kadoka::shogi::SearchLimits& limits) {
    kadoka::shogi::SearchResult result;
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    if (legal.empty()) {
        result.action = kadoka::shogi::EngineAction::Resign;
        return result;
    }
    const CoreWorker worker;
    const CoreExplainer explainer;
    const CoreCritic critic(config_, "core_tactical_critic");
    CoreCourtConfig deeper = config_;
    deeper.mate_plies += 2;
    const CoreCritic appeal(deeper, "core_appeal_critic");
    const CoreClaimVerifier claims(config_);
    /* 再生器は上訴の深さで読む。全応手を読む証明なので、深くしても誤って成立しない */
    const CoreRefutationVerifier replay(deeper);

    CourtRequest request;
    request.position_key = position.to_sfen();
    request.worker = &worker;
    request.explainer = &explainer;
    request.critic = &critic;
    request.appeal_critic = &appeal;
    request.claim_verifier = &claims;
    request.refutation_verifier = &replay;
    request.deadline_ms = limits.time_limit
                              ? static_cast<std::uint64_t>(std::max<std::int64_t>(0, limits.time_limit->count()))
                              : config_.default_deadline_ms;
    request.importance =
        kadoka::shogi::is_in_check(position, position.side_to_move()) ? 1.0 : config_.default_importance;
    request.legal_fallback_move = kadoka::shogi::move_to_usi(legal.front());
    /* 候補数が合法手数を超えないようにする */
    CourtSettings settings;
    settings.full_trial_max_attempts = std::min<std::size_t>(settings.full_trial_max_attempts, legal.size());
    CourtResult judged = Court(settings, CourtCosts{}).judge(request);

    const std::string usi = judged.move.empty() ? request.legal_fallback_move : judged.move;
    result.best_move = legal_move(position, usi).value_or(legal.front());
    result.info = std::string(to_string(judged.verdict));
    records_.push_back(std::move(judged.record));
    return result;
}

/*
{
  "責務": { "make_court_participant": "設定から個体を作る" },
  "引数": { "config": "設定" },
  "戻り値": { "participant": "個体" }
}
*/
kadoka::best::Participant make_court_participant(const CoreCourtConfig& config) {
    namespace best = kadoka::best;
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kCourtRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kCourtRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"mate_plies", std::to_string(config.mate_plies)},
        {"material_loss_cp", std::to_string(config.material_loss_cp)},
        {"default_deadline_ms", std::to_string(config.default_deadline_ms)},
        {"default_importance", std::to_string(config.default_importance)},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "court"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "logical_time"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "run_court_league": "登録と対局を行う" },
  "引数": { "entrants": "個体", "options": "計画", "limits": "上限", "opening": "開始局面" },
  "戻り値": { "games": "記録" }
}
*/
std::vector<CourtGame> run_court_league(const std::vector<CourtEntrant>& entrants,
                                        const kadoka::league::SchedulerOptions& options,
                                        const kadoka::shogi::runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2)
        throw std::invalid_argument("court league needs at least two entrants");
    kadoka::best::ParticipantRegistry registry;
    std::map<std::string, kadoka::shogi::Engine*> engines;
    for (const auto& entrant : entrants) {
        if (entrant.engine == nullptr)
            throw std::invalid_argument("court league entrant must have an engine");
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    std::vector<CourtGame> games;
    for (const auto& match : kadoka::league::create_schedule(registry, options)) {
        const auto played = kadoka::shogi::runtime::run_headless_match(*engines.at(match.black.value),
                                                                       *engines.at(match.white.value), opening, limits);
        games.push_back(CourtGame{match.black.value, match.white.value, played.outcome.result,
                                  played.accepted_moves.size(),
                                  played.black_illegal_outputs + played.white_illegal_outputs});
    }
    return games;
}

} /* namespace kadoka::court */
