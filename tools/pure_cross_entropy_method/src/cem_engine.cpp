#include "kadoka/cem/cem_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::cem {

namespace {

// 千日手の判定に必要な最小の局面数（同一局面 4 回出現のため）
constexpr std::size_t kMinRepetitionHistory = 13;

/*
{
  "責務": { "MinimaxBudget": "1 回の探索で使う minimax ノード数・時間・中断旗の上限を保持する" },
  "フィールド": {
    "node_limit": "minimax ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻。空なら時間制限なし",
    "cancel": "中断旗への参照",
    "exhausted": "上限・時間・中断のいずれかに達したか"
  },
  "補足": ["exhausted が true の間に得た値は無意味なので捨てる"]
}
*/
struct MinimaxBudget {
    std::uint64_t node_limit{0};
    std::uint64_t nodes{0};
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    const std::atomic<bool>* cancel{nullptr};
    bool exhausted{false};
};

/*
{
  "責務": { "terminal_value": "Core の終端判定を、手番側の視点の評価値にする" },
  "処理": [
    "勝者が手番側なら詰み点から手数を引いた値、敗者が手番側なら負の詰み点に手数を足した値",
    "勝敗が無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（絶対の先後で表す）",
    "side": "手番側",
    "ply": "根からの手数"
  },
  "戻り値": { "value": "手番側の視点の評価値" }
}
*/
int terminal_value(const TerminalPositionResult& terminal, Color side, int ply) {
    if (terminal.winner) {
        return *terminal.winner == side ? alpha_beta::kMateScore - ply : -alpha_beta::kMateScore + ply;
    }
    if (terminal.loser) {
        return *terminal.loser == side ? -alpha_beta::kMateScore + ply : alpha_beta::kMateScore - ply;
    }
    return 0;
}

/*
{
  "責務": { "repetition_value": "Core の千日手判定を、手番側の視点の評価値にする" },
  "処理": [
    "通常の千日手は 0",
    "連続王手の千日手は、反則側が手番側なら負、相手なら勝ち",
    "千日手でなければ空"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "side": "手番側",
    "ply": "根からの手数"
  },
  "戻り値": { "value": "手番側の視点の評価値。千日手でなければ空" }
}
*/
std::optional<int> repetition_value(RepetitionStatus status, Color side, int ply) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return side == Color::Black ? -alpha_beta::kMateScore + ply : alpha_beta::kMateScore - ply;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return side == Color::White ? -alpha_beta::kMateScore + ply : alpha_beta::kMateScore - ply;
    }
    return std::nullopt;
}

/*
{
  "責務": { "time_is_over": "時間上限を過ぎたかを判定する" },
  "引数": { "deadline": "時間上限の時刻。空なら上限なし" },
  "戻り値": { "over": "上限があり、現在時刻が上限以上なら true" }
}
*/
bool time_is_over(const std::optional<std::chrono::steady_clock::time_point>& deadline) {
    return deadline && std::chrono::steady_clock::now() >= *deadline;
}

/*
{
  "責務": { "negamax": "固定深さの minimax で、path の末尾の局面を手番側の視点で評価する（αβ剪定なし）" },
  "処理": [
    "予算・中断・時間を確かめ、ノードを 1 つ数える",
    "Core の終端判定を最優先し、千日手は履歴つきの Core 判定で決める",
    "深さが 0 なら評価関数の値を返す",
    "各合法手を path へ積んで再帰し、子の値を符号反転した最大を返す"
  ],
  "引数": {
    "path": "局面履歴。末尾が評価する局面。呼び出し中は伸び縮みするが、戻る時は元に戻す",
    "depth": "残りの深さ",
    "ply": "根からの手数",
    "evaluator": "評価関数（対照群と同じ MaterialEvaluator）",
    "budget": "探索の予算"
  },
  "戻り値": { "score": "手番側の視点の評価値。予算切れの時は意味が無いので budget.exhausted を見る" },
  "副作用": { "状態": "budget.nodes と budget.exhausted を書き換え、path を一時的に伸ばして戻す" },
  "エラー": { "std::invalid_argument": "path が空のとき" }
}
*/
int negamax(std::vector<Position>& path, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            MinimaxBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.nodes >= budget.node_limit || (budget.cancel != nullptr && budget.cancel->load()) ||
        time_is_over(budget.deadline)) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;

    // 評価する局面はコピーして持つ。path の伸縮で参照が壊れないようにする
    const Position position = path.back();
    const Color side = position.side_to_move();

    // 終局は Core の判定を最優先する
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_value(terminal, side, ply);
    }
    // 千日手は Core の履歴つき判定を使う。4 回出現には 13 局面が要る
    if (path.size() >= kMinRepetitionHistory) {
        const std::optional<int> repeated = repetition_value(adjudicate_repetition(path).status, side, ply);
        if (repeated) {
            return *repeated;
        }
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }

    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    int best = -alpha_beta::kMateScore - 1;
    for (const Move& move : moves) {
        path.push_back(position.after_move(move));
        const int score = -negamax(path, depth - 1, ply + 1, evaluator, budget);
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

/*
{
  "責務": { "make_info": "探索の統計、停止理由、収束の推移を 1 行の説明にする（収束の推移は #487 の記録）" },
  "引数": {
    "config": "個体の設定",
    "result": "交差エントロピー法の結果（trace を含む）",
    "stop": "停止理由の名前"
  },
  "処理": "trace の各反復を 反復:最良評価値:最大確率:エントロピー の形で「;」区切りに並べ、trace=[...] として末尾に付ける",
  "戻り値": { "info": "1 行の説明" }
}
*/
std::string make_info(const CemEngineConfig& config, const CrossEntropyResult& result, const std::string& stop) {
    std::string trace_text;
    for (const CrossEntropyTrace& row : result.trace) {
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), "%u:%d:%.4f:%.4f", static_cast<unsigned>(row.iteration), row.best_score,
                      row.max_probability, row.entropy);
        if (!trace_text.empty()) {
            trace_text += ';';
        }
        trace_text += buffer;
    }
    return "pure_cross_entropy_method seed=" + std::to_string(config.distribution.seed) +
           " adapt=" + (config.distribution.adapt_distribution ? "1" : "0") +
           " iterations=" + std::to_string(result.iterations) + " draws=" + std::to_string(result.samples) +
           " evaluations=" + std::to_string(result.evaluations) +
           " duplicates=" + std::to_string(result.duplicate_trials) + " stop=" + stop + " trace=[" + trace_text + "]";
}

} // namespace

/*
{
  "責務": { "CrossEntropyMethodEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "予算と分布の設定" },
  "エラー": { "std::invalid_argument": "minimax_depth が 1 未満、default_node_limit が 0、または分布の設定が無効なとき" }
}
*/
CrossEntropyMethodEngine::CrossEntropyMethodEngine(CemEngineConfig config) : config_(config) {
    if (config_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (config_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (const auto reason = validate_cross_entropy_config(config_.distribution, 1)) {
        throw std::invalid_argument(*reason);
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_cross_entropy_method" }
}
*/
std::string CrossEntropyMethodEngine::name() const {
    return "pure_cross_entropy_method";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult CrossEntropyMethodEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return search_with_history(position, limits, std::span<const Position>(single, 1));
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool CrossEntropyMethodEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、minimax の千日手判定へ実対局の履歴を渡す" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ std::invalid_argument を投げる",
    "探索本体へ履歴を渡す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult CrossEntropyMethodEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty() ||
        !detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_with_history(request.position, request.limits, request.history.positions);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void CrossEntropyMethodEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void CrossEntropyMethodEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool CrossEntropyMethodEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "search_with_history": "交差エントロピー法で候補手を評価し、評価値最大の合法手を返す探索本体" },
  "処理": [
    "根の終端判定が終端なら指さずに返す",
    "合法手を列挙し、先頭を fallback として確保する",
    "交差エントロピー法の反復で候補を評価する。各評価の前に中断・時間を確かめ、評価は minimax の予算内で行う",
    "評価値が最大の手を返す。評価が無ければ fallback を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。depth_limit は使わない（#487）",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "result": "探索結果。info に統計と停止理由を書く" },
  "補足": ["打ち切られた評価の値は使わない。重複した候補の再評価は計算量に数えない（#487）"]
}
*/
SearchResult CrossEntropyMethodEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                           std::span<const Position> history) {
    SearchResult result;

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_cross_entropy_method stop=terminal";
        return result;
    }

    // 合法手は Core の列挙だけを使い、先頭を fallback として最初に確保する
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_cross_entropy_method stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    const unsigned depth = static_cast<unsigned>(config_.minimax_depth);
    result.depth = depth;

    MinimaxBudget budget;
    budget.node_limit = limits.node_limit.value_or(config_.default_node_limit);
    budget.cancel = &cancel_;
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::MaterialEvaluator evaluator;
    std::vector<Position> path(history.begin(), history.end());

    // 候補の評価。中断・時間切れ・予算切れなら空を返し、反復を止める
    const ArmScorer scorer = [&](std::size_t arm) -> std::optional<int> {
        if (cancel_requested() || time_is_over(budget.deadline) || budget.exhausted) {
            return std::nullopt;
        }
        path.push_back(position.after_move(moves[arm]));
        const int value = -negamax(path, config_.minimax_depth - 1, 1, evaluator, budget);
        path.pop_back();
        if (budget.exhausted) {
            return std::nullopt;
        }
        return value;
    };

    const CrossEntropyResult outcome = run_cross_entropy(moves.size(), config_.distribution, scorer);
    std::string stop = "iteration_limit";
    if (outcome.stop == CrossEntropyStop::ScorerStopped) {
        if (cancel_requested()) {
            stop = "cancel";
        } else if (time_is_over(budget.deadline)) {
            stop = "time_limit";
        } else {
            stop = "node_limit";
        }
    }
    if (outcome.best_arm) {
        result.best_move = moves[*outcome.best_arm];
        result.score_cp = outcome.best_score;
    }
    result.nodes = budget.nodes;
    result.info = make_info(config_, outcome, stop);
    return result;
}

} // namespace kadoka::shogi::cem
