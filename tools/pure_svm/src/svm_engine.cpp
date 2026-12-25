#include "kadoka/svm/svm_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/svm/svm_features.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::svm {

namespace {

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
  "責務": { "terminal_root_value": "後継の終局判定を、根の手番から見た評価値に変換する" },
  "処理": [
    "勝者が根の手番なら +terminal_value、相手なら -terminal_value",
    "敗者が根の手番なら -terminal_value、相手なら +terminal_value",
    "勝敗の無い終局は 0"
  ],
  "引数": {
    "terminal": "Core の終局判定結果（絶対の先後で表す）",
    "root": "根局面の手番",
    "terminal_value": "勝敗確定の絶対値"
  },
  "戻り値": { "value": "根の手番から見た評価値" }
}
*/
double terminal_root_value(const TerminalPositionResult& terminal, Color root, double terminal_value) {
    if (terminal.winner) {
        return *terminal.winner == root ? terminal_value : -terminal_value;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -terminal_value : terminal_value;
    }
    return 0.0;
}

/*
{
  "責務": { "repetition_root_value": "千日手の判定結果を、根の手番から見た評価値に変換する" },
  "処理": [
    "通常の千日手は 0",
    "連続王手の千日手は、反則側が根の手番なら -terminal_value、相手なら +terminal_value"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "root": "根局面の手番",
    "terminal_value": "勝敗確定の絶対値"
  },
  "戻り値": { "value": "根の手番から見た評価値。千日手でなければ空" }
}
*/
std::optional<double> repetition_root_value(RepetitionStatus status, Color root, double terminal_value) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0.0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -terminal_value : terminal_value;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -terminal_value : terminal_value;
    }
    return std::nullopt;
}

/*
{
  "責務": { "successor_root_value": "根の合法手の後継を、根の手番から見た評価値へ写す" },
  "処理": [
    "後継が終局なら Core の終局判定から勝敗値を返す",
    "千日手が成立すれば Core の千日手判定から値を返す（履歴が 13 局面未満なら判定を省く）",
    "それ以外は後継の盤面特徴を推論し、後継の手番視点の値の符号を反転して返す"
  ],
  "引数": {
    "path": "根の手を指した後までの局面履歴。末尾が後継。呼び出し中に一時的に使う作業列",
    "root": "根局面の手番",
    "model": "固定した学習済みモデル",
    "terminal_value": "勝敗確定の絶対値"
  },
  "戻り値": { "value": "根の手番から見た評価値" },
  "副作用": { "状態": "なし。path は呼び出し前と同じ内容に戻す" }
}
*/
double successor_root_value(std::vector<Position>& path, Color root, const SvmModel& model, double terminal_value) {
    const Position& successor = path.back();
    const TerminalPositionResult terminal = adjudicate_terminal_position(successor);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_root_value(terminal, root, terminal_value);
    }
    if (path.size() >= 13) { // 仮の値（#479）: 千日手判定を省く下限の局面数
        const std::optional<double> repeated =
            repetition_root_value(adjudicate_repetition(path).status, root, terminal_value);
        if (repeated) {
            return *repeated;
        }
    }
    return -model.predict(extract_board_features(successor));
}

/*
{
  "責務": { "to_cp": "根視点の評価値を cp へ写し、int32 の範囲に収める" },
  "引数": {
    "value": "根視点の評価値",
    "scale_cp": "評価値 1 を何 cp に写すか"
  },
  "戻り値": { "cp": "写した cp。範囲外は int32 の上限または下限に丸める" }
}
*/
std::int32_t to_cp(double value, std::int32_t scale_cp) {
    const double scaled = std::round(value * static_cast<double>(scale_cp));
    const double low = static_cast<double>(std::numeric_limits<std::int32_t>::min());
    const double high = static_cast<double>(std::numeric_limits<std::int32_t>::max());
    return static_cast<std::int32_t>(std::clamp(scaled, low, high));
}

} // namespace

/*
{
  "責務": { "SvmEngine": "学習済みモデルと設定を受けて Engine を作る" },
  "引数": {
    "model": "固定する学習済みモデル",
    "config": "評価値の写し方"
  },
  "副作用": { "状態": "モデルと設定を保持する" }
}
*/
SvmEngine::SvmEngine(SvmModel model, SvmEngineConfig config) : model_(std::move(model)), config_(config) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_svm" }
}
*/
std::string SvmEngine::name() const {
    return "pure_svm";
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
SearchResult SvmEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return search_with_history(position, limits, std::span<const Position>(single, 1));
}

/*
{
  "責務": { "history_aware": "千日手判定に履歴を使うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool SvmEngine::history_aware() const {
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
SearchResult SvmEngine::search(const SearchRequest& request) {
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
void SvmEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void SvmEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool SvmEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "search_with_history": "各合法手の後継を評価し、評価の完了した手のうち根視点の値が最大の手を返す探索本体" },
  "処理": [
    "根が終局なら指さずに理由を info へ書く",
    "合法手を列挙し、先頭を fallback として確保する",
    "手ごとに中断旗・時間上限・node 上限を確かめ、後継を評価する",
    "評価済みの手のうち根視点の値が最大の手を選ぶ。同値なら先に列挙された手を選ぶ",
    "評価済みの手が無ければ fallback を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。depth_limit は使わない",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "result": "best_move は評価済みの合法手。nodes は評価した後継の数。score_cp は根視点の評価値。info は停止理由" },
  "副作用": { "状態": "なし" },
  "補足": ["評価の途中で中断されても、評価が完了した手だけから選ぶ（#479）"]
}
*/
SearchResult SvmEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                            std::span<const Position> history) {
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();

    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_svm stop=terminal";
        return result;
    }

    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_svm stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    result.depth = 1;

    const Color root = position.side_to_move();
    std::vector<Position> path(history.begin(), history.end());
    path.reserve(history.size() + 1);

    std::optional<std::size_t> best_index;
    double best_value = 0.0;
    std::uint64_t evaluated = 0;
    std::string stop = "complete";

    for (std::size_t index = 0; index < moves.size(); ++index) {
        if (cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        if (limits.node_limit && evaluated >= *limits.node_limit) {
            stop = "node_limit";
            break;
        }
        path.push_back(position.after_move(moves[index]));
        const double value = successor_root_value(path, root, model_, config_.terminal_value);
        path.pop_back();
        ++evaluated;
        if (!best_index || value > best_value) {
            best_index = index;
            best_value = value;
        }
    }

    if (best_index) {
        result.best_move = moves[*best_index];
        result.score_cp = to_cp(best_value, config_.score_scale_cp);
    }
    result.nodes = evaluated;
    result.info =
        "pure_svm stop=" + stop + " evaluated=" + std::to_string(evaluated) + "/" + std::to_string(moves.size());
    return result;
}

} // namespace kadoka::shogi::svm
