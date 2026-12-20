#include "kadoka/random_forest/random_forest_engine.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::random_forest {

namespace {

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;

// held-out に回す対局の割合の分母（対局の識別子を 4 で割った余りが 0 の対局を held-out にする）
constexpr std::uint64_t kHeldoutModulus = 4;

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "探索を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" },
  "副作用": { "なし": "状態を持たない" },
  "エラー": { "なし": "例外を投げない" }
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
  "責務": { "terminal_root_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら +1、そうでなければ -1",
    "勝者が無く敗者があれば、敗者が根の手番なら -1、そうでなければ +1",
    "どちらも無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" },
  "副作用": { "なし": "状態を持たない" },
  "エラー": { "なし": "例外を投げない" },
  "補足": ["勝者と敗者の符号を反転すると報酬も符号が反転する"]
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
    "通常の千日手（Draw）は 0",
    "先手の連続王手の反則なら、先手が根ならば -1、後手が根ならば +1",
    "後手の連続王手の反則なら、後手が根ならば -1、先手が根ならば +1",
    "None は 0 を返す"
  ],
  "引数": {
    "status": "Core の千日手判定の結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬" },
  "副作用": { "なし": "状態を持たない" },
  "エラー": { "なし": "例外を投げない" }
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
  "責務": { "child_root_value": "根の手を指した後の局面を、根視点の報酬 [-1,1] に評価する" },
  "処理": [
    "後継が終端なら Core の終端判定から報酬を作る",
    "履歴が 13 局面以上で Core の千日手判定が成立すれば、千日手の報酬を返す",
    "それ以外は森で予測し、予測は後継の手番（相手）視点なので符号を反転して根視点にする"
  ],
  "引数": {
    "root_position": "根局面",
    "move": "根の合法手",
    "history": "根局面までの実対局の履歴（末尾は根局面）",
    "root": "根局面の手番",
    "model": "学習済みの森"
  },
  "戻り値": { "stats": "根視点の評価値と予測の分散を入れた内訳" },
  "副作用": { "なし": "履歴は複製して使い、引数は変更しない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
RandomForestArmStats child_root_value(const Position& root_position, const Move& move,
                                      std::span<const Position> history, Color root, const RandomForest& model) {
    RandomForestArmStats stats;
    stats.move = move;
    stats.evaluated = true;
    const Position child = root_position.after_move(move);

    // 終局は Core の判定を優先する
    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        stats.mean = terminal_root_reward(terminal, root);
        return stats;
    }

    // 千日手は Core の判定を使う
    std::vector<Position> child_history(history.begin(), history.end());
    child_history.push_back(child);
    if (child_history.size() >= kRepetitionMinHistory) {
        const RepetitionResult repetition = adjudicate_repetition(child_history);
        if (repetition.status != RepetitionStatus::None) {
            stats.mean = repetition_root_reward(repetition.status, root);
            return stats;
        }
    }

    // 森の予測は後継の手番（相手）視点。根視点へ符号を反転し、[-1,1] に丸める
    const ForestPrediction prediction = model.predict(extract_features(child));
    stats.mean = std::clamp(-prediction.mean, -1.0, 1.0);
    stats.variance = prediction.variance;
    return stats;
}

} // namespace

/*
{
  "責務": { "train_default_model": "自己対局データを対局単位で train/held-out に分け、train だけで森を学習する" },
  "処理": [
    "一様ランダム着手の自己対局を作る（seed 付き、外部棋譜なし）",
    "対局の識別子を 4 で割った余りが 0 の対局を held-out にし、他を train にする",
    "train だけで森を学習する",
    "held-out の各局面について予測の平均と教師値の二乗誤差の平均を記録する"
  ],
  "引数": { "config": "学習の設定" },
  "戻り値": { "trained": "森と held-out の予測誤差" },
  "副作用": { "なし": "乱数は config.seed から作り直す" },
  "エラー": { "std::invalid_argument": "学習データが空、trees が 0、min_leaf が 0" }
}
*/
TrainedRandomForest train_default_model(const RandomForestConfig& config) {
    SelfPlayOptions self_play;
    self_play.seed = config.seed;
    self_play.games = config.self_play_games;
    self_play.max_plies = config.self_play_max_plies;
    const std::vector<TrainingSample> samples = generate_self_play_samples(self_play);

    std::vector<TrainingSample> train;
    std::vector<TrainingSample> heldout;
    for (const TrainingSample& sample : samples) {
        if (sample.game_id % kHeldoutModulus == 0) {
            heldout.push_back(sample);
        } else {
            train.push_back(sample);
        }
    }

    ForestTrainOptions options;
    options.seed = config.seed;
    options.trees = config.trees;
    options.max_depth = config.max_depth;
    options.min_leaf = config.min_leaf;
    RandomForest forest = train_random_forest(train, options);

    double squared_error = 0.0;
    for (const TrainingSample& sample : heldout) {
        const double error = forest.predict(sample.features).mean - sample.target;
        squared_error += error * error;
    }
    TrainedRandomForest trained{std::move(forest), 0.0, heldout.size()};
    if (!heldout.empty()) {
        trained.heldout_mse = squared_error / static_cast<double>(heldout.size());
    }
    return trained;
}

/*
{
  "責務": { "run_random_forest": "根の各合法手の後継を森で評価し、評価が完了した手のうち平均値が最大の手を選ぶ探索本体" },
  "処理": [
    "履歴が空、または末尾が局面と違えば例外。scale が 1 未満なら例外",
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "開始時点の合法 fallback として先頭の手を確保する",
    "各手の前に中断旗と時間上限、評価数の上限を確かめ、後継を評価して内訳に入れる",
    "評価が完了した手のうち最大の値の手を返す。同点は先頭の手"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は評価する手の上限（無ければ合法手の数）",
    "model": "学習済みの森",
    "config": "予算と換算の設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由" },
  "副作用": { "なし": "局面・履歴・森は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または score_scale_cp が 1 未満" }
}
*/
RandomForestOutcome run_random_forest(const Position& position, std::span<const Position> history,
                                      const SearchLimits& limits, const RandomForest& model,
                                      const RandomForestConfig& config, const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("random forest score_scale_cp must be at least 1");
    }
    RandomForestOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "pure_random_forest stop=terminal";
        return outcome;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "pure_random_forest stop=no_legal_moves";
        return outcome;
    }

    const Color root = position.side_to_move();
    const std::size_t arm_count = moves.size();
    // 開始時点で合法な fallback を確保する。評価が 1 手も完了しなくても、この手を返す
    outcome.result.best_move = moves.front();
    outcome.arms.reserve(arm_count);
    for (const Move& move : moves) {
        RandomForestArmStats arm;
        arm.move = move;
        outcome.arms.push_back(arm);
    }

    // 評価する手の上限。node_limit が無ければ合法手の数（全部を評価する）
    const std::uint64_t budget = limits.node_limit.value_or(static_cast<std::uint64_t>(arm_count));
    std::uint64_t nodes = 0;
    std::string stop = "all_arms";
    for (std::size_t index = 0; index < arm_count; ++index) {
        if (cancel.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        if (nodes >= budget) {
            stop = "node_limit";
            break;
        }
        outcome.arms[index] = child_root_value(position, moves[index], history, root, model);
        ++nodes;
    }

    // 評価が完了した手のうち最大の値の手を選ぶ。同点は先頭の手
    std::optional<std::size_t> best;
    std::uint64_t evaluated = 0;
    for (std::size_t index = 0; index < arm_count; ++index) {
        if (!outcome.arms[index].evaluated) {
            continue;
        }
        evaluated += 1;
        if (!best || outcome.arms[index].mean > outcome.arms[*best].mean) {
            best = index;
        }
    }
    if (best) {
        outcome.result.best_move = moves[*best];
        outcome.result.score_cp = static_cast<std::int32_t>(
            std::lround(outcome.arms[*best].mean * static_cast<double>(config.score_scale_cp)));
    }
    outcome.result.nodes = nodes;
    outcome.result.depth = 1;
    outcome.result.info = "pure_random_forest stop=" + stop + " evaluated=" + std::to_string(evaluated) +
                          " arms=" + std::to_string(arm_count) + " trees=" + std::to_string(model.tree_count()) +
                          " model=" + std::to_string(model.fingerprint());
    outcome.stop = stop;
    return outcome;
}

/*
{
  "責務": { "RandomForestEngine": "設定を受けて Engine を作る。森が無ければ既定の学習を行う" },
  "処理": [
    "score_scale_cp を検証する",
    "森が空なら train_default_model で既定の森を学習し、held-out の予測誤差を記録する"
  ],
  "引数": {
    "config": "予算と学習の設定",
    "model": "学習済みの森（空なら既定の学習）"
  },
  "副作用": { "model_": "森を保持する（空なら学習を行う）" },
  "エラー": { "std::invalid_argument": "score_scale_cp が 1 未満、または学習設定が不正" }
}
*/
RandomForestEngine::RandomForestEngine(RandomForestConfig config, std::shared_ptr<const RandomForest> model)
    : config_(config), model_(std::move(model)) {
    if (config_.score_scale_cp < 1) {
        throw std::invalid_argument("random forest score_scale_cp must be at least 1");
    }
    if (!model_) {
        TrainedRandomForest trained = train_default_model(config_);
        model_ = std::make_shared<RandomForest>(std::move(trained.forest));
        heldout_mse_ = trained.heldout_mse;
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_random_forest" }
}
*/
std::string RandomForestEngine::name() const {
    return "pure_random_forest";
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
SearchResult RandomForestEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool RandomForestEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、千日手の判定へ実対局の履歴を渡す" },
  "処理": [
    "探索本体（run_random_forest）へ局面・上限・履歴・中断旗を渡す",
    "内訳は捨て、Engine の結果だけを返す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult RandomForestEngine::search(const SearchRequest& request) {
    return run_random_forest(request.position, request.history.positions, request.limits, *model_, config_, cancel_)
        .result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void RandomForestEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void RandomForestEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool RandomForestEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "model": "固定されている森を読み取り専用で返す" },
  "戻り値": { "model": "学習済みの森" }
}
*/
const RandomForest& RandomForestEngine::model() const noexcept {
    return *model_;
}

/*
{
  "責務": { "heldout_mse": "既定の学習で得た held-out の予測誤差を返す" },
  "戻り値": { "mse": "平均二乗誤差。外部から森を渡した時は空" }
}
*/
std::optional<double> RandomForestEngine::heldout_mse() const noexcept {
    return heldout_mse_;
}

} // namespace kadoka::shogi::random_forest
