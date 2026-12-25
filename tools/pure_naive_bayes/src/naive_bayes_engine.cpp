#include "kadoka/naive_bayes/naive_bayes_engine.hpp"

/*
{
  "責務": "学習済み Naive Bayes を Core の合法手列挙と終局判定の上で動かす Engine の実装（Issue #481）",
  "依存": ["kadoka_shogi_core", "kadoka_shogi_pure_naive_bayes"]
}
*/

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::naive_bayes {

namespace {

// 千日手が 4 回出現するには少なくとも 13 局面が必要（thompson と同じ前提）
constexpr std::size_t kMinPliesForRepetition = 13;

/*
{
  "責務": { "terminal_value": "Core の終端判定を、根の手番から見た評価値 [-1,1] に変換する" },
  "処理": [
    "勝者が根の手番なら 1、相手なら -1",
    "敗者が根の手番なら -1、相手なら 1",
    "勝敗が無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（絶対の先後で表す）",
    "root": "根局面の手番"
  },
  "戻り値": { "value": "根の手番から見た評価値" }
}
*/
double terminal_value(const TerminalPositionResult& terminal, Color root) {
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
  "責務": { "repetition_value": "千日手の判定結果を、根の手番から見た評価値 [-1,1] に変換する" },
  "処理": [
    "通常の千日手は 0",
    "連続王手の千日手は、反則側が根の手番なら -1、相手なら 1"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "value": "千日手なら評価値。千日手でなければ空" }
}
*/
std::optional<double> repetition_value(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0.0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -1.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -1.0 : 1.0;
    }
    return std::nullopt;
}

/*
{
  "責務": { "evaluate_child": "根の合法手を指した後の局面を、根の手番から見た評価値へ変換する" },
  "処理": [
    "後継が終端なら Core の終端判定から評価値を作る",
    "履歴に後継を足し、千日手なら Core の判定から評価値を作る（履歴は後で元に戻す）",
    "それ以外は特徴を作って事後確率の勝ち負けの差を取り、手番が相手なので符号を反転する"
  ],
  "引数": {
    "model": "学習済みモデル。手番視点で学習されている",
    "extract": "局面から特徴を作る関数",
    "history": "根の手を指す前までの履歴。関数の中で一時的に伸び縮みする",
    "child": "根の合法手を指した後の局面",
    "root": "根局面の手番"
  },
  "戻り値": { "value": "根の手番から見た評価値 [-1,1]" },
  "副作用": { "history": "一時的に伸ばすが、戻り値を返す前に元へ戻す" },
  "補足": [
    "モデルの結果は後継の手番（根の相手）視点なので、符号を反転して根視点にする（単体試験で確かめる）"
  ]
}
*/
double evaluate_child(const pure_naive_bayes::NaiveBayesModel& model, const FeatureExtractor& extract,
                      std::vector<Position>& history, const Position& child, Color root) {
    // 終局は Core の判定を優先する
    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_value(terminal, root);
    }
    // 千日手は実対局の履歴と後継を合わせて Core の判定を使う
    if (history.size() + 1 >= kMinPliesForRepetition) {
        history.push_back(child);
        const std::optional<double> repeated = repetition_value(adjudicate_repetition(history).status, root);
        history.pop_back();
        if (repeated) {
            return *repeated;
        }
    }
    // モデルは後継の手番（根の相手）視点なので符号を反転して根視点にする
    const pure_naive_bayes::Posterior posterior = model.predict(extract(child));
    return -posterior.value();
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

} // namespace

/*
{
  "責務": { "NaiveBayesEngine": "学習済みモデルと特徴関数を受けて Engine を作る" },
  "処理": ["extract が空なら std::invalid_argument を投げる"],
  "引数": {
    "model": "学習済みモデル",
    "extract": "局面から特徴を作る関数",
    "config": "予算の設定"
  },
  "エラー": { "std::invalid_argument": "extract が空" }
}
*/
NaiveBayesEngine::NaiveBayesEngine(pure_naive_bayes::NaiveBayesModel model, FeatureExtractor extract,
                                   NaiveBayesEngineConfig config)
    : model_(std::move(model)), extract_(std::move(extract)), config_(config) {
    if (!extract_) {
        throw std::invalid_argument("naive bayes feature extractor must not be empty");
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
  "責務": { "search_with_history": "各合法手の後継を Naive Bayes で評価し、評価値が最大の手を返す探索本体" },
  "処理": [
    "根の終端判定が終端なら指さずに返す",
    "合法手を列挙し、先頭を fallback として確保する",
    "合法手を順に評価し、評価の前に node 上限・中断旗・時間上限を確かめる",
    "評価済みの手のうち最大の手を返す。同点は先に評価した手を採る"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。node_limit が無ければ合法手の数を上限にする",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "result": "探索結果。best_move は合法手、nodes は評価した手の数、info は停止理由" },
  "副作用": { "状態": "なし。探索器の内部状態は残さない" }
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

    // node_limit が無ければ合法手の数を上限にし、全手の評価で必ず終わらせる
    const std::uint64_t node_budget = limits.node_limit.value_or(static_cast<std::uint64_t>(moves.size()));
    const Color root = position.side_to_move();
    std::vector<Position> working(history.begin(), history.end());

    std::optional<double> best_value{};
    std::size_t best_index = 0;
    std::uint64_t evaluated = 0;
    std::string stop = "all_moves";
    for (std::size_t index = 0; index < moves.size(); ++index) {
        // 各評価の前に予算・中断旗・時間上限を確かめる
        if (evaluated >= node_budget) {
            stop = "node_limit";
            break;
        }
        if (cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        const Position child = position.after_move(moves[index]);
        const double value = evaluate_child(model_, extract_, working, child, root);
        ++evaluated;
        // 同点は先に評価した手を採る（決定性のため strict に比べる）
        if (!best_value || value > *best_value) {
            best_value = value;
            best_index = index;
        }
    }

    if (best_value) {
        result.best_move = moves[best_index];
        result.score_cp = static_cast<std::int32_t>(std::lround(*best_value * config_.score_scale_cp));
    }
    result.nodes = evaluated;
    result.info = "pure_naive_bayes stop=" + stop + " evaluated=" + std::to_string(evaluated) + "/" +
                  std::to_string(moves.size());
    return result;
}

} // namespace kadoka::shogi::naive_bayes
