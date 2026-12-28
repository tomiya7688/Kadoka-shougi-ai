#include "kadoka/cat_paw/cat_paw.hpp"

#include "kadoka/flat_monte_carlo/flat_monte_carlo.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::cat_paw {

namespace {

/* 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提） */
constexpr std::size_t kRepetitionMinHistory = 13;

/* 評価を持たない・引分の報酬（根視点 [0,1] の中央） */
constexpr double kNeutralMean = 0.5;

/* 同じ手かを比べる許容誤差（救出率の判定に使う） */
constexpr double kRescueTolerance = 1e-9;

/*
{
  "責務": { "RolloutRng": "seed から決まる乱数列で、一様な添字を返す（抽出と rollout の着手選択に使う）" },
  "処理": [
    "std::mt19937_64 の生成値を使う",
    "剰余の偏りを避けるため、割り切れない端の値は棄却して引き直す"
  ],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わず、決定性を保つ（#353）"]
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
  "責務": { "repetition_reward": "Core の千日手判定を、根の手番から見た報酬 [0,1] に変換する" },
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
  "責務": { "terminal_reward": "Core の終端判定を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "勝者が根の手番なら 1、勝者が相手なら 0",
    "敗者が根の手番なら 0、敗者が相手なら 1",
    "勝敗が無ければ 0.5"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬" }
}
*/
double terminal_reward(const TerminalPositionResult& terminal, Color root) {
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
  "責務": { "run_rollout": "根の手を指した後の局面から、seed 付きの一様ランダム着手で終局まで進め、根視点の報酬を返す" },
  "処理": [
    "終端なら終端判定から根視点の報酬を作る",
    "履歴に今の局面を足し、Core の千日手判定が出れば根視点の報酬にする",
    "未終端なら合法手を列挙し、乱数で 1 手を選んで進める",
    "各手の前に中断旗と時間上限を確かめ、どちらかに当たれば結果を捨てて空を返す",
    "rollout_cap に達したら引分として 0.5 を返す"
  ],
  "引数": {
    "history": "根の手を指した直後までの局面履歴。rollout 中の局面を末尾へ足す作業用の列",
    "root": "根局面の手番",
    "rng": "rollout の着手選択に使う乱数列",
    "rollout_cap": "打ち切りまでの最大手数",
    "cancel": "中断旗",
    "started": "探索を始めた時刻",
    "time_limit": "探索の時間上限。空なら上限なし"
  },
  "戻り値": { "reward": "根の手番から見た報酬 [0,1]。中断・時間切れなら空" },
  "副作用": { "状態": "rng の乱数列を進め、history を伸ばす" },
  "補足": ["合法手が 0 の未終端は Core の判定と矛盾するため、安全側の引分として扱う（#353）"]
}
*/
std::optional<double> run_rollout(std::vector<Position>& history, Color root, RolloutRng& rng,
                                  std::uint32_t rollout_cap, const std::atomic<bool>& cancel,
                                  std::chrono::steady_clock::time_point started,
                                  const std::optional<std::chrono::milliseconds>& time_limit) {
    for (std::uint32_t ply = 0; ply < rollout_cap; ++ply) {
        if (cancel.load(std::memory_order_relaxed) || elapsed_over(started, time_limit)) {
            return std::nullopt;
        }
        const Position& current = history.back();
        /* 終局は Core の判定を優先する */
        const TerminalPositionResult terminal = adjudicate_terminal_position(current);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            return terminal_reward(terminal, root);
        }
        /* 千日手は Core の判定を使う */
        if (history.size() >= kRepetitionMinHistory) {
            const std::optional<double> repeated = repetition_reward(adjudicate_repetition(history).status, root);
            if (repeated) {
                return repeated;
            }
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            return kNeutralMean;
        }
        Position next = current.after_move(moves[rng.next_index(moves.size())]);
        history.push_back(std::move(next));
    }
    /* 打ち切りは引分として扱う */
    return kNeutralMean;
}

/*
{
  "責務": { "log_binomial": "二項係数の自然対数を返す。範囲外は -inf" },
  "引数": { "n": "全体の数", "k": "選ぶ数" },
  "戻り値": { "value": "log C(n, k)。0 <= k <= n でなければ負の無限大" }
}
*/
double log_binomial(std::size_t n, std::size_t k) {
    if (k > n) {
        return -std::numeric_limits<double>::infinity();
    }
    return std::lgamma(static_cast<double>(n) + 1.0) - std::lgamma(static_cast<double>(k) + 1.0) -
           std::lgamma(static_cast<double>(n - k) + 1.0);
}

} /* namespace */

/*
{
  "責務": { "make_seeded_index_source": "seed から決まる一様な乱数源を作る（#353）" },
  "処理": ["RolloutRng を値で抱える関数を返す"],
  "引数": { "seed": "乱数の種" },
  "戻り値": { "source": "乱数源" }
}
*/
IndexSource make_seeded_index_source(std::uint64_t seed) {
    return [rng = RolloutRng(seed)](std::size_t count) mutable { return rng.next_index(count); };
}

/*
{
  "責務": { "sample_uniform_subset": "seed 版の抽出。seed から作った乱数源を注入版へ渡す" },
  "引数": { "total": "母集団の大きさ", "k": "抽出数 K", "seed": "乱数の種" },
  "戻り値": { "indices": "抽出順の添字列。長さは min(k, total)" },
  "エラー": { "std::invalid_argument": "k が 0" }
}
*/
std::vector<std::size_t> sample_uniform_subset(std::size_t total, std::size_t k, std::uint64_t seed) {
    return sample_uniform_subset(total, k, make_seeded_index_source(seed));
}

/*
{
  "責務": { "sample_uniform_subset": "注入した乱数源で重複なしの抽出を行う（#353）" },
  "処理": [
    "k と source を検証する",
    "k が total 以上なら恒等列を返す",
    "部分 Fisher-Yates 法で先頭 k 個を決める"
  ],
  "引数": { "total": "母集団の大きさ", "k": "抽出数 K", "source": "乱数源" },
  "戻り値": { "indices": "抽出順の添字列" },
  "エラー": { "std::invalid_argument": "k が 0、または source が空", "std::out_of_range": "source の値が範囲外" }
}
*/
std::vector<std::size_t> sample_uniform_subset(std::size_t total, std::size_t k, const IndexSource& source) {
    if (k == 0) {
        throw std::invalid_argument("cat paw candidate count K must be at least 1");
    }
    if (!source) {
        throw std::invalid_argument("cat paw index source is empty");
    }
    std::vector<std::size_t> pool(total);
    std::iota(pool.begin(), pool.end(), std::size_t{0});
    /* |L| <= K では全手をそのまま候補にする（並べ替えもしない） */
    if (k >= total) {
        return pool;
    }
    for (std::size_t i = 0; i < k; ++i) {
        const std::size_t offset = source(total - i);
        if (offset >= total - i) {
            throw std::out_of_range("cat paw index source returned an out of range value");
        }
        std::swap(pool[i], pool[i + offset]);
    }
    pool.resize(k);
    return pool;
}

/*
{
  "責務": { "best_of_random_k": "拾った候補だけを評価して最大の 1 つを選ぶ（#353）" },
  "処理": [
    "入力を検証する",
    "必須枠があれば、それを除いた集合から K-1 個を抽出して後ろに並べる",
    "候補を抽出順に評価し、厳密に大きい値だけで最善を更新する（同点は先頭）"
  ],
  "引数": {
    "total": "合法手の数",
    "k": "拾う数 K",
    "source": "乱数源",
    "value": "候補の評価器",
    "required": "必ず候補に入れる添字"
  },
  "戻り値": { "sample": "候補・評価値・選んだ添字" },
  "エラー": {
    "std::invalid_argument": "k が 0、source か value が空、required が範囲外、または評価値が NaN",
    "std::out_of_range": "source の値が範囲外"
  }
}
*/
BestOfSample best_of_random_k(std::size_t total, std::size_t k, const IndexSource& source, const CandidateValue& value,
                              std::optional<std::size_t> required) {
    if (k == 0 || !source || !value) {
        throw std::invalid_argument("cat paw best-of-random-k needs K >= 1, a source and an evaluator");
    }
    if (required && *required >= total) {
        throw std::invalid_argument("cat paw required candidate is out of range");
    }
    BestOfSample sample;
    if (!required || k >= total) {
        sample.candidates = sample_uniform_subset(total, k, source);
    } else {
        sample.candidates.push_back(*required);
        if (k > 1) {
            for (std::size_t rest : sample_uniform_subset(total - 1, k - 1, source)) {
                /* 必須枠を飛ばした添字へ戻す */
                sample.candidates.push_back(rest < *required ? rest : rest + 1);
            }
        }
    }
    double best = 0.0;
    for (std::size_t index : sample.candidates) {
        const std::optional<double> score = value(index);
        sample.values.push_back(score);
        if (!score) {
            continue;
        }
        if (std::isnan(*score)) {
            throw std::invalid_argument("cat paw candidate value is NaN");
        }
        if (sample.evaluated == 0 || *score > best) {
            best = *score;
            sample.selected = index;
        }
        ++sample.evaluated;
    }
    if (!sample.selected && !sample.candidates.empty()) {
        sample.selected = sample.candidates.front();
    }
    return sample;
}

/*
{
  "責務": { "choose_candidates": "設定に従って合法手列から候補の添字を決める。Safe Paw なら静的最善手を先頭に入れる" },
  "処理": [
    "合法手が無ければ空を返す",
    "safe_paw が false なら sample_uniform_subset の結果をそのまま返す",
    "safe_paw が true なら静的評価が最大の手（同点は先頭）を先頭に置き、残りを K-1 手だけ一様に抽出する",
    "K が合法手数以上なら全手を候補にする"
  ],
  "引数": {
    "position": "根局面",
    "moves": "根の合法手（Core の列挙順）",
    "config": "候補抽出の設定",
    "root": "根局面の手番"
  },
  "戻り値": { "indices": "候補の添字列。重複なし、長さは min(K, |L|)" },
  "エラー": { "std::invalid_argument": "k が 0" },
  "補足": ["静的評価は flat_monte_carlo の固定駒価値評価を使う。Safe Paw の枠だけに使い、公式既定では使わない（#353）"]
}
*/
std::vector<std::size_t> choose_candidates(const Position& position, const std::vector<Move>& moves,
                                           const CatPawConfig& config, Color root) {
    if (config.k == 0) {
        throw std::invalid_argument("cat paw candidate count K must be at least 1");
    }
    const std::size_t count = moves.size();
    if (count == 0) {
        return {};
    }
    if (!config.safe_paw) {
        return sample_uniform_subset(count, config.k, config.seed);
    }

    /* Safe Paw: 静的評価が最大の手を 1 枠入れる（同点は先頭） */
    std::size_t guess = 0;
    double best_value = -std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < count; ++index) {
        const Position after = position.after_move(moves[index]);
        const double value = flat_monte_carlo::static_root_value(after, root, config.score_scale_cp);
        if (value > best_value) {
            best_value = value;
            guess = index;
        }
    }
    if (config.k >= count) {
        std::vector<std::size_t> all(count);
        std::iota(all.begin(), all.end(), std::size_t{0});
        return all;
    }
    std::vector<std::size_t> chosen{guess};
    if (config.k == 1) {
        return chosen;
    }
    /* 残りの K-1 手は、静的最善手を除いた集合から一様に抽出する */
    std::vector<std::size_t> others;
    others.reserve(count - 1);
    for (std::size_t index = 0; index < count; ++index) {
        if (index != guess) {
            others.push_back(index);
        }
    }
    for (std::size_t rest : sample_uniform_subset(others.size(), config.k - 1, config.seed)) {
        chosen.push_back(others[rest]);
    }
    return chosen;
}

/*
{
  "責務": { "run_cat_paw": "候補だけに rollout を round-robin で配り、平均報酬が最大の候補を選ぶ探索本体" },
  "処理": [
    "履歴と k を検証する。根が終端なら指さずに終える。合法手が無ければ同様に終える",
    "choose_candidates で候補を決め、先頭を fallback として確保する",
    "試行 t を候補 t mod n へ割り当て、履歴つき rollout を行って合計と回数を更新する",
    "各試行の前と rollout の各手の前に中断旗と時間上限を確かめ、中断された rollout の結果は捨てる",
    "完了回数 1 以上の候補のうち平均が最大の手を返す。同点は先頭。無ければ fallback を返す",
    "random_pick が true なら rollout を行わず、候補から乱数で 1 手を選んで返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は rollout 総数の上限（無ければ config.trials）。depth_limit は使わない",
    "config": "猫の手の設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果と候補の内訳と停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない。乱数は呼び出しごとに seed から作り直す" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または k が 0" },
  "補足": ["千日手は Core の adjudicate_repetition で rollout 内も判定する（独自判定を作らない）"]
}
*/
CatPawOutcome run_cat_paw(const Position& position, std::span<const Position> history, const SearchLimits& limits,
                          const CatPawConfig& config, const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (config.k == 0) {
        throw std::invalid_argument("cat paw candidate count K must be at least 1");
    }
    const auto started = std::chrono::steady_clock::now();
    CatPawOutcome outcome;

    /* 根が終端なら指す手が無いため、理由だけ返す */
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = config.preset_id + " stop=terminal";
        return outcome;
    }

    /* 合法手は Core の列挙だけを使う */
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = config.preset_id + " stop=no_legal_moves";
        return outcome;
    }

    /* 候補を抽出し、先頭の候補を fallback として最初に確保する（時間切れ・中断でも合法手を返す） */
    const Color root = position.side_to_move();
    outcome.candidates = choose_candidates(position, moves, config, root);
    outcome.arms.reserve(outcome.candidates.size());
    for (std::size_t index : outcome.candidates) {
        CatPawArmStats arm;
        arm.move = moves[index];
        outcome.arms.push_back(arm);
    }
    outcome.result.best_move = moves[outcome.candidates.front()];
    outcome.result.depth = 1;

    /* 参照個体（random_pick）は評価を行わず、抽出した候補から seed の乱数で 1 手を選ぶ */
    if (config.random_pick) {
        const std::size_t pick = sample_uniform_subset(outcome.arms.size(), 1, config.seed).front();
        outcome.result.best_move = outcome.arms[pick].move;
        outcome.result.nodes = 0;
        outcome.stop = "random_pick";
        outcome.result.info = config.preset_id + " stop=random_pick k=" + std::to_string(config.k) +
                              " candidates=" + std::to_string(outcome.arms.size());
        return outcome;
    }

    /* node_limit が無ければ既定の rollout 数を上限にし、探索を必ず終わらせる */
    const std::uint64_t budget = limits.node_limit.value_or(config.trials);
    const std::size_t arm_count = outcome.arms.size();
    RolloutRng rng(config.seed);

    std::uint64_t trials = 0;
    std::string stop = "node_limit";
    while (trials < budget) {
        /* 各試行の前に中断旗と時間上限を確かめる */
        if (cancel.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        /* 深さは候補へ均等に配る（round-robin） */
        const std::size_t arm = static_cast<std::size_t>(trials % arm_count);
        std::vector<Position> rollout_history(history.begin(), history.end());
        rollout_history.reserve(history.size() + config.rollout_cap + 1);
        rollout_history.push_back(position.after_move(outcome.arms[arm].move));
        const std::optional<double> reward =
            run_rollout(rollout_history, root, rng, config.rollout_cap, cancel, started, limits.time_limit);
        if (!reward) {
            stop = cancel.load(std::memory_order_relaxed) ? "cancel" : "time_limit";
            break;
        }
        outcome.arms[arm].visits += 1;
        outcome.arms[arm].reward_sum += *reward;
        ++trials;
    }

    /* 完了回数が 1 以上の候補のうち平均が最大の手を選ぶ。同点は先頭。無ければ fallback のまま */
    std::optional<std::size_t> best_arm;
    double best_mean = -std::numeric_limits<double>::infinity();
    for (std::size_t arm = 0; arm < arm_count; ++arm) {
        const CatPawArmStats& stats = outcome.arms[arm];
        if (stats.visits == 0) {
            continue;
        }
        const double mean = stats.reward_sum / static_cast<double>(stats.visits);
        if (mean > best_mean) {
            best_mean = mean;
            best_arm = arm;
        }
    }
    if (best_arm) {
        outcome.result.best_move = outcome.arms[*best_arm].move;
        outcome.result.score_cp = static_cast<std::int32_t>(
            std::lround((best_mean - kNeutralMean) * 2.0 * static_cast<double>(config.score_scale_cp)));
    }
    outcome.result.nodes = trials;
    outcome.stop = stop;
    outcome.result.info = config.preset_id + " stop=" + stop + " k=" + std::to_string(config.k) +
                          " candidates=" + std::to_string(arm_count) + " trials=" + std::to_string(trials);
    return outcome;
}

/*
{
  "責務": { "run_k_sweep": "同じ局面・予算・seed で K を並べ替えて猫の手を実行し、K ごとの結果を返す（K sweep、#353）" },
  "処理": ["ks の各値を base の k に入れ替えて run_cat_paw を呼ぶ", "ks の順に結果を並べる"],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "探索の上限",
    "base": "k 以外の設定",
    "ks": "試す K の列（各値は 1 以上）"
  },
  "戻り値": { "outcomes": "K ごとの探索結果。ks と同じ順" },
  "エラー": { "std::invalid_argument": "ks に 0 がある、または履歴が不正" }
}
*/
std::vector<CatPawOutcome> run_k_sweep(const Position& position, std::span<const Position> history,
                                       const SearchLimits& limits, const CatPawConfig& base,
                                       std::span<const std::uint32_t> ks) {
    std::vector<CatPawOutcome> outcomes;
    outcomes.reserve(ks.size());
    static const std::atomic<bool> never_cancelled{false};
    for (std::uint32_t k : ks) {
        CatPawConfig config = base;
        config.k = k;
        outcomes.push_back(run_cat_paw(position, history, limits, config, never_cancelled));
    }
    return outcomes;
}

/*
{
  "責務": { "expected_sample_best": "N 手の真の価値から、K 手の一様抽出での最善値の期待値を計算する" },
  "処理": [
    "価値を降順に並べ、i 番目（0 始まり）が抽出で最大になる確率 C(N-1-i, K-1) / C(N, K) を求める",
    "価値と確率の積の和を返す",
    "K が N 以上なら最大値を返す"
  ],
  "引数": {
    "values": "合法手ごとの真の価値（順不同）",
    "k": "抽出数 K"
  },
  "戻り値": { "expected": "抽出した K 手の最大値の期待値" },
  "エラー": { "std::invalid_argument": "values が空、または k が 0" }
}
*/
double expected_sample_best(std::span<const double> values, std::size_t k) {
    if (values.empty()) {
        throw std::invalid_argument("values must not be empty");
    }
    if (k == 0) {
        throw std::invalid_argument("cat paw candidate count K must be at least 1");
    }
    std::vector<double> sorted(values.begin(), values.end());
    std::sort(sorted.begin(), sorted.end(), [](double lhs, double rhs) { return lhs > rhs; });
    const std::size_t n = sorted.size();
    if (k >= n) {
        return sorted.front();
    }
    const double log_total = log_binomial(n, k);
    double expected = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        /* 残りの n-1-i 手から K-1 手を選ぶ組合せが、i 番目を最大にする抽出の数 */
        const double probability = std::exp(log_binomial(n - 1 - i, k - 1) - log_total);
        expected += sorted[i] * probability;
    }
    return expected;
}

/*
{
  "責務": { "candidate_luck": "抽出で得た最善値が、同じ N と K の期待値より良かったかを返す（CandidateLuck、#353）" },
  "処理": ["best_sampled から expected_sample_best を引いた差を返す"],
  "引数": {
    "best_sampled": "抽出した候補の中の真の最善値",
    "values": "合法手ごとの真の価値（順不同）",
    "k": "抽出数 K"
  },
  "戻り値": { "luck": "正なら期待より運が良い" },
  "エラー": { "std::invalid_argument": "values が空、または k が 0" }
}
*/
double candidate_luck(double best_sampled, std::span<const double> values, std::size_t k) {
    return best_sampled - expected_sample_best(values, k);
}

/*
{
  "責務": { "decompose_regret": "真の最善値・抽出内の最善値・選んだ手の値から後悔を分解する（#353）" },
  "処理": ["sampling = true_best - best_sampled", "evaluation = best_sampled - selected", "total = true_best - selected"],
  "引数": {
    "true_best": "全合法手の真の最善値",
    "best_sampled": "抽出した候補の中の真の最善値",
    "selected": "猫の手が選んだ手の真の値"
  },
  "戻り値": { "decomposition": "後悔の内訳" }
}
*/
RegretDecomposition decompose_regret(double true_best, double best_sampled, double selected) {
    RegretDecomposition decomposition;
    decomposition.sampling = true_best - best_sampled;
    decomposition.evaluation = best_sampled - selected;
    decomposition.total = true_best - selected;
    return decomposition;
}

/*
{
  "責務": { "rescue_rate": "選んだ手が抽出内の最善と同値だった割合を返す（RescueRate、#353）" },
  "処理": [
    "二つの列の長さを比べる",
    "選んだ値と抽出内の最善値の差が 1e-9 以内なら救出成功とみなす",
    "成功数を試行数で割る"
  ],
  "引数": {
    "selected_values": "各試行で選んだ手の真の値",
    "best_sampled_values": "各試行で抽出内の最善値（selected_values と同じ長さ）"
  },
  "戻り値": { "rate": "[0,1] の救出率。試行が無ければ 0" },
  "エラー": { "std::invalid_argument": "二つの列の長さが違う" }
}
*/
double rescue_rate(std::span<const double> selected_values, std::span<const double> best_sampled_values) {
    if (selected_values.size() != best_sampled_values.size()) {
        throw std::invalid_argument("rescue_rate needs equal-length value lists");
    }
    if (selected_values.empty()) {
        return 0.0;
    }
    std::size_t rescued = 0;
    for (std::size_t i = 0; i < selected_values.size(); ++i) {
        if (std::fabs(selected_values[i] - best_sampled_values[i]) <= kRescueTolerance) {
            ++rescued;
        }
    }
    return static_cast<double>(rescued) / static_cast<double>(selected_values.size());
}

/*
{
  "責務": { "CatPawEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "予算と乱数の設定" },
  "エラー": { "std::invalid_argument": "k が 0" }
}
*/
CatPawEngine::CatPawEngine(CatPawConfig config) : config_(config) {
    if (config_.k == 0) {
        throw std::invalid_argument("cat paw candidate count K must be at least 1");
    }
    if (config_.preset_id.empty()) {
        throw std::invalid_argument("cat paw preset_id must not be empty");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_best_of_random_k_v1" }
}
*/
std::string CatPawEngine::name() const {
    return config_.preset_id;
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
SearchResult CatPawEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return run_cat_paw(position, std::span<const Position>(single, 1), limits, config_, cancel_).result;
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool CatPawEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、rollout の千日手判定へ実対局の履歴を渡す" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ std::invalid_argument を投げる",
    "探索本体へ履歴を渡す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult CatPawEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty() ||
        !detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return run_cat_paw(request.position, request.history.positions, request.limits, config_, cancel_).result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void CatPawEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void CatPawEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool CatPawEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "cat_paw_preset": "Registry の研究 preset ID から猫の手の設定を作る（Pure 参照個体・Safe Paw を含む、#353）" },
  "処理": [
    "pure_best_of_random_k_v1 は公式既定の設定を返す",
    "pure_random_root_subsampling_v1 は random_pick を true にし、評価を行わない",
    "pure_random_k_deep_search_v1 は K を 2 にし、同じ予算を少数候補へ集中させる。K=2 は Issue #353 の K sweep（1,2,3,5,8,16）で K=1 の次に小さい値",
    "pure_candidate_rescue_v1 は Safe Paw（safe_paw を true）の研究 preset とする",
    "未知の ID は拒否する"
  ],
  "引数": { "preset_id": "Registry の研究 preset ID" },
  "戻り値": { "config": "preset_id を設定した猫の手の設定" },
  "エラー": { "std::invalid_argument": "未知の preset_id" }
}
*/
CatPawConfig cat_paw_preset(std::string_view preset_id) {
    CatPawConfig config;
    if (preset_id == "pure_best_of_random_k_v1") {
        /* 公式既定のまま */
    } else if (preset_id == "pure_random_root_subsampling_v1") {
        config.random_pick = true;
    } else if (preset_id == "pure_random_k_deep_search_v1") {
        config.k = 2; /* K sweep の最小の深い候補数。Issue #353 の K=2 に合わせる */
    } else if (preset_id == "pure_candidate_rescue_v1") {
        config.safe_paw = true;
    } else {
        throw std::invalid_argument("unknown cat paw preset: " + std::string(preset_id));
    }
    config.preset_id = std::string(preset_id);
    return config;
}

/*
{
  "責務": { "analyze_cat_paw_decision": "猫の手の 1 回の着手を、全合法手の真の価値と照らして指標にする（#353）" },
  "処理": [
    "best_move の合法手列内の位置を探し、その真の価値を選んだ値とする",
    "候補の真の価値の最大を抽出内の最善値とし、全合法手の最大を真の最善値とする",
    "decompose_regret で後悔を分け、candidate_luck と救出の有無を求める"
  ],
  "引数": {
    "outcome": "run_cat_paw の結果（candidates と best_move を使う）",
    "moves": "根の合法手（outcome.candidates の添字と同じ列）",
    "true_values": "合法手ごとの真の価値（moves と同じ順）",
    "k": "期待値の計算に使う K。0 なら候補数"
  },
  "戻り値": { "metrics": "着手の指標" },
  "エラー": { "std::invalid_argument": "列の長さが違う、候補が空、または best_move が合法手に無い" }
}
*/
CatPawDecisionMetrics analyze_cat_paw_decision(const CatPawOutcome& outcome, const std::vector<Move>& moves,
                                               std::span<const double> true_values, std::size_t k) {
    if (moves.empty() || moves.size() != true_values.size()) {
        throw std::invalid_argument("moves and true_values must have the same non-zero size");
    }
    if (outcome.candidates.empty()) {
        throw std::invalid_argument("cat paw outcome has no candidates");
    }
    /* 選んだ手の合法手列内の位置を探す（Move に == が無いため全フィールドを比べる） */
    const Move& selected_move = outcome.result.best_move;
    std::size_t selected_index = moves.size();
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const Move& candidate = moves[index];
        if (candidate.from == selected_move.from && candidate.to == selected_move.to &&
            candidate.drop_piece == selected_move.drop_piece && candidate.promote == selected_move.promote) {
            selected_index = index;
            break;
        }
    }
    if (selected_index == moves.size()) {
        throw std::invalid_argument("cat paw best move is not a legal move of the position");
    }
    double best_sampled = -std::numeric_limits<double>::infinity();
    for (std::size_t index : outcome.candidates) {
        if (index >= moves.size()) {
            throw std::invalid_argument("cat paw candidate index is out of range");
        }
        best_sampled = std::max(best_sampled, true_values[index]);
    }
    const double true_best = *std::max_element(true_values.begin(), true_values.end());
    const double selected = true_values[selected_index];
    const RegretDecomposition regret = decompose_regret(true_best, best_sampled, selected);

    constexpr double kSameValueTolerance = 1e-9; /* 同値とみなす許容差 */
    CatPawDecisionMetrics metrics;
    metrics.total_regret = regret.total;
    metrics.sampling_regret = regret.sampling;
    metrics.evaluation_regret = regret.evaluation;
    metrics.candidate_luck = candidate_luck(best_sampled, true_values, k == 0 ? outcome.candidates.size() : k);
    metrics.best_in_sample = std::fabs(best_sampled - true_best) <= kSameValueTolerance;
    metrics.rescued = std::fabs(selected - best_sampled) <= kSameValueTolerance;
    return metrics;
}

/*
{
  "責務": { "summarize_decisions": "同じ K の着手判断の指標を平均し、抽出の包含率と救出率を求める（#353）" },
  "処理": ["各指標の平均を取る", "best_in_sample と rescued の割合を求める", "件数が 0 なら全て 0 を返す"],
  "引数": { "decisions": "同じ K の着手判断の指標" },
  "戻り値": { "summary": "集計結果" }
}
*/
CatPawKSummary summarize_decisions(std::span<const CatPawDecisionMetrics> decisions) {
    CatPawKSummary summary;
    if (decisions.empty()) {
        return summary;
    }
    std::size_t included = 0;
    std::size_t rescued = 0;
    for (const CatPawDecisionMetrics& metrics : decisions) {
        summary.mean_total_regret += metrics.total_regret;
        summary.mean_sampling_regret += metrics.sampling_regret;
        summary.mean_evaluation_regret += metrics.evaluation_regret;
        summary.mean_candidate_luck += metrics.candidate_luck;
        included += metrics.best_in_sample ? 1 : 0;
        rescued += metrics.rescued ? 1 : 0;
    }
    const double count = static_cast<double>(decisions.size());
    summary.decisions = decisions.size();
    summary.mean_total_regret /= count;
    summary.mean_sampling_regret /= count;
    summary.mean_evaluation_regret /= count;
    summary.mean_candidate_luck /= count;
    summary.inclusion_rate = static_cast<double>(included) / count;
    summary.rescue_rate = static_cast<double>(rescued) / count;
    return summary;
}

/*
{
  "責務": { "run_k_sweep_summary": "複数の局面で K を並べて猫の手を実行し、K ごとに着手指標を集計する（K sweep の集計、#353）" },
  "処理": [
    "各局面の合法手と真の価値を oracle で一度求める。終端や合法手が無い局面は飛ばす",
    "ks の各 K について run_cat_paw を行い、候補が空でなければ analyze_cat_paw_decision で指標を取る",
    "K ごとに summarize_decisions で集計し、ks の順に返す"
  ],
  "引数": {
    "cases": "局面履歴の列。各要素の末尾が探索する局面",
    "limits": "探索の上限",
    "base": "k 以外の設定",
    "ks": "試す K の列（各値は 1 以上）",
    "oracle": "真の価値の基準"
  },
  "戻り値": { "rows": "K ごとの集計。ks と同じ順" },
  "副作用": { "なし": "局面・履歴は変更しない" },
  "エラー": { "std::invalid_argument": "ks に 0 がある、履歴が空、または oracle が空・値の数が合わない" }
}
*/
std::vector<KSweepRow> run_k_sweep_summary(std::span<const std::vector<Position>> cases, const SearchLimits& limits,
                                           const CatPawConfig& base, std::span<const std::uint32_t> ks,
                                           const TrueValueOracle& oracle) {
    if (!oracle) {
        throw std::invalid_argument("cat paw k sweep needs a true value oracle");
    }
    for (std::uint32_t k : ks) {
        if (k == 0) {
            throw std::invalid_argument("cat paw candidate count K must be at least 1");
        }
    }
    /* 局面ごとの合法手と真の価値は K によらないので一度だけ求める */
    struct PreparedCase {
        std::vector<Move> moves;
        std::vector<double> values;
    };
    std::vector<PreparedCase> prepared;
    prepared.reserve(cases.size());
    for (const std::vector<Position>& history : cases) {
        if (history.empty()) {
            throw std::invalid_argument("cat paw k sweep case history must not be empty");
        }
        const Position& position = history.back();
        PreparedCase item;
        if (adjudicate_terminal_position(position).status == TerminalPositionStatus::Ongoing) {
            item.moves = generate_legal_moves(position);
        }
        if (!item.moves.empty()) {
            item.values = oracle(position, item.moves);
            if (item.values.size() != item.moves.size()) {
                throw std::invalid_argument("cat paw oracle must return one value per legal move");
            }
        }
        prepared.push_back(std::move(item));
    }

    static const std::atomic<bool> never_cancelled{false};
    std::vector<KSweepRow> rows;
    rows.reserve(ks.size());
    for (std::uint32_t k : ks) {
        CatPawConfig config = base;
        config.k = k;
        std::vector<CatPawDecisionMetrics> decisions;
        for (std::size_t index = 0; index < cases.size(); ++index) {
            const PreparedCase& item = prepared[index];
            if (item.moves.empty()) {
                continue;
            }
            const std::span<const Position> history(cases[index].data(), cases[index].size());
            const CatPawOutcome outcome = run_cat_paw(history.back(), history, limits, config, never_cancelled);
            if (outcome.candidates.empty()) {
                continue;
            }
            decisions.push_back(analyze_cat_paw_decision(outcome, item.moves, item.values, 0));
        }
        rows.push_back(KSweepRow{k, summarize_decisions(decisions)});
    }
    return rows;
}

} /* namespace kadoka::shogi::cat_paw */
