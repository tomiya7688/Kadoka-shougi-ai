#include "kadoka/pure_knn/knn_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::pure_knn {

namespace {

// 4 回出現の千日手には少なくとも 13 局面が要る（flat monte carlo と同じ判定条件）
constexpr std::size_t kRepetitionMinHistory = 13;

/*
{
  "責務": { "elapsed_over": "開始からの経過が時間上限に達したかを返す" },
  "引数": {
    "started": "探索の開始時刻",
    "time_limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限に達していれば true" },
  "副作用": { "なし": "時刻を読むだけ" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point started,
                  const std::optional<std::chrono::milliseconds>& time_limit) {
    return time_limit && std::chrono::steady_clock::now() - started >= *time_limit;
}

/*
{
  "責務": { "terminal_root_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。勝ちは +1、負けは -1、引き分けは 0" }
}
*/
double terminal_root_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : -1.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "repetition_root_reward": "Core の千日手判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "通常の千日手（Draw）と None は 0",
    "先手の連続王手の反則なら、先手が根ならば -1、後手が根ならば +1",
    "後手の連続王手の反則なら、後手が根ならば -1、先手が根ならば +1"
  ],
  "引数": {
    "status": "Core の千日手判定の結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬" }
}
*/
double repetition_root_reward(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
    case RepetitionStatus::Draw:
        return 0.0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -1.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "static_root_value": "固定の駒価値評価（MaterialEvaluator）を根視点の [-1,1] へ写す" },
  "処理": [
    "手番側視点の評価値を、根視点へ符号を合わせる",
    "scale_cp で割り、[-1,1] の範囲に丸める"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "根局面の手番",
    "scale_cp": "換算の除数（1 以上であること）"
  },
  "戻り値": { "value": "根視点の固定評価値。[-1,1]" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
double static_root_value(const Position& position, Color root, std::int32_t scale_cp) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const double mover_view = static_cast<double>(evaluator.evaluate(position));
    const double root_view = position.side_to_move() == root ? mover_view : -mover_view;
    return std::clamp(root_view / static_cast<double>(scale_cp), -1.0, 1.0);
}

/*
{
  "責務": { "successor_root_reward": "合法後継 1 手を評価し、根の手番から見た報酬 [-1,1] を返す" },
  "処理": [
    "終局は Core の終端判定を優先して報酬を決める",
    "千日手は 13 局面以上の履歴で Core の判定を使う",
    "索引があり予測が得られれば、その予測値を後継の手番視点とみなして根視点へ写す",
    "索引が無い、または除外後に空なら静的評価へ fallback する"
  ],
  "引数": {
    "next": "評価する後継局面",
    "chain": "根から後継までの実対局の履歴（末尾が next）",
    "root": "根局面の手番",
    "index": "予測器。nullptr なら静的評価のみ",
    "feature": "特徴関数。index が非 nullptr の時に使う",
    "scale_cp": "静的評価の換算除数"
  },
  "戻り値": { "reward": "根の手番から見た報酬 [-1,1]" },
  "副作用": { "なし": "局面と履歴は変更しない" },
  "エラー": { "std::invalid_argument": "予測器の次元と特徴の次元が不一致の時（KnnPredictor が送出する）" }
}
*/
double successor_root_reward(const Position& next, const std::vector<Position>& chain, Color root,
                             const KnnPredictor* index, const KnnFeatureFunction& feature, std::int32_t scale_cp) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(next);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_root_reward(terminal, root);
    }
    if (chain.size() >= kRepetitionMinHistory) {
        const RepetitionResult repetition = adjudicate_repetition(chain);
        if (repetition.status != RepetitionStatus::None) {
            return repetition_root_reward(repetition.status, root);
        }
    }
    if (index != nullptr) {
        const KnnPrediction prediction = index->predict(feature(next));
        if (prediction.has_index) {
            // 予測値は後継の手番視点。根の手番と違えば符号を反転して根視点へ写す
            return next.side_to_move() == root ? prediction.value : -prediction.value;
        }
    }
    return static_root_value(next, root, scale_cp);
}

/*
{
  "責務": { "run_knn": "合法後継ごとに予測を行い、根視点の報酬が最大の手を選ぶ探索本体" },
  "処理": [
    "履歴が空、または末尾が局面と違えば例外。scale_cp が 1 未満なら例外",
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "各合法手の静的評価を求め、最大の手を開始時点の fallback として確保する",
    "合法手の順に後継を評価する。各評価の前に中断旗・時間上限・node 上限を確かめる",
    "評価済みの手は予測値、未評価の手は静的評価で比べ、最大の手を選ぶ。同点は合法手の先頭"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は評価する後継の上限",
    "config": "近傍予測と換算の設定",
    "index": "予測器。nullptr なら静的評価のみ",
    "feature": "特徴関数",
    "cancel": "中断旗"
  },
  "戻り値": { "result": "探索結果。info に停止理由（complete・cancel・time_limit・node_limit・terminal・no_legal_moves）を書く" },
  "副作用": { "なし": "局面と履歴は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または scale_cp が 1 未満" }
}
*/
SearchResult run_knn(const Position& position, std::span<const Position> history, const SearchLimits& limits,
                     const KnnEngineConfig& config, const KnnPredictor* index, const KnnFeatureFunction& feature,
                     const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("knn score_scale_cp must be at least 1");
    }
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_knn stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_knn stop=no_legal_moves";
        return result;
    }

    const Color root = position.side_to_move();
    const std::size_t arm_count = moves.size();
    // 開始時点の静的最善手を fallback として確保する。評価が 1 回も終わらなくてもこの手を返す
    std::vector<double> static_values(arm_count, 0.0);
    std::size_t fallback = 0;
    for (std::size_t index_of_move = 0; index_of_move < arm_count; ++index_of_move) {
        static_values[index_of_move] =
            static_root_value(position.after_move(moves[index_of_move]), root, config.score_scale_cp);
        if (index_of_move == 0 || static_values[index_of_move] > static_values[fallback]) {
            fallback = index_of_move;
        }
    }
    result.best_move = moves[fallback];

    std::vector<Position> chain(history.begin(), history.end());
    std::vector<double> values(arm_count, 0.0);
    std::vector<bool> evaluated(arm_count, false);
    std::uint64_t evaluated_count = 0;
    std::string stop = "complete";
    for (std::size_t arm = 0; arm < arm_count; ++arm) {
        if (cancel.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        if (limits.node_limit && evaluated_count >= *limits.node_limit) {
            stop = "node_limit";
            break;
        }
        Position next = position.after_move(moves[arm]);
        chain.push_back(next);
        values[arm] = successor_root_reward(next, chain, root, index, feature, config.score_scale_cp);
        chain.pop_back();
        evaluated[arm] = true;
        evaluated_count += 1;
    }

    // 評価済みは予測値、未評価は静的評価で比べる。同点は合法手の先頭
    const auto score_of = [&](std::size_t arm) { return evaluated[arm] ? values[arm] : static_values[arm]; };
    std::size_t best = 0;
    for (std::size_t arm = 1; arm < arm_count; ++arm) {
        if (score_of(arm) > score_of(best)) {
            best = arm;
        }
    }
    result.best_move = moves[best];
    result.score_cp =
        static_cast<std::int32_t>(std::lround(score_of(best) * static_cast<double>(config.score_scale_cp)));
    result.nodes = evaluated_count;
    result.depth = 1;
    result.info = "pure_knn stop=" + stop + " evaluated=" + std::to_string(evaluated_count) +
                  " arms=" + std::to_string(arm_count) + " k=" + std::to_string(config.knn.k) +
                  " index=" + (index != nullptr ? std::to_string(index->size()) : std::string("none"));
    return result;
}

} // namespace

/*
{
  "責務": { "KnnEngine": "索引・特徴関数・設定を受けて Engine を作る" },
  "引数": {
    "index": "訓練データで構築した予測器。nullptr なら静的評価のみ",
    "feature": "特徴関数。index があるときは必須",
    "config": "近傍予測と換算の設定"
  },
  "副作用": { "なし": "引数は所有権として取り込む（index は共有）" },
  "エラー": { "std::invalid_argument": "score_scale_cp が 1 未満、または index があるのに feature が空" }
}
*/
KnnEngine::KnnEngine(std::shared_ptr<const KnnPredictor> index, KnnFeatureFunction feature, KnnEngineConfig config)
    : index_(std::move(index)), feature_(std::move(feature)), config_(config) {
    if (config_.score_scale_cp < 1) {
        throw std::invalid_argument("knn score_scale_cp must be at least 1");
    }
    if (index_ && !feature_) {
        throw std::invalid_argument("knn feature function is required when an index is given");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_knn" }
}
*/
std::string KnnEngine::name() const {
    return "pure_knn";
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
SearchResult KnnEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "千日手判定に履歴を使うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool KnnEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、千日手判定へ実対局の履歴を渡す" },
  "処理": [ "探索本体（run_knn）へ局面・上限・履歴・索引・中断旗を渡す" ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult KnnEngine::search(const SearchRequest& request) {
    return run_knn(request.position, request.history.positions, request.limits, config_, index_.get(), feature_,
                   cancel_);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void KnnEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void KnnEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool KnnEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::shogi::pure_knn
