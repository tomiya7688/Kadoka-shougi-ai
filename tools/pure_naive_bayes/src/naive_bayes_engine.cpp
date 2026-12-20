#include "kadoka/naive_bayes/naive_bayes_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::naive_bayes {

namespace {

// 事後の勝ち確率 0.5 を評価値 0 として扱うための基準値
constexpr double kNeutralMean = 0.5;

// 千日手の判定に必要な最小の履歴長。同一局面 4 回には少なくとも 13 局面が要る
constexpr std::size_t kMinRepetitionHistory = 13;

/*
{
  "責務": { "root_reward": "後継局面の終端判定を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら 1、そうでなければ 0",
    "敗者があれば、敗者が根の手番なら 0、そうでなければ 1",
    "どちらも無ければ 0.5"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬" }
}
*/
double root_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : 0.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? 0.0 : 1.0;
    }
    return kNeutralMean;
}

/*
{
  "責務": { "repetition_reward": "千日手の判定結果を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "連続王手の千日手は、反則側が根の手番なら 0、相手なら 1",
    "通常の千日手は 0.5",
    "千日手でなければ空を返す"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。千日手でなければ空" }
}
*/
std::optional<double> repetition_reward(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return kNeutralMean;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? 0.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? 0.0 : 1.0;
    }
    return std::nullopt;
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "探索を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point start, const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - start >= *limit;
}

/*
{
  "責務": { "evaluate_child": "根の手を指した後の局面を、根の手番から見た勝ち確率に変換して評価する" },
  "処理": [
    "後継が終局なら Core の終端判定から報酬を作る",
    "履歴に後継を足して千日手なら、Core の千日手判定から報酬を作る",
    "それ以外は後継の手番側の勝ち確率を Naive Bayes で求め、根の視点へ反転する"
  ],
  "引数": {
    "model": "対局中に固定した学習済みモデル",
    "child": "根の手を指した後の局面",
    "root": "根局面の手番",
    "history": "根局面までの履歴。末尾は根局面。この関数では一時的に後継を足し、戻す"
  },
  "戻り値": { "value": "根の手番から見た勝ち確率 [0,1]" },
  "副作用": { "history": "一時的に後継を末尾へ足すが、戻り値を返す前に取り除く" }
}
*/
double evaluate_child(const NaiveBayesModel& model, const Position& child, Color root, std::vector<Position>& history) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return root_reward(terminal, root);
    }
    history.push_back(child);
    std::optional<double> repeated;
    if (history.size() >= kMinRepetitionHistory) {
        repeated = repetition_reward(adjudicate_repetition(history).status, root);
    }
    history.pop_back();
    if (repeated) {
        return *repeated;
    }
    // 後継の手番は根の相手。相手の勝ち確率を 1 から引いて根の勝ち確率にする
    const double opponent_win = model.win_probability(extract_features(child));
    return 1.0 - opponent_win;
}

} // namespace

/*
{
  "責務": { "NaiveBayesEngine": "設定から自己生成学習を行い、Engine を作る" },
  "引数": { "config": "学習と予算の設定" }
}
*/
NaiveBayesEngine::NaiveBayesEngine(NaiveBayesEngineConfig config)
    : config_(config), model_(std::make_shared<const NaiveBayesModel>(train_naive_bayes(config.training))) {}

/*
{
  "責務": { "NaiveBayesEngine": "学習済みモデルを受けて Engine を作る（学習を行わない）" },
  "引数": {
    "model": "対局中に固定するモデル。空にはできない",
    "config": "予算の設定"
  },
  "エラー": { "std::invalid_argument": "model が空" }
}
*/
NaiveBayesEngine::NaiveBayesEngine(std::shared_ptr<const NaiveBayesModel> model, NaiveBayesEngineConfig config)
    : config_(config), model_(std::move(model)) {
    if (!model_) {
        throw std::invalid_argument("naive bayes engine requires a model");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_naive_bayes" }
}
*/
std::string NaiveBayesEngine::name() const {
    return "pure_naive_bayes";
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
SearchResult NaiveBayesEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return search_with_history(position, limits, std::span<const Position>(single, 1));
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool NaiveBayesEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、後継の千日手判定へ実対局の履歴を渡す" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ std::invalid_argument を投げる",
    "探索本体へ履歴を渡す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult NaiveBayesEngine::search(const SearchRequest& request) {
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
void NaiveBayesEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void NaiveBayesEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool NaiveBayesEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "model": "対局中に固定しているモデルを返す" },
  "戻り値": { "model": "学習済みモデルへの参照" }
}
*/
const NaiveBayesModel& NaiveBayesEngine::model() const noexcept {
    return *model_;
}

/*
{
  "責務": { "search_with_history": "合法後継を Naive Bayes で評価し、根の勝ち確率が最大の合法手を返す探索本体" },
  "処理": [
    "根の終端判定が終端なら指さずに返す",
    "合法手を列挙し、先頭を fallback として確保する",
    "合法手を列挙順に、中断・時間上限・node 上限を確かめてから評価する",
    "評価を終えた手のうち根の勝ち確率が最大の手を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。depth_limit は使わない",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" },
  "補足": ["評価の途中で中断された手は、勝ち確率を比べる候補に入れない"]
}
*/
SearchResult NaiveBayesEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history) {
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_naive_bayes stop=terminal";
        return result;
    }

    // 合法手は Core の列挙だけを使い、先頭を fallback として最初に確保する
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_naive_bayes stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    result.depth = 1;

    // node_limit が無ければ既定の評価数を上限にし、探索を必ず終わらせる
    const std::uint64_t node_budget = limits.node_limit.value_or(config_.default_node_limit);
    const Color root = position.side_to_move();
    std::vector<Position> work(history.begin(), history.end());

    std::optional<std::size_t> best_index;
    double best_value = -1.0;
    std::uint64_t evaluated = 0;
    std::string stop = "exhausted";
    for (std::size_t index = 0; index < moves.size(); ++index) {
        // 各手の評価の前に、中断旗と時間上限と node 上限を確かめる
        if (cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        if (evaluated >= node_budget) {
            stop = "node_limit";
            break;
        }
        const Position child = position.after_move(moves[index]);
        const double value = evaluate_child(*model_, child, root, work);
        ++evaluated;
        // 同点は列挙順が早い手を残す
        if (!best_index || value > best_value) {
            best_index = index;
            best_value = value;
        }
    }

    if (best_index) {
        result.best_move = moves[*best_index];
        result.score_cp = static_cast<std::int32_t>(
            std::lround((best_value - kNeutralMean) * 2.0 * static_cast<double>(config_.score_scale_cp)));
    }
    result.nodes = evaluated;
    result.info = "pure_naive_bayes stop=" + stop + " evaluated=" + std::to_string(evaluated) +
                  " total=" + std::to_string(moves.size());
    return result;
}

} // namespace kadoka::shogi::naive_bayes
