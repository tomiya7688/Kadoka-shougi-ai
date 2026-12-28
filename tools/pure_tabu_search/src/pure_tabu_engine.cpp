#include "kadoka/tabu/pure_tabu_engine.hpp"

#include "core_rules.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::tabu {

namespace {

// {
//   責務: [negamax: 固定深さのminimaxで経路末尾の局面の手番側の評価を求める（αβ剪定なし）],
//   処理: [1: ノード予算を使う] [2: 千日手・連続王手を判定する] [3: 合法手が無ければ詰み点]
//   [4: 深さ0なら評価関数の値] [5: 子の値の最大を返す],
//   引数: [path: 初期局面から現在までの局面列] [depth: 残りの深さ] [ply: 根からの手数] [evaluator: 評価関数] [budget: 探索の予算],
//   戻り値: [score: 手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted() を見る],
//   副作用: [budget を書き換える。path は呼び出し前の内容に戻る],
//   エラー: [なし]
// }
int negamax(std::vector<shogi::Position>& path, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            detail::SearchBudget& budget) {
    if (budget.exhausted() || !budget.take()) {
        return 0;
    }
    if (const auto repeated = detail::repetition_value(path, ply)) {
        return *repeated;
    }
    const shogi::Position position = path.back();
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }

    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        path.push_back(position.after_move(move));
        const int score = -negamax(path, depth - 1, ply + 1, evaluator, budget);
        path.pop_back();
        if (budget.exhausted()) {
            return 0;
        }
        best = std::max(best, score);
    }
    return best;
}

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [options: 探索の設定] [result: Tabu Searchの結果] [budget: 予算] [fallback: 合法fallbackを返したか],
//   戻り値: [info: 1行の説明],
//   処理: [1: 停止理由を決める] [2: 設定・反復数・評価数と連結する]
// }
std::string make_info(const PureTabuOptions& options, const TabuResult& result, const detail::SearchBudget& budget,
                      bool fallback) {
    std::string stop = "iteration_limit";
    if (budget.out_of_time || result.stop == StopReason::TimeLimit) {
        stop = "time_limit";
    } else if (budget.out_of_nodes) {
        stop = "node_limit";
    }
    if (fallback) {
        stop = "fallback cause=" + stop;
    }
    return std::string("pure_tabu_search seed=") + std::to_string(options.seed) +
           " tenure=" + std::to_string(options.tenure) + " neighborhood=" + std::to_string(options.neighborhood_size) +
           " iterations=" + std::to_string(result.iterations) + " evaluations=" + std::to_string(result.evaluations) +
           " stop=" + stop;
}

} // namespace

// {
//   責務: [PureTabuSearchEngine: 探索の設定を保持して探索器を作る],
//   引数: [options: 探索の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [neighborhood_size が0、minimax_depth が1未満か kMaxMinimaxDepth 超、default_node_limit が1未満ならinvalid_argument]
// }
PureTabuSearchEngine::PureTabuSearchEngine(PureTabuOptions options) : options_(options) {
    if (options_.neighborhood_size == 0) {
        throw std::invalid_argument("neighborhood_size must be at least 1");
    }
    if (options_.minimax_depth < 1 || options_.minimax_depth > kMaxMinimaxDepth) {
        throw std::invalid_argument("minimax_depth is out of range");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
}

// {
//   責務: [name: Engineの表示名（Registry ID）を返す],
//   戻り値: [name: "pure_tabu_search"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string PureTabuSearchEngine::name() const {
    return kPureTabuSearchId;
}

// {
//   責務: [search: 1局面の履歴で履歴つき探索を呼ぶ],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 探索結果],
//   処理: [1: 履歴を作って委譲する]
// }
shogi::SearchResult PureTabuSearchEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::vector<shogi::Position> history{position};
    return search(shogi::SearchRequest{position, limits, {history}});
}

// {
//   責務: [search: 局面の根手をTabu Searchで選ぶ],
//   処理: [1: 履歴と予算を用意する] [2: 合法手を生成する] [3: 各根手の固定深さminimax評価を予算付きで行う]
//   [4: 評価が無ければ最初の合法手を返す],
//   引数: [request: 局面・制限・履歴],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [履歴が不正ならinvalid_argument]
// }
shogi::SearchResult PureTabuSearchEngine::search(const shogi::SearchRequest& request) {
    detail::check_history(request);
    const auto& limits = request.limits;
    detail::SearchBudget budget = detail::make_budget(limits, static_cast<std::uint64_t>(options_.default_node_limit));
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(request.position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_tabu_search no_legal_moves";
        return out;
    }

    // 0は既定の深さ。巨大値は符号付きへ変換する前に上限へ丸める
    int depth = options_.minimax_depth;
    if (limits.depth_limit && *limits.depth_limit > 0) {
        depth = static_cast<int>(std::min(*limits.depth_limit, static_cast<unsigned>(kMaxMinimaxDepth)));
    }
    const alpha_beta::MaterialEvaluator evaluator;
    std::vector<shogi::Position> path(request.history.positions.begin(), request.history.positions.end());

    TabuConfig config;
    config.seed = options_.seed;
    config.neighborhood_size = options_.neighborhood_size;
    config.tenure = options_.tenure;
    config.max_iterations = options_.max_iterations;
    config.aspiration_on_best_update = options_.aspiration_on_best_update;
    config.should_stop = [&budget] { return budget.timed_out(); };

    // 根手の評価。子の手番側の値を符号反転して根手の手番側の値にする
    const RootScorer scorer = [&](std::size_t index) -> std::optional<int> {
        path.push_back(request.position.after_move(root_moves[index]));
        const int value = -negamax(path, depth - 1, 1, evaluator, budget);
        path.pop_back();
        if (budget.exhausted()) {
            return std::nullopt;
        }
        return value;
    };

    const TabuResult result = run_tabu_search(root_moves.size(), config, scorer);
    out.nodes = budget.nodes;
    if (result.best_index) {
        out.depth = static_cast<unsigned>(depth);
        out.best_move = root_moves[*result.best_index];
        out.score_cp = result.best_score;
        out.info = make_info(options_, result, budget, false);
    } else {
        // 評価が1つも終わらなかった時は、評価済みと扱わず合法手の先頭を返す（合法fallback、深さ0）
        out.best_move = root_moves.front();
        out.info = make_info(options_, result, budget, true);
    }
    return out;
}

// {
//   責務: [make_pure_tabu_participant: Registryに登録する pure_tabu_search の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_pure_tabu_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kPureTabuSearchId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kPureTabuSearchId;
    participant.model_version = "v1";
    const PureTabuOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(defaults.seed)},
        {"neighborhood_size", std::to_string(defaults.neighborhood_size)},
        {"tenure", std::to_string(defaults.tenure)},
        {"max_iterations", std::to_string(defaults.max_iterations)},
        {"aspiration_on_best_update", defaults.aspiration_on_best_update ? "1" : "0"},
        {"minimax_depth", std::to_string(defaults.minimax_depth)},
        {"default_node_limit", std::to_string(defaults.default_node_limit)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::tabu
