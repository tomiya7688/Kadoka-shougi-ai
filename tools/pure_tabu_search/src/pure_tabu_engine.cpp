#include "kadoka/tabu/pure_tabu_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::tabu {

namespace {

// {
//   責務: [DepthChoice: 制限の深さを安全な範囲に直した結果を保持する],
//   フィールド: [depth: 使う深さ（1以上 kMaxSearchDepth 以下）] [note: 既定から変えた理由（変えなければ空）]
// }
struct DepthChoice {
    int depth = 1;
    std::string note{};
};

// {
//   責務: [resolve_depth: depth_limit を検査して安全な探索の深さに直す],
//   処理: [1: 制限が無ければ既定の深さ] [2: 0 は無効として既定の深さ（理由 depth_limit_invalid）]
//   [3: 上限超えは kMaxSearchDepth に丸める（理由 depth_limit_clamped）] [4: それ以外はそのまま使う],
//   引数: [requested: 制限の深さ（無ければ空）] [fallback: 既定の深さ（1以上 kMaxSearchDepth 以下）],
//   戻り値: [choice: 使う深さと丸めの理由],
//   副作用: [なし],
//   エラー: [なし]
// }
DepthChoice resolve_depth(std::optional<unsigned> requested, int fallback) {
    if (!requested) {
        return DepthChoice{fallback, ""};
    }
    if (*requested == 0) {
        return DepthChoice{fallback, "depth_limit_invalid"};
    }
    if (*requested > kMaxSearchDepth) {
        return DepthChoice{static_cast<int>(kMaxSearchDepth), "depth_limit_clamped"};
    }
    return DepthChoice{static_cast<int>(*requested), ""};
}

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
//   責務: [repetition_score: 千日手・連続王手の判定を、手番側の視点の評価値にする],
//   処理: [1: 通常の千日手（Draw）は0] [2: 連続王手で負けるのが手番側なら詰み負け] [3: 相手が負けるなら詰み勝ち（手数で補正）],
//   引数: [status: Core の千日手判定（None 以外）] [side: 評価する局面の手番] [ply: 根からの手数],
//   戻り値: [score: 手番側の視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int repetition_score(shogi::RepetitionStatus status, shogi::Color side, int ply) {
    if (status == shogi::RepetitionStatus::Draw) {
        return 0;
    }
    const bool black_loses = status == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
    const bool side_loses = black_loses ? side == shogi::Color::Black : side == shogi::Color::White;
    return side_loses ? -alpha_beta::kMateScore + ply : alpha_beta::kMateScore - ply;
}

// {
//   責務: [negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）。経路の千日手・連続王手を判定する],
//   処理: [1: 上限に達していれば打ち切る] [2: ノードを数え、時間上限を1ノードごとに確かめる]
//   [3: 経路の千日手・連続王手を Core の判定で調べる] [4: 合法手が無ければ詰み点] [5: 深さ0なら評価関数の値]
//   [6: 子を経路に積んで評価し、戻ってから外して子の値の最大を返す],
//   引数: [position: 局面（path の末尾と一致する）] [depth: 残りの深さ] [ply: 根からの手数] [evaluator: 評価関数]
//   [budget: 探索の予算] [path: 初期局面から position までの局面列（探索中は子を積んで戻す）],
//   戻り値: [score: 手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted を見る],
//   副作用: [budget.nodes と budget.exhausted を書き換える] [path は呼び出し後に元へ戻る],
//   エラー: [なし]
// }
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget, std::vector<shogi::Position>& path) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    // 時刻の取得は1ノードごとに行う（合法手生成より十分軽く、予算超過を残さないため #542）
    if (budget.deadline && std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return 0;
    }

    const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(path);
    if (repetition.status != shogi::RepetitionStatus::None) {
        return repetition_score(repetition.status, position.side_to_move(), ply);
    }

    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }

    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        // 子は局所の値として作り、経路に積んで評価してから外す（経路の要素を参照しないので再確保の影響を受けない）
        const shogi::Position child = position.after_move(move);
        path.push_back(child);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget, path);
        path.pop_back();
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
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [options: 探索の設定] [result: Tabu Searchの結果] [stop_by_budget: 時間またはノード上限で止まったか]
//   [fallback: 合法fallbackを返したか] [depth: 実際に使った深さ] [depth_note: 深さを丸めた理由（無ければ空）],
//   戻り値: [info: 1行の説明],
//   処理: [1: 設定・深さ・反復数・評価数・停止理由を連結する] [2: 深さの丸めの理由があれば付ける]
// }
std::string make_info(const PureTabuOptions& options, const TabuResult& result, bool stop_by_budget, bool fallback,
                      int depth, const std::string& depth_note) {
    std::string stop = "iteration_limit";
    if (fallback) {
        stop = "fallback";
    } else if (stop_by_budget) {
        stop = "budget_exhausted";
    }
    std::string info = std::string("pure_tabu_search seed=") + std::to_string(options.seed) +
                       " tenure=" + std::to_string(options.tenure) +
                       " neighborhood=" + std::to_string(options.neighborhood_size) +
                       " depth=" + std::to_string(depth) + " iterations=" + std::to_string(result.iterations) +
                       " evaluations=" + std::to_string(result.evaluations) + " stop=" + stop;
    if (!depth_note.empty()) {
        info += " depth_note=" + depth_note;
    }
    return info;
}

} // namespace

// {
//   責務: [PureTabuSearchEngine: 探索の設定を保持して探索器を作る],
//   引数: [options: 探索の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [neighborhood_size が0、minimax_depth が1未満か kMaxSearchDepth 超、default_node_limit が1未満ならinvalid_argument]
// }
PureTabuSearchEngine::PureTabuSearchEngine(PureTabuOptions options) : options_(options) {
    if (options_.neighborhood_size == 0) {
        throw std::invalid_argument("neighborhood_size must be at least 1");
    }
    if (options_.minimax_depth < 1 || static_cast<unsigned long long>(options_.minimax_depth) > kMaxSearchDepth) {
        throw std::invalid_argument("minimax_depth must be between 1 and kMaxSearchDepth");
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
//   責務: [search: 局面の根手をTabu Searchで選ぶ（履歴なし。局面だけを経路とする）],
//   処理: [1: 局面だけを経路として search_with_history に委譲する],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult PureTabuSearchEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    return search_with_history(position, limits, std::span<const shogi::Position>(&position, 1));
}

// {
//   責務: [history_aware: 履歴つき探索を実装しているかを返す],
//   戻り値: [aware: 常に true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool PureTabuSearchEngine::history_aware() const {
    return true;
}

// {
//   責務: [search: 履歴つきの探索要求を処理し、履歴の千日手・連続王手を評価に使う],
//   処理: [1: 履歴が空、または末尾が探索対象と一致しなければ拒否する] [2: search_with_history に委譲する],
//   引数: [request: 局面・制限・履歴をまとめた要求],
//   戻り値: [result: 探索結果（合法手・評価値・ノード数・深さ・説明）],
//   副作用: [なし（履歴と局面は変更しない）],
//   エラー: [std::invalid_argument: 履歴が空、または履歴の末尾が request.position と一致しない]
// }
shogi::SearchResult PureTabuSearchEngine::search(const shogi::SearchRequest& request) {
    if (request.history.positions.empty() ||
        !shogi::detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_with_history(request.position, request.limits, request.history.positions);
}

// {
//   責務: [search_with_history: 履歴を根からの経路として根手をTabu Searchで選ぶ本体],
//   処理: [1: 合法手を生成する] [2: 深さ・ノード上限・時間上限・停止条件を決める] [3: 各根手を履歴つきminimaxで予算付きに評価する]
//   [4: run_tabu_searchで最良を得る] [5: 評価が無ければ最初の合法手を返す（合法fallback）],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限] [history: 初期局面から position までの局面列（末尾は position）],
//   戻り値: [result: 合法手・評価値・ノード数・実深度・説明],
//   副作用: [なし（局面と履歴は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult PureTabuSearchEngine::search_with_history(const shogi::Position& position,
                                                              const shogi::SearchLimits& limits,
                                                              std::span<const shogi::Position> history) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_tabu_search no_legal_moves";
        return out;
    }

    const DepthChoice depth_choice = resolve_depth(limits.depth_limit, options_.minimax_depth);
    const int depth = depth_choice.depth;
    SearchBudget budget;
    budget.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::MaterialEvaluator evaluator;

    TabuConfig config;
    config.seed = options_.seed;
    config.neighborhood_size = options_.neighborhood_size;
    config.tenure = options_.tenure;
    config.max_iterations = options_.max_iterations;
    config.aspiration_on_best_update = options_.aspiration_on_best_update;

    // 経路の初期値は履歴（末尾は根の局面）。根手を積んで評価し、戻ってから外す
    std::vector<shogi::Position> path(history.begin(), history.end());
    if (path.empty()) {
        path.push_back(position);
    }

    // 根手の評価。子の手番側の値を符号反転して根手の手番側の値にする
    const RootScorer scorer = [&](std::size_t index) -> std::optional<int> {
        const shogi::Position child = position.after_move(root_moves[index]);
        path.push_back(child);
        const int value = -negamax(child, depth - 1, 1, evaluator, budget, path);
        path.pop_back();
        if (budget.exhausted) {
            return std::nullopt;
        }
        return value;
    };
    // 反復の先頭で時間上限を確かめる（評価済みの候補だけの反復でも時間を見る）
    const StopCheck should_stop = [&budget]() -> bool {
        return budget.deadline && std::chrono::steady_clock::now() >= *budget.deadline;
    };

    const TabuResult result = run_tabu_search(root_moves.size(), config, scorer, should_stop);
    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    if (result.best_index) {
        out.best_move = root_moves[*result.best_index];
        out.score_cp = result.best_score;
        out.info =
            make_info(options_, result, result.stop == StopReason::BudgetExhausted, false, depth, depth_choice.note);
    } else {
        // 評価が1つも終わらなかった時は、合法手の先頭を返す（合法fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info =
            make_info(options_, result, result.stop == StopReason::BudgetExhausted, true, depth, depth_choice.note);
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
