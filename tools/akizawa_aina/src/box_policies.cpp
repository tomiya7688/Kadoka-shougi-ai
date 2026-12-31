#include "kadoka/akizawa/box_policies.hpp"

#include "kadoka/akizawa/box_analysis.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <utility>
#include <vector>

namespace kadoka::akizawa {

namespace {

// {
//   責務: [book_score: 箱入り娘の手順（先手の 7六歩・6八玉・7八玉・5八金・6八金、後手は点対称）の先の手ほど高い点を返す（仮の手順 #340）],
//   引数: [position: 指す前の局面] [move: 手],
//   戻り値: [手順に無ければ 0]
// }
int book_score(const shogi::Position& position, const shogi::Move& move) {
    struct Step {
        int from_file, from_rank, to_file, to_rank;
    };
    static constexpr Step kBook[] = {{7, 7, 7, 6}, {5, 9, 6, 8}, {6, 8, 7, 8}, {4, 9, 5, 8}, {5, 8, 6, 8}}; // 仮 #340
    if (!move.from) {
        return 0;
    }
    const bool black = position.side_to_move() == shogi::Color::Black;
    const auto flip = [black](int v) { return black ? v : 10 - v; };
    int score = static_cast<int>(std::size(kBook));
    for (const Step& step : kBook) {
        if (move.from->file == flip(step.from_file) && move.from->rank == flip(step.from_rank) &&
            move.to.file == flip(step.to_file) && move.to.rank == flip(step.to_rank)) {
            return score;
        }
        --score;
    }
    return 0;
}

// {
//   責務: [policy_score: 1つの手の方策の点を、指し手側の視点で返す],
//   処理: [1: Pure は自分の特徴量だけで点を付ける] [2: Anti-Box は駒得に相手の箱を崩す量を足す],
//   引数: [policy: 方策] [position: 指す前の局面] [move: 手],
//   戻り値: [大きいほど良い点]
// }
int policy_score(BoxPolicy policy, const shogi::Position& position, const shogi::Move& move) {
    const shogi::Color own = position.side_to_move();
    const shogi::Color enemy = shogi::opposite(own);
    const shogi::Position after = position.after_move(move);
    switch (policy) {
    case BoxPolicy::PureBook:
        return book_score(position, move);
    case BoxPolicy::PureEscapeGraph: {
        const EscapeGraph graph = build_escape_graph(after, own);
        return 10 * k_step_escape_volume(graph, kEscapeHorizonDefault) +
               5 * bottleneck_width(graph, kEscapeHorizonDefault) -
               static_cast<int>(20.0 * dead_end_probability(graph));
    }
    case BoxPolicy::PureTerritory: {
        const BoxFeatures f = features_for(after, own);
        return (f.king_in_zone ? 100 : 0) + 40 * std::min(f.defenders, 2);
    }
    case BoxPolicy::PureSafetyFreedom:
        return box_utility(features_for(after, own));
    default:
        break;
    }

    // 相手番の局面の駒得は相手の視点なので符号を反転する
    const alpha_beta::MaterialEvaluator material;
    const int gain = -material.evaluate(after);
    const BoxFeatures box = features_for(after, enemy);
    const BoxPressure pressure = analyze_box_pressure(after, enemy);
    int exploit = 0; // 以下の重みは仮の値 #340
    switch (policy) {
    case BoxPolicy::EscapeSealing:
        exploit = -30 * box.king_legal_moves - 10 * box.escape_volume;
        break;
    case BoxPolicy::MateNet:
        exploit = 5 * pressure.mating_net_risk + (shogi::is_in_check(after, enemy) ? 50 : 0);
        break;
    case BoxPolicy::SacrificeOpen:
        // 駒損を半分に割り引き、守備駒を減らすことを優先する
        return gain / 2 - 200 * box.defenders + 3 * pressure.mating_net_risk;
    case BoxPolicy::SideAttack:
        exploit = 80 * pressure.side + 10 * pressure.attacker_count;
        break;
    case BoxPolicy::HeadAttack:
        exploit = 80 * pressure.front + 10 * pressure.attacker_count;
        break;
    case BoxPolicy::DefenderFix:
        exploit = 40 * defender_lock_cost(defender_lock_terms(after, enemy));
        break;
    case BoxPolicy::FakeAttack:
        // 序盤は玉から遠い筋へ駒を進め、相手が箱を固めた後に圧力へ切り替える
        if (position.ply() < 30) {
            for (int file = 1; file <= 9; ++file) {
                for (int rank = 1; rank <= 9; ++rank) {
                    const shogi::Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
                    const shogi::Piece& piece = after.at(square);
                    if (piece.type == shogi::PieceType::King && piece.color == enemy) {
                        exploit = 10 * std::abs(int{move.to.file} - file);
                    }
                }
            }
        } else {
            exploit = 3 * pressure.mating_net_risk;
        }
        break;
    case BoxPolicy::PreCompletionRush:
        exploit = (box.defenders < 2 ? 3 : 1) * pressure.mating_net_risk + 20 * pressure.attacker_count;
        break;
    case BoxPolicy::Congestion:
        exploit = 60 * defender_lock_terms(after, enemy).congestion - 20 * box.king_legal_moves;
        break;
    default:
        break;
    }
    return gain + exploit;
}

} // namespace

// { 責務: [box_policy_id: 方策の ID を返す], 引数: [policy: 方策], 戻り値: [ID] }
const char* box_policy_id(BoxPolicy policy) noexcept {
    switch (policy) {
    case BoxPolicy::PureBook:
        return "pure_hakoiri_musume_book_v1";
    case BoxPolicy::PureEscapeGraph:
        return "pure_escape_graph_v1";
    case BoxPolicy::PureTerritory:
        return "pure_box_territory_v1";
    case BoxPolicy::PureSafetyFreedom:
        return "pure_safety_freedom_tradeoff_v1";
    case BoxPolicy::EscapeSealing:
        return "anti_box_escape_sealing_v1";
    case BoxPolicy::MateNet:
        return "anti_box_mate_net_v1";
    case BoxPolicy::SacrificeOpen:
        return "anti_box_sacrifice_open_v1";
    case BoxPolicy::SideAttack:
        return "anti_box_side_attack_v1";
    case BoxPolicy::HeadAttack:
        return "anti_box_head_attack_v1";
    case BoxPolicy::DefenderFix:
        return "anti_box_defender_fix_v1";
    case BoxPolicy::FakeAttack:
        return "anti_box_fake_attack_v1";
    case BoxPolicy::PreCompletionRush:
        return "anti_box_pre_completion_rush_v1";
    case BoxPolicy::Congestion:
        return "anti_box_congestion_v1";
    }
    return "unknown";
}

// { 責務: [search: 詰みを優先し、方策の点が最大の手を返す], 引数: [position: 局面] [limits: 制限], 戻り値: [結果] }
shogi::SearchResult BoxPolicyEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto moves = shogi::generate_legal_moves(position);
    out.info = name();
    out.depth = 1;
    if (moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        return out;
    }
    std::uint64_t budget = limits.node_limit.value_or(moves.size());
    budget = std::max<std::uint64_t>(1, std::min<std::uint64_t>(budget, moves.size()));
    std::optional<int> best;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        const shogi::Position after = position.after_move(moves[i]);
        const bool mate = shogi::is_in_check(after, after.side_to_move()) && shogi::generate_legal_moves(after).empty();
        if (!mate && i >= budget) {
            continue;
        }
        ++out.nodes;
        const int score = mate ? alpha_beta::kMateScore : policy_score(policy_, position, moves[i]);
        if (!best || score > *best) {
            best = score;
            out.best_move = moves[i];
        }
    }
    out.score_cp = best.value_or(0);
    return out;
}

// { 責務: [make_box_policy_participant: 方策の個体を作る], 引数: [policy: 方策], 戻り値: [個体] }
kadoka::best::Participant make_box_policy_participant(BoxPolicy policy) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = box_policy_id(policy);
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = box_policy_id(policy);
    participant.model_version = "v1";
    participant.search_config_hash =
        kadoka::best::compute_config_hash({{"policy", box_policy_id(policy)}, {"depth", "1"}});
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::akizawa
