#include "kadoka/carbon/carbon_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/carbon/carbon_analysis.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::carbon {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

// {
//   責務: [SearchBudget: 1回の根手探索で使うノード数と時間の上限を保持する],
//   フィールド: [node_limit: ノード数の上限] [nodes: 使ったノード数] [deadline: 時間上限の時刻（空なら時間制限なし）] [exhausted: 上限に達したか]
// }
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
};

// {
//   責務: [under_attack: 玉または守備駒（金銀）が相手に攻撃されているかを調べる（構造の評価を軽く保つための前判定）],
//   処理: [1: 玉の升を調べる] [2: 玉から距離2以内の指定側の金銀を調べる] [3: 1つでも攻撃されていれば真],
//   引数: [position: 局面（変更しない）] [side: 守る側],
//   戻り値: [attacked: 攻撃されていれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool under_attack(const shogi::Position& position, shogi::Color side) {
    std::optional<shogi::Square> king{};
    for (int file = 1; file <= 9 && !king; ++file) {
        for (int rank = 1; rank <= 9 && !king; ++rank) {
            const shogi::Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const shogi::Piece& piece = position.at(square);
            if (piece.color == side && piece.type == shogi::PieceType::King) {
                king = square;
            }
        }
    }
    if (!king) {
        return false;
    }
    const shogi::Color attacker = shogi::opposite(side);
    if (shogi::is_square_attacked(position, *king, attacker)) {
        return true;
    }
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const int df = std::abs(file - static_cast<int>(king->file));
            const int dr = std::abs(rank - static_cast<int>(king->rank));
            const int distance = std::max(df, dr);
            if (distance < 1 || distance > 2) {
                continue;
            }
            const shogi::Piece& piece = position.at(square);
            if (piece.color == side &&
                (piece.type == shogi::PieceType::Gold || piece.type == shogi::PieceType::Silver) &&
                shogi::is_square_attacked(position, square, attacker)) {
                return true;
            }
        }
    }
    return false;
}

// {
//   責務: [carbon_bias: 相手に攻められている時だけ、ダイヤモンドの一致度に応じた加点を返す（上限つき）],
//   処理: [1: 攻められていなければ0] [2: 一致数に bond_bias_cp を掛ける] [3: bias_cap_cp を上限にする],
//   引数: [position: 評価する局面（変更しない）] [options: 探索の設定],
//   戻り値: [bias: 手番側の視点の加点（cp）],
//   副作用: [なし],
//   エラー: [なし]
// }
int carbon_bias(const shogi::Position& position, const CarbonBreathingOptions& options) {
    const shogi::Color side = position.side_to_move();
    if (!under_attack(position, side)) {
        return 0;
    }
    const DiamondTerritory territory = compute_diamond_territory(position, side);
    return std::min(options.bias_cap_cp, territory.matched * options.bond_bias_cp);
}

// {
//   責務: [leaf_value: 深さ0の葉の評価（KingSafetyEvaluator と攻撃時の守備加点）を手番側の視点で返す],
//   引数: [position: 葉の局面] [evaluator: 基本の評価関数] [options: 探索の設定],
//   戻り値: [score: 手番側の視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int leaf_value(const shogi::Position& position, const alpha_beta::Evaluator& evaluator,
               const CarbonBreathingOptions& options) {
    return evaluator.evaluate(position) + carbon_bias(position, options);
}

// {
//   責務: [negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）],
//   処理: [1: 上限に達していれば打ち切る] [2: ノードを数える] [3: 合法手が無ければ詰み点] [4: 深さ0なら葉の評価] [5: 子の値の最大を返す],
//   引数: [position: 局面] [depth: 残りの深さ] [ply: 根からの手数] [evaluator: 評価関数] [options: 探索の設定] [budget: 探索の予算],
//   戻り値: [score: 手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted を見る],
//   副作用: [budget.nodes と budget.exhausted を書き換える],
//   エラー: [なし]
// }
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            const CarbonBreathingOptions& options, SearchBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return 0;
    }

    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return leaf_value(position, evaluator, options);
    }

    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const shogi::Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, options, budget);
        if (budget.exhausted) {
            return 0;
        }
        best = std::max(best, score);
    }
    return best;
}

// {
//   責務: [root_adjustment: 根の手に資源配分と攻撃への転換の加減点を返す（非囲い手は除外しない）],
//   処理: [1: 一致が増える手は配分の可否を調べ、許されれば攻められている時だけ価値を上限つきで加点し、許されなければ減点する] [2: 安全な時の守備駒の転換は加点する],
//   引数: [position: 着手前の局面] [move: 根の手] [options: 探索の設定],
//   戻り値: [adjustment: 手番側の視点の加減点（cp）],
//   副作用: [なし],
//   エラー: [なし]
// }
int root_adjustment(const shogi::Position& position, const shogi::Move& move, const CarbonBreathingOptions& options) {
    const shogi::Color side = position.side_to_move();
    const shogi::Position child = position.after_move(move);
    const DiamondTerritory before = compute_diamond_territory(position, side);
    const DiamondTerritory after = compute_diamond_territory(child, side);
    int adjustment = 0;
    if (after.matched > before.matched) {
        // 探索は履歴を持たないので、使った結合手数は一致数で近似する（#339）
        const BondGraph graph = build_bond_graph(child, side);
        const double value = allocation_value(estimate_allocation_terms(before, after, graph, before.matched));
        const bool allowed = fortify_allowed(before, build_bond_graph(position, side), before.matched) &&
                             should_allocate_bond(value, attack_resources(child, side));
        if (!allowed) {
            adjustment -= options.bond_bias_cp;
        } else if (under_attack(position, side)) {
            adjustment += std::min(options.bias_cap_cp, static_cast<int>(value));
        }
    }
    if (is_sublimation_move(position, move)) {
        adjustment += options.sublimation_cp;
    }
    return adjustment;
}

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [options: 探索の設定] [depth: 使った深さ] [evaluated: 評価が完了した根手の数] [roots: 根手の総数] [stop: 停止理由],
//   戻り値: [info: 1行の説明],
//   処理: [1: 設定・評価数・停止理由を連結する]
// }
std::string make_info(const CarbonBreathingOptions& options, int depth, std::size_t evaluated, std::size_t roots,
                      const std::string& stop) {
    return std::string("carbon_breathing depth=") + std::to_string(depth) +
           " bond_bias_cp=" + std::to_string(options.bond_bias_cp) +
           " bias_cap_cp=" + std::to_string(options.bias_cap_cp) + " evaluated=" + std::to_string(evaluated) + "/" +
           std::to_string(roots) + " stop=" + stop;
}

} // namespace

// {
//   責務: [CarbonBreathingEngine: 探索の設定を保持して探索器を作る],
//   引数: [options: 探索の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [minimax_depth が1未満、default_node_limit が1未満、bond_bias_cp・bias_cap_cp・sublimation_cp が0未満ならinvalid_argument]
// }
CarbonBreathingEngine::CarbonBreathingEngine(CarbonBreathingOptions options) : options_(options) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (options_.bond_bias_cp < 0 || options_.bias_cap_cp < 0 || options_.sublimation_cp < 0) {
        throw std::invalid_argument("bond bias values must not be negative");
    }
}

// {
//   責務: [name: Engineの表示名（Registry ID）を返す],
//   戻り値: [name: "carbon_breathing"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string CarbonBreathingEngine::name() const {
    return kCarbonBreathingId;
}

// {
//   責務: [search: 局面の根手を炭素呼吸の評価で選ぶ],
//   処理: [1: 合法手を生成する] [2: 各根手を固定深さminimaxで予算付きに評価する] [3: 完了した根手の最良を返す] [4: 完了が無ければ最初の合法手を返す],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult CarbonBreathingEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "carbon_breathing no_legal_moves";
        return out;
    }

    const int depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options_.minimax_depth;
    SearchBudget budget;
    budget.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::KingSafetyEvaluator evaluator;

    bool have_best = false;
    int best_value = 0;
    std::size_t best_index = 0;
    std::size_t evaluated = 0;
    for (std::size_t index = 0; index < root_moves.size(); ++index) {
        const shogi::Position child = position.after_move(root_moves[index]);
        int value = -negamax(child, depth - 1, 1, evaluator, options_, budget);
        if (budget.exhausted) {
            break;
        }
        // 詰みの評価には加減点しない
        if (std::abs(value) < alpha_beta::kMateScore / 2) {
            value += root_adjustment(position, root_moves[index], options_);
        }
        ++evaluated;
        // 同点は先に評価した手を採る（決定的にするため）
        if (!have_best || value > best_value) {
            have_best = true;
            best_value = value;
            best_index = index;
        }
    }

    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    if (have_best) {
        out.best_move = root_moves[best_index];
        out.score_cp = best_value;
        const std::string stop = evaluated == root_moves.size() ? "complete" : "budget_exhausted";
        out.info = make_info(options_, depth, evaluated, root_moves.size(), stop);
    } else {
        // 完了した根手が1つも無いときは、合法手の先頭を返す（合法fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = make_info(options_, depth, evaluated, root_moves.size(), "fallback");
    }
    // 本文15節の付加情報
    const shogi::Color side = position.side_to_move();
    const BondGraph graph = build_bond_graph(position, side);
    out.info += " state=" + state_name(classify_carbon_state(compute_diamond_territory(position, side), graph, {})) +
                " diamond_affinity=" + std::to_string(compute_diamond_territory(position, side).affinity) +
                " bond_density=" + std::to_string(graph.bond_density) +
                " fracture_risk=" + std::to_string(graph.fracture_risk) +
                " attack_resources=" + std::to_string(attack_resources(position, side));
    return out;
}

// {
//   責務: [make_carbon_breathing_participant: Registryに登録する carbon_breathing の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_carbon_breathing_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kCarbonBreathingId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kCarbonBreathingId;
    participant.model_version = "v1";
    const CarbonBreathingOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"minimax_depth", std::to_string(defaults.minimax_depth)},
        {"default_node_limit", std::to_string(defaults.default_node_limit)},
        {"bond_bias_cp", std::to_string(defaults.bond_bias_cp)},
        {"bias_cap_cp", std::to_string(defaults.bias_cap_cp)},
        {"sublimation_cp", std::to_string(defaults.sublimation_cp)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::carbon
