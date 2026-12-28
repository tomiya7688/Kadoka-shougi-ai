/*
{
  "責務": "つめるやつの独立プレイヤー・観測境界・登録情報・メタデータを実装する",
  "依存": ["tools/tsumeru_yatsu/include/kadoka/tsumeru/tsumeru_player.hpp"]
}
*/

#include "kadoka/tsumeru/tsumeru_player.hpp"

#include "kadoka/ai_package/json_player_observation_parser.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace kadoka::tsumeru {

namespace {

/*
{
  "責務": { "steady_now_ms": "steady_clock の現在時刻をミリ秒で返す" },
  "戻り値": { "now": "単調増加のミリ秒" }
}
*/
std::int64_t steady_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

/*
{
  "責務": { "sorted_legal_moves": "Core の合法手を USI 文字列の辞書順に並べる" },
  "引数": { "position": "局面" },
  "戻り値": { "moves": "辞書順の合法手" }
}
*/
std::vector<shogi::Move> sorted_legal_moves(const shogi::Position& position) {
    auto moves = shogi::generate_legal_moves(position);
    std::sort(moves.begin(), moves.end(), [](const shogi::Move& lhs, const shogi::Move& rhs) {
        return shogi::move_to_usi(lhs) < shogi::move_to_usi(rhs);
    });
    return moves;
}

/*
{
  "責務": { "source_name": "着手の出どころを記録用の名前にする" },
  "引数": { "source": "出どころ" },
  "戻り値": { "name": "固定の名前" }
}
*/
const char* source_name(MoveSource source) {
    switch (source) {
    case MoveSource::MateProof:
        return "mate_proof";
    case MoveSource::BrinkmateProof:
        return "brinkmate_proof";
    case MoveSource::Scorer:
        return "scorer";
    case MoveSource::Fallback:
        return "fallback";
    case MoveSource::NoLegalMove:
        break;
    }
    return "no_legal_move";
}

} /* namespace */

TsumeruEngine::TsumeruEngine(TsumeruPlayerOptions options, TsumeruPorts ports)
    : options_(std::move(options)), ports_(std::move(ports)) {
    /* 不正な上限は構築の時点で拒否する */
    static_cast<void>(decide_stop(0, 0, options_.limits));
}

std::string TsumeruEngine::name() const {
    return kTsumeruYatsuId;
}

Decision TsumeruEngine::decide(const shogi::Position& position, const TsumeruLimits& limits) const {
    static_cast<void>(decide_stop(0, 0, limits));
    const auto now = [this] { return options_.now_ms ? options_.now_ms() : steady_now_ms(); };
    const std::int64_t start = now();

    Decision decision;
    const auto legal = sorted_legal_moves(position);
    if (legal.empty()) {
        return decision;
    }

    /* 停止要求と予算を確かめ、探索を続けてよい時だけ true を返す */
    const auto may_continue = [&] {
        if (options_.stop_requested && options_.stop_requested()) {
            decision.stopped_by_request = true;
            return false;
        }
        decision.stop = decide_stop(decision.nodes, std::max<std::int64_t>(0, now() - start), limits);
        return decision.stop == StopReason::Running;
    };
    /* 証明探索が返した手も、合法手の一覧にある時だけ採用する */
    const auto is_legal = [&](const shogi::Move& move) {
        const auto usi = shogi::move_to_usi(move);
        return std::any_of(legal.begin(), legal.end(),
                           [&](const shogi::Move& other) { return shogi::move_to_usi(other) == usi; });
    };
    const auto run_probe = [&](const AttackProbe& probe, MoveSource source, ProbeStatus* status) {
        if (!probe || !may_continue()) {
            return false;
        }
        ProbeBudget budget;
        budget.node_limit = limits.node_limit - decision.nodes;
        if (limits.time_limit_ms) {
            budget.time_limit_ms = std::max<std::int64_t>(1, *limits.time_limit_ms - (now() - start));
        }
        budget.stop_requested = options_.stop_requested;
        const ProbeResult result = probe(position, budget);
        decision.nodes += std::max<std::int64_t>(0, result.nodes);
        if (status != nullptr) {
            *status = result.status;
        }
        if (result.status != ProbeStatus::Proven || !result.move || !is_legal(*result.move)) {
            return false;
        }
        decision.move = result.move;
        decision.source = source;
        return true;
    };

    if (run_probe(ports_.mate, MoveSource::MateProof, &decision.mate_status) ||
        run_probe(ports_.brinkmate, MoveSource::BrinkmateProof, nullptr)) {
        may_continue();
        return decision;
    }

    /* 評価を終えた手の中の最良を保つ。同点は辞書順の先の手を残す */
    if (ports_.scorer) {
        for (const auto& move : legal) {
            if (!may_continue()) {
                break;
            }
            const auto score = ports_.scorer(position, move);
            ++decision.nodes;
            if (score && (!decision.move || *score > decision.score)) {
                decision.move = move;
                decision.score = *score;
                decision.source = MoveSource::Scorer;
            }
        }
    }
    may_continue();

    if (!decision.move) {
        const auto index = choose_legal_fallback(legal.size(), [](std::size_t) { return true; });
        decision.move = legal[*index];
        decision.source = MoveSource::Fallback;
    }
    return decision;
}

shogi::SearchResult TsumeruEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    TsumeruLimits effective = options_.limits;
    if (limits.node_limit) {
        const auto requested = static_cast<std::int64_t>(
            std::min<std::uint64_t>(*limits.node_limit, static_cast<std::uint64_t>(effective.node_limit)));
        effective.node_limit = std::max<std::int64_t>(1, requested);
    }
    if (limits.time_limit) {
        const auto requested = std::max<std::int64_t>(1, limits.time_limit->count());
        effective.time_limit_ms = effective.time_limit_ms ? std::min(*effective.time_limit_ms, requested) : requested;
    }
    const Decision decision = decide(position, effective);

    shogi::SearchResult result;
    if (decision.move) {
        result.best_move = *decision.move;
    } else {
        result.action = shogi::EngineAction::Resign;
    }
    result.score_cp = decision.score;
    result.nodes = static_cast<std::uint64_t>(decision.nodes);
    std::ostringstream info;
    info << "source=" << source_name(decision.source) << " stop="
         << (decision.stopped_by_request              ? "request"
             : decision.stop == StopReason::NodeLimit ? "node_limit"
             : decision.stop == StopReason::TimeLimit ? "time_limit"
                                                      : "none");
    result.info = info.str();
    return result;
}

TsumeruLimits limits_from_clock(const shogi::runtime::PlayerClock& clock, shogi::Color side,
                                const TsumeruLimits& base) {
    const auto& own = side == shogi::Color::Black ? clock.black : clock.white;
    std::optional<std::int64_t> budget = clock.per_move_limit_ms;
    if (!budget && (own.main_ms || own.byoyomi_ms)) {
        budget = own.byoyomi_ms.value_or(0) + own.main_ms.value_or(0) / kProvisionalMainTimeDivisor;
    }
    TsumeruLimits limits = base;
    if (budget) {
        const std::int64_t bounded = std::max<std::int64_t>(1, *budget);
        limits.time_limit_ms = limits.time_limit_ms ? std::min(*limits.time_limit_ms, bounded) : bounded;
    }
    return limits;
}

std::string respond_to_observation(const TsumeruEngine& engine, std::string_view observation_json,
                                   const TsumeruLimits& base) {
    const auto board = shogi::ai_package::JsonPlayerObservationParser{}.parse_reference(observation_json);
    const auto limits = limits_from_clock(board.clock(), board.position().side_to_move(), base);
    const Decision decision = engine.decide(board.position(), limits);
    const auto action = decision.move ? shogi::runtime::PlayerAction::move_action(*decision.move)
                                      : shogi::runtime::PlayerAction::resign_action();
    return shogi::runtime::serialize_player_action(action);
}

kadoka::best::Participant make_tsumeru_participant(const TsumeruPlayerOptions& options) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kTsumeruYatsuId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kTsumeruYatsuId;
    participant.model_version = "v1";
    const std::string time_limit =
        options.limits.time_limit_ms ? std::to_string(*options.limits.time_limit_ms) : "none";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(options.seed)},
        {"node_limit", std::to_string(options.limits.node_limit)},
        {"evaluator", "unconnected_193"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"time_limit_ms", time_limit}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

std::string make_tsumeru_metadata_json(const TsumeruPlayerOptions& options) {
    std::ostringstream out;
    out << R"({"format":"kadoka.ai_metadata.v1","model_id":"kadoka.shogi.tsumeru_yatsu",)"
        << R"("model_name":"つめるやつ","model_version":"v1","architecture":"proof_search","game":"shogi",)"
        << R"("license":"KADOKA-RESTRICTED-1.0","determinism":{"seed":)" << options.seed
        << R"(,"random_move_selection":false},"search_config":{"node_limit":)" << options.limits.node_limit
        << R"(,"time_limit_ms":)";
    if (options.limits.time_limit_ms) {
        out << *options.limits.time_limit_ms;
    } else {
        out << "null";
    }
    out << R"(,"learned_model":"使用しない","evaluator_version":"未接続（依存: #193）"}})";
    return out.str();
}

} /* namespace kadoka::tsumeru */
