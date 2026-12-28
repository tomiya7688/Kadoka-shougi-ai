#include "kadoka/tabu/pure_tabu_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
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

// 深さの上限（暫定値 #542）。深さ制限がこれを超える時は上限に丸める
constexpr unsigned kMaxTabuDepth = 8;

// {
//   責務: [SearchBudget: 1回の根手探索で使うノード数と時間の上限を保持する],
//   フィールド: [node_limit: ノード数の上限] [nodes: 使ったノード数] [deadline: 時間上限の時刻（空なら時間制限なし）]
//   [exhausted: 上限に達したか] [timed_out: 上限に達したのが時間上限か（falseならノード上限）]
// }
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
    bool timed_out = false;
};

// {
//   責務: [repetition_value: 履歴の末尾の局面が千日手・連続王手で終局するなら、手番側の視点の終局値を返す],
//   処理: [1: adjudicate_repetition で千日手の状態を求める] [2: 引き分けは0、反則側の敗けは詰み点の負値、勝ちは正値にする]
//   [3: 終局でなければ空を返す],
//   引数: [history: 初期局面から末尾までの局面列] [mover: 末尾の局面の手番] [ply: 根からの手数（勝敗の距離に使う）],
//   戻り値: [value: 手番側の視点の終局値。終局でなければ空],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<int> repetition_value(std::span<const shogi::Position> history, shogi::Color mover, int ply) {
    const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(history);
    switch (repetition.status) {
    case shogi::RepetitionStatus::None:
        return std::nullopt;
    case shogi::RepetitionStatus::Draw:
        return 0;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        return mover == shogi::Color::Black ? -alpha_beta::kMateScore + ply : alpha_beta::kMateScore - ply;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        return mover == shogi::Color::White ? -alpha_beta::kMateScore + ply : alpha_beta::kMateScore - ply;
    }
    return std::nullopt;
}

// {
//   責務: [negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）。千日手と連続王手を履歴で判定する],
//   処理: [1: 上限に達していれば打ち切る] [2: ノードを数える] [3: 履歴で終局（千日手・連続王手）なら終局値を返す]
//   [4: 合法手が無ければ詰み点] [5: 深さ0なら評価関数の値] [6: 子を履歴に積んで値の最大を返す（戻る時に履歴を戻す）],
//   引数: [position: 局面（履歴の末尾と一致する）] [depth: 残りの深さ] [ply: 根からの手数] [evaluator: 評価関数]
//   [budget: 探索の予算] [history: 根から position までの局面列（千日手判定に使う。書き換えて戻す）],
//   戻り値: [score: 手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted を見る],
//   副作用: [budget.nodes と budget.exhausted を書き換える] [history は一時的に伸ばすが呼び出し後は元に戻す],
//   エラー: [なし]
// }
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget, std::vector<shogi::Position>& history) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    // 1ノードは合法手生成を含み時刻の取得より十分に重いので、毎ノード確かめて超過を抑える（#542）
    if (budget.deadline && std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        budget.timed_out = true;
        return 0;
    }

    // 千日手と連続王手は履歴で判定する（Core の共通ルール）。終局なら手番側の視点の値を返す
    if (const auto repetition = repetition_value(history, position.side_to_move(), ply)) {
        return *repetition;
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
        const shogi::Position child = position.after_move(move);
        history.push_back(child);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget, history);
        history.pop_back();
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
//   引数: [options: 探索の設定] [result: Tabu Searchの結果] [stop: 停止理由のラベル（iteration_limit・time_limit・node_limit）]
//   [fallback: 合法fallbackを返したか] [depth: 実際に使った根手評価の深さ（#542）],
//   戻り値: [info: 1行の説明],
//   処理: [1: 合法fallbackなら fallback と書く] [2: 方法・設定・深さ・反復数・評価数・停止理由を連結する]
// }
std::string make_info(const PureTabuOptions& options, const TabuResult& result, const std::string& stop_label,
                      bool fallback, int depth) {
    const std::string stop = fallback ? std::string("fallback") : stop_label;
    const char* method = options.method == SearchMethod::IndexTabu        ? "index"
                         : options.method == SearchMethod::StructuredTabu ? "structured"
                                                                          : "random";
    return std::string("pure_tabu_search method=") + method + " seed=" + std::to_string(options.seed) +
           " tenure=" + std::to_string(options.tenure) + " neighborhood=" + std::to_string(options.neighborhood_size) +
           " depth=" + std::to_string(depth) + " iterations=" + std::to_string(result.iterations) +
           " evaluations=" + std::to_string(result.evaluations) + " stop=" + stop;
}

// {
//   責務: [move_attributes: 合法手を構造的近傍で使う属性にする],
//   引数: [move: 合法手],
//   戻り値: [attributes: 移動元（打つ手は81+駒種）・移動先・成り],
//   処理: [1: 升を0から80の番号にする]
// }
CandidateAttributes move_attributes(const shogi::Move& move) {
    const auto square = [](shogi::Square value) { return (value.rank - 1) * 9 + (value.file - 1); };
    const int origin = move.from ? square(*move.from) : 81 + static_cast<int>(move.drop_piece);
    return CandidateAttributes{origin, square(move.to), move.promote};
}

// {
//   責務: [resolve_depth: 深さ制限を探索に使う深さへ安全に変換する（制限なし・0は既定値、上限超えは上限へ丸める）],
//   処理: [1: 制限が無ければ既定の深さを使う] [2: 0なら既定の深さを使う] [3: kMaxTabuDepth を超えたら上限に丸める],
//   引数: [limit: 深さ制限（空なら制限なし）] [fallback_depth: 既定の深さ],
//   戻り値: [depth: 1以上 kMaxTabuDepth 以下の深さ],
//   副作用: [なし],
//   エラー: [なし（不正な制限は既定値に置き換える）]
// }
int resolve_depth(std::optional<unsigned> limit, int fallback_depth) {
    if (!limit || *limit == 0) {
        return fallback_depth;
    }
    // unsigned のまま上限と比べてから int へ変換する（大きな値で負にならないようにする）
    return static_cast<int>(std::min(*limit, kMaxTabuDepth));
}

} // namespace

// {
//   責務: [PureTabuSearchEngine: 探索の設定を保持して探索器を作る],
//   引数: [options: 探索の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [neighborhood_size が0、minimax_depth が1未満、default_node_limit が1未満ならinvalid_argument]
// }
PureTabuSearchEngine::PureTabuSearchEngine(PureTabuOptions options) : options_(options) {
    if (options_.neighborhood_size == 0) {
        throw std::invalid_argument("neighborhood_size must be at least 1");
    }
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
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
//   責務: [search: 局面の根手をTabu Searchで選ぶ（履歴は局面1つだけとして扱う）],
//   処理: [1: 局面だけの履歴で analyze を呼ぶ],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult PureTabuSearchEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::vector<shogi::Position> history{position};
    return analyze(position, limits, history).search;
}

// {
//   責務: [search: 履歴つきの要求を受けて、履歴で千日手と連続王手を判定しながら根手を選ぶ],
//   処理: [1: analyze に局面・制限・履歴を渡す],
//   引数: [request: 局面・制限・履歴をまとめた要求],
//   戻り値: [result: 探索の結果],
//   副作用: [なし],
//   エラー: [履歴が空、または末尾が局面と一致しない時は std::invalid_argument]
// }
shogi::SearchResult PureTabuSearchEngine::search(const shogi::SearchRequest& request) {
    return analyze(request.position, request.limits, request.history.positions).search;
}

// {
//   責務: [history_aware: 履歴を使う探索を実装しているかを返す],
//   戻り値: [aware: 千日手と連続王手を履歴で判定するため true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool PureTabuSearchEngine::history_aware() const {
    return true;
}

// {
//   責務: [analyze: 履歴を根から積みながら根手を評価し、設定の方法で最良の根手を選ぶ],
//   処理: [1: 履歴を検査する] [2: 合法手を生成する] [3: 深さ制限を安全に変換する]
//   [4: 各根手の固定深さminimax評価を予算付きで行う（千日手は履歴で判定）] [5: 方法ごとの選択を実行する]
//   [6: 評価が無ければ最初の合法手を返し、深さは0と報告する],
//   引数: [position: 探索する局面] [limits: 探索の制限] [history: 初期局面から position までの局面列（末尾は position と一致）],
//   戻り値: [analysis: 探索結果・選択の記録・根手の評価値],
//   副作用: [なし（局面と履歴は変更しない）],
//   エラー: [履歴が空、または末尾が局面と一致しない時は std::invalid_argument]
// }
TabuAnalysis PureTabuSearchEngine::analyze(const shogi::Position& position, const shogi::SearchLimits& limits,
                                           std::span<const shogi::Position> history) const {
    if (history.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    if (!shogi::detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    TabuAnalysis analysis;
    shogi::SearchResult& out = analysis.search;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_tabu_search no_legal_moves";
        analysis.tabu.stop = StopReason::NoCandidates;
        return analysis;
    }
    analysis.root_scores.resize(root_moves.size());

    const int depth = resolve_depth(limits.depth_limit, options_.minimax_depth);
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
    config.max_evaluations = options_.max_evaluations;
    config.stagnation_limit = options_.stagnation_limit;
    // 評価済みの候補だけの反復でも時間上限を確かめる（#542）。時間で止めたかを time_stopped に残す
    bool time_stopped = false;
    if (budget.deadline) {
        const auto deadline = *budget.deadline;
        config.time_up = [deadline, &time_stopped]() {
            if (std::chrono::steady_clock::now() >= deadline) {
                time_stopped = true;
                return true;
            }
            return false;
        };
    }

    // 根手の評価。履歴に子を積んで千日手を判定し、子の手番側の値を符号反転して根手の手番側の値にする
    std::vector<shogi::Position> path(history.begin(), history.end());
    const RootScorer scorer = [&](std::size_t index) -> std::optional<int> {
        const shogi::Position child = position.after_move(root_moves[index]);
        path.push_back(child);
        const int value = -negamax(child, depth - 1, 1, evaluator, budget, path);
        path.pop_back();
        if (budget.exhausted) {
            return std::nullopt;
        }
        analysis.root_scores[index] = value;
        return value;
    };

    switch (options_.method) {
    case SearchMethod::IndexTabu:
        analysis.tabu = run_tabu_search(root_moves.size(), config, scorer);
        break;
    case SearchMethod::StructuredTabu: {
        std::vector<CandidateAttributes> attributes;
        for (const auto& move : root_moves) {
            attributes.push_back(move_attributes(move));
        }
        analysis.tabu = run_structured_tabu_search(attributes, config, scorer);
        break;
    }
    case SearchMethod::Random:
        analysis.tabu = run_random_search(root_moves.size(), config, scorer);
        break;
    }
    const TabuResult& result = analysis.tabu;
    out.nodes = budget.nodes;
    // 停止理由: 反復上限・時間上限・ノード上限・評価回数上限を区別する
    std::string stop_label = "iteration_limit";
    if (result.stop == StopReason::BudgetExhausted) {
        stop_label = (time_stopped || budget.timed_out) ? "time_limit"
                     : budget.exhausted                 ? "node_limit"
                                                        : "evaluation_limit";
    }
    if (result.best_index) {
        out.best_move = root_moves[*result.best_index];
        out.score_cp = result.best_score;
        out.depth = static_cast<unsigned>(depth);
        out.info = make_info(options_, result, stop_label, false, depth);
    } else {
        // 評価が1つも終わらなかった時は、合法手の先頭を返す（合法fallback）。実際に評価した深さは0
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.depth = 0;
        out.info = make_info(options_, result, stop_label, true, 0);
    }
    return analysis;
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
    // 千日手・連続王手の履歴判定と時間確認の変更により、v1 から振る舞いが変わったので v2 にする（#542）
    participant.model_version = "v2";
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
