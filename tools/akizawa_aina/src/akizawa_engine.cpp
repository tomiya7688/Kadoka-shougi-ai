#include "kadoka/akizawa/akizawa_engine.hpp"

#include "kadoka/akizawa/box_analysis.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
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

namespace kadoka::akizawa {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

// { 責務: [kUnboxBonusCap: 根手へ足す UnboxValue の絶対値の上限（仮の値 #340）] }
constexpr int kUnboxBonusCap = 100; // 仮 #340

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
//   責務: [negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）],
//   処理: [1: 上限に達していれば打ち切る] [2: ノードを数える] [3: 合法手が無ければ詰み点] [4: 深さ0なら箱つきの静的評価]
//   [5: 子の値の最大を返す],
//   引数: [position: 局面] [depth: 残りの深さ] [ply: 根からの手数] [budget: 探索の予算],
//   戻り値: [score: 手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted を見る],
//   副作用: [budget.nodes と budget.exhausted を書き換える],
//   エラー: [なし]
// }
int negamax(const shogi::Position& position, int depth, int ply, SearchBudget& budget) {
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
        return akizawa_evaluate(position, moves);
    }

    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const shogi::Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, budget);
        if (budget.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
        }
    }
    return best;
}

// {
//   責務: [is_king_move_from_box: 指し手が箱の中の玉を動かす手かを調べる（Unboxing の検出）],
//   引数: [position: 指す前の局面] [move: 指し手] [features: 手番側の特徴量],
//   戻り値: [玉を箱の位置から動かす手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_king_move_from_box(const shogi::Position& position, const shogi::Move& move, const BoxFeatures& features) {
    if (!move.from || !features.king_in_zone) {
        return false;
    }
    return position.at(*move.from).type == shogi::PieceType::King;
}

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [options: 探索の設定] [state: 手番側の箱の状態] [evaluated: 評価が終わった根手の数] [roots: 根手の総数] [stop: 停止理由] [unbox: 箱の中の玉を動かす手を選んだか],
//   戻り値: [info: 1行の説明],
//   処理: [1: 設定・箱の状態・評価数・停止理由を連結する]
// }
std::string make_info(const AkizawaAinaOptions& options, BoxState state, std::size_t evaluated, std::size_t roots,
                      const std::string& stop, bool unbox) {
    return std::string("akizawa_aina seed=") + std::to_string(options.seed) +
           " depth=" + std::to_string(options.minimax_depth) + " box_state=" + box_state_name(state) +
           " roots=" + std::to_string(evaluated) + "/" + std::to_string(roots) + " unbox=" + (unbox ? "1" : "0") +
           " stop=" + stop;
}

} // namespace

// {
//   責務: [AkizawaAinaEngine: 探索の設定を保持して探索器を作る],
//   引数: [options: 探索の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [minimax_depth が1未満、default_node_limit が1未満、default_time_ms が負ならinvalid_argument]
// }
AkizawaAinaEngine::AkizawaAinaEngine(AkizawaAinaOptions options) : options_(options) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (options_.default_time_ms < 0) {
        throw std::invalid_argument("default_time_ms must not be negative");
    }
}

// {
//   責務: [name: Engineの表示名（Registry ID）を返す],
//   戻り値: [name: "akizawa_aina"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string AkizawaAinaEngine::name() const {
    return kAkizawaAinaId;
}

// {
//   責務: [search: 局面の根手を箱の評価つきの探索で選ぶ],
//   処理: [1: 合法手を生成する] [2: 根手ごとに固定深さminimaxで評価する（予算切れなら打ち切る）] [3: 最良の根手と評価値を返す] [4: 評価が無ければ合法手の先頭を返す],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult AkizawaAinaEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "akizawa_aina no_legal_moves";
        return out;
    }

    const BoxFeatures root_features = extract_box_features(position, root_moves);
    const int depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options_.minimax_depth;
    SearchBudget budget;
    budget.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    } else if (options_.default_time_ms > 0) {
        budget.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(options_.default_time_ms);
    }

    // 根手の評価順は seed で回転させ、同点は先に評価された手を採る（決定的）
    const std::size_t count = root_moves.size();
    const std::size_t start = static_cast<std::size_t>(options_.seed % count);
    std::optional<std::size_t> best_index;
    int best_score = 0;
    std::size_t evaluated = 0;
    for (std::size_t step = 0; step < count; ++step) {
        const std::size_t index = (start + step) % count;
        const shogi::Position child = position.after_move(root_moves[index]);
        int value = -negamax(child, depth - 1, 1, budget);
        if (budget.exhausted) {
            break;
        }
        const bool danger = root_features.state == BoxState::Pressured || root_features.state == BoxState::NoExit ||
                            root_features.state == BoxState::Sealed;
        // 詰みの点には足さない
        if (danger && std::abs(value) < alpha_beta::kMateScore / 2 &&
            is_king_move_from_box(position, root_moves[index], root_features)) {
            value += std::clamp(unbox_value(unbox_terms(position, root_moves[index])), -kUnboxBonusCap, kUnboxBonusCap);
        }
        ++evaluated;
        if (!best_index || value > best_score) {
            best_index = index;
            best_score = value;
        }
    }

    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    if (best_index) {
        out.best_move = root_moves[*best_index];
        out.score_cp = best_score;
        const bool unbox = is_king_move_from_box(position, out.best_move, root_features);
        const std::string stop = budget.exhausted ? "budget_exhausted" : "complete";
        out.info = make_info(options_, root_features.state, evaluated, count, stop, unbox);
    } else {
        // 評価が1つも終わらなかった時は、seed で選んだ合法手を返す（合法fallback）
        out.best_move = root_moves[start];
        out.score_cp = 0;
        out.info = make_info(options_, root_features.state, evaluated, count, "fallback", false);
    }
    return out;
}

// { 責務: [search: 履歴を検証して通常の探索へ渡し、phase を足す], 引数: [request: 要求], 戻り値: [結果] }
shogi::SearchResult AkizawaAinaEngine::search(const shogi::SearchRequest& request) {
    shogi::SearchResult out = shogi::Engine::search(request);
    out.info += std::string(" phase=") +
                box_phase_name(classify_box_phase(request.history.positions, request.position.side_to_move()));
    return out;
}

// {
//   責務: [make_akizawa_aina_participant: Registryに登録する akizawa_aina の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_akizawa_aina_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kAkizawaAinaId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kAkizawaAinaId;
    participant.model_version = "v1";
    const AkizawaAinaOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(defaults.seed)},
        {"minimax_depth", std::to_string(defaults.minimax_depth)},
        {"default_node_limit", std::to_string(defaults.default_node_limit)},
        {"default_time_ms", std::to_string(defaults.default_time_ms)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::akizawa
