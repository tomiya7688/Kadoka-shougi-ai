#include "kadoka/flat_monte_carlo/flat_monte_carlo.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::flat_monte_carlo {

namespace {

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;

/*
{
  "責務": { "RolloutRng": "seed から決まる乱数列で、一様な添字を返す（rollout の着手選択に使う）" },
  "処理": [
    "std::mt19937_64 の生成値を使う",
    "剰余の偏りを避けるため、割り切れない端の値は棄却して引き直す"
  ],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わず、決定性を保つ（#475）"]
}
*/
class RolloutRng {
  public:
    /*
    {
      "責務": { "RolloutRng": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" },
      "副作用": { "engine_": "seed で初期化される" }
    }
    */
    explicit RolloutRng(std::uint64_t seed) : engine_(seed) {}

    /*
    {
      "責務": { "next_index": "[0, count) の一様な添字を返す" },
      "処理": ["2^64 を count で割った余りを棄却しきい値にし、それ未満の値は引き直す"],
      "引数": { "count": "添字の個数。1 以上であること" },
      "戻り値": { "index": "0 以上 count 未満の添字" },
      "副作用": { "engine_": "乱数列を進める" }
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count) {
        const std::uint64_t range = static_cast<std::uint64_t>(count);
        const std::uint64_t threshold = (0ULL - range) % range;
        while (true) {
            const std::uint64_t value = engine_();
            if (value >= threshold) {
                return static_cast<std::size_t>(value % range);
            }
        }
    }

  private:
    std::mt19937_64 engine_;
};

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
  "責務": { "run_rollout": "根の手を指した後の局面から、seed 付きの一様ランダム着手で打ち切りまたは終局まで進め、根視点の報酬を返す" },
  "処理": [
    "各手の前に中断旗と時間上限を確かめ、立っていれば結果を捨てて空を返す",
    "終端なら Core の終端判定から根視点の報酬を作る",
    "履歴が 13 局面以上なら Core の千日手判定を使い、千日手なら根視点の報酬を返す",
    "rollout_cap に達したら、固定の静的評価値を根視点で返す",
    "合法手を列挙し、乱数で 1 手を選んで進める"
  ],
  "引数": {
    "history": "根の手を指した直後までの局面履歴。rollout 中の局面を末尾へ足す作業用の列",
    "root": "根局面の手番",
    "rng": "rollout の着手選択に使う乱数列",
    "rollout_cap": "打ち切りまでの最大手数",
    "scale_cp": "静的評価値を [-1,1] へ写す除数",
    "started": "探索を始めた時刻",
    "time_limit": "時間上限。空なら上限なし",
    "cancel": "中断旗",
    "token": "呼び出しごとの取消 token"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]。中断または時間切れなら空" },
  "副作用": { "状態": "rng の乱数列を進め、history を伸ばす" },
  "補足": ["合法手が 0 の未終端は Core の判定と矛盾するため、安全側の引分として 0 を返す"]
}
*/
std::optional<double> run_rollout(std::vector<Position>& history, Color root, RolloutRng& rng,
                                  std::uint32_t rollout_cap, std::int32_t scale_cp,
                                  std::chrono::steady_clock::time_point started,
                                  const std::optional<std::chrono::milliseconds>& time_limit,
                                  const std::atomic<bool>& cancel, const CancelToken& token) {
    for (std::uint32_t ply = 0;; ++ply) {
        if (cancel.load(std::memory_order_relaxed) || token.cancel_requested() || elapsed_over(started, time_limit)) {
            return std::nullopt;
        }
        const Position& current = history.back();
        // 終局は Core の判定を優先する
        const TerminalPositionResult terminal = adjudicate_terminal_position(current);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            return terminal_root_reward(terminal, root);
        }
        // 千日手は Core の判定を使う。4 回出現には少なくとも 13 局面が要る
        if (history.size() >= kRepetitionMinHistory) {
            const RepetitionResult repetition = adjudicate_repetition(history);
            if (repetition.status != RepetitionStatus::None) {
                return repetition_root_reward(repetition.status, root);
            }
        }
        // 打ち切りは固定の静的評価値で評価する（終局ではないので [-1,1] の中間値）
        if (ply >= rollout_cap) {
            return static_root_value(current, root, scale_cp);
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            return 0.0;
        }
        // 次の局面を先に作ってから追加する（current は history の要素を指すため）
        Position next = current.after_move(moves[rng.next_index(moves.size())]);
        history.push_back(std::move(next));
    }
}

} // namespace

/*
{
  "責務": { "terminal_root_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら +1、そうでなければ -1",
    "敗者があれば、敗者が根の手番なら -1、そうでなければ +1",
    "どちらも無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" }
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
  "戻り値": { "reward": "根の手番から見た報酬。None の場合は 0" }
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
    "scale_cp": "換算の除数（正の値であること）"
  },
  "戻り値": { "value": "根視点の固定評価値。[-1,1]" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "std::invalid_argument": "scale_cp が 1 未満" }
}
*/
double static_root_value(const Position& position, Color root, std::int32_t scale_cp) {
    if (scale_cp < 1) {
        throw std::invalid_argument("flat monte carlo score_scale_cp must be at least 1");
    }
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const double mover_view = static_cast<double>(evaluator.evaluate(position));
    const double root_view = position.side_to_move() == root ? mover_view : -mover_view;
    return std::clamp(root_view / static_cast<double>(scale_cp), -1.0, 1.0);
}

/*
{
  "責務": { "run_flat_monte_carlo": "根の合法手に rollout を round-robin で均等に配り、平均報酬が最大の手を選ぶ探索本体" },
  "処理": [
    "履歴が空、または末尾が局面と違えば例外。scale_cp が 1 未満なら例外",
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "各根手の静的 fallback 値を求め、最大の手を最初の fallback として確保する",
    "試行 t を根手 t mod n へ割り当て、履歴つき rollout を行い、完了した結果を集計する",
    "各試行の前と rollout の各手の前に中断旗と時間上限を確かめ、中断された rollout は捨てる",
    "平均（完了回数 1 以上）または静的 fallback 値（未試行）が最大の手を返す。同点は先頭の手"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は rollout 総数の上限（無ければ config.trials）。depth_limit は使わない",
    "config": "個体の予算と乱数の設定",
    "cancel": "中断旗",
    "token": "呼び出しごとの取消 token（#498）。省略時は取り消されない"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない。乱数は呼び出しごとに seed から作り直す" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または score_scale_cp が 1 未満" },
  "補足": ["停止理由は node_limit（rollout 総数の上限に達した）・time_limit・cancel・terminal・no_legal_moves のいずれか"]
}
*/
FlatMonteCarloOutcome run_flat_monte_carlo(const Position& position, std::span<const Position> history,
                                           const SearchLimits& limits, const FlatMonteCarloConfig& config,
                                           const std::atomic<bool>& cancel, const CancelToken& token) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("flat monte carlo score_scale_cp must be at least 1");
    }
    FlatMonteCarloOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "pure_flat_monte_carlo stop=terminal";
        return outcome;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "pure_flat_monte_carlo stop=no_legal_moves";
        return outcome;
    }

    const Color root = position.side_to_move();
    const std::size_t arm_count = moves.size();
    outcome.arms.reserve(arm_count);
    std::size_t fallback = 0;
    double fallback_value = 0.0;
    for (std::size_t index = 0; index < arm_count; ++index) {
        FlatMonteCarloArmStats arm;
        arm.move = moves[index];
        arm.static_value = static_root_value(position.after_move(moves[index]), root, config.score_scale_cp);
        if (index == 0 || arm.static_value > fallback_value) {
            fallback = index;
            fallback_value = arm.static_value;
        }
        outcome.arms.push_back(arm);
    }
    // 開始時点で合法な fallback を確保する。試行が 1 回も完了しなくても、この手を返す
    outcome.result.best_move = moves[fallback];

    // node_limit が無ければ既定の rollout 総数を上限にし、探索を必ず終わらせる
    const std::uint64_t budget = limits.node_limit.value_or(config.trials);
    RolloutRng rng(config.seed);
    std::uint64_t trials = 0;
    std::string stop = "node_limit";
    while (trials < budget) {
        // 各試行の前に中断旗と時間上限を確かめる
        if (cancel.load(std::memory_order_relaxed) || token.cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        // round-robin で根手へ均等に割り当てる
        const std::size_t index = static_cast<std::size_t>(trials % arm_count);
        std::vector<Position> rollout_history(history.begin(), history.end());
        rollout_history.reserve(history.size() + config.rollout_cap + 1);
        rollout_history.push_back(position.after_move(moves[index]));
        const std::optional<double> reward =
            run_rollout(rollout_history, root, rng, config.rollout_cap, config.score_scale_cp, started,
                        limits.time_limit, cancel, token);
        if (!reward) {
            // 中断か時間切れ。途中の rollout の結果は捨てる
            stop = cancel.load(std::memory_order_relaxed) || token.cancel_requested() ? "cancel" : "time_limit";
            break;
        }
        outcome.arms[index].visits += 1;
        outcome.arms[index].reward_sum += *reward;
        ++trials;
    }

    // 完了した評価の平均（未試行は静的 fallback 値）が最大の手を選ぶ。同点は先頭
    const auto score_of = [](const FlatMonteCarloArmStats& arm) {
        return arm.visits > 0 ? arm.reward_sum / static_cast<double>(arm.visits) : arm.static_value;
    };
    std::size_t best = 0;
    for (std::size_t index = 1; index < arm_count; ++index) {
        if (score_of(outcome.arms[index]) > score_of(outcome.arms[best])) {
            best = index;
        }
    }
    std::uint64_t unvisited = 0;
    for (const FlatMonteCarloArmStats& arm : outcome.arms) {
        if (arm.visits == 0) {
            unvisited += 1;
        }
    }
    const double best_score = score_of(outcome.arms[best]);
    outcome.result.best_move = moves[best];
    outcome.result.score_cp =
        static_cast<std::int32_t>(std::lround(best_score * static_cast<double>(config.score_scale_cp)));
    outcome.result.nodes = trials;
    outcome.result.depth = 1;
    outcome.result.info = "pure_flat_monte_carlo stop=" + stop + " trials=" + std::to_string(trials) +
                          " arms=" + std::to_string(arm_count) + " unvisited=" + std::to_string(unvisited) +
                          " rollout_cap=" + std::to_string(config.rollout_cap) + " seed=" + std::to_string(config.seed);
    outcome.stop = stop;
    return outcome;
}

/*
{
  "責務": { "FlatMonteCarloEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "予算と乱数の設定" },
  "エラー": { "std::invalid_argument": "score_scale_cp が 1 未満" }
}
*/
FlatMonteCarloEngine::FlatMonteCarloEngine(FlatMonteCarloConfig config) : config_(config) {
    if (config_.score_scale_cp < 1) {
        throw std::invalid_argument("flat monte carlo score_scale_cp must be at least 1");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_flat_monte_carlo" }
}
*/
std::string FlatMonteCarloEngine::name() const {
    return "pure_flat_monte_carlo";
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
SearchResult FlatMonteCarloEngine::search(const Position& position, const SearchLimits& limits) {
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
bool FlatMonteCarloEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、rollout の千日手判定へ実対局の履歴を渡す" },
  "処理": [
    "探索本体（run_flat_monte_carlo）へ局面・上限・履歴・中断旗・取消 token を渡す",
    "内訳は捨て、Engine の結果だけを返す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult FlatMonteCarloEngine::search(const SearchRequest& request) {
    return run_flat_monte_carlo(request.position, request.history.positions, request.limits, config_, cancel_,
                                request.cancel)
        .result;
}

/*
{
  "責務": { "cancel_aware": "request.cancel を確認して中断するため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool FlatMonteCarloEngine::cancel_aware() const {
    return true;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void FlatMonteCarloEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void FlatMonteCarloEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool FlatMonteCarloEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::shogi::flat_monte_carlo
