#include "kadoka/ego_guitar/ego_guitar_search.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>

namespace kadoka::ego_guitar {
namespace {

// {
//   責務: [require_finite: 値が有限であることを確かめる],
//   処理: [1: 有限性を検証する],
//   引数: [value: 検査する値] [message: エラーの内容],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [非有限ならinvalid_argument]
// }
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

// {
//   責務: [require_nonnegative_finite: 値が0以上の有限値であることを確かめる],
//   処理: [1: 有限性と非負を検証する],
//   引数: [value: 検査する値] [message: エラーの内容],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件を満たさなければinvalid_argument]
// }
void require_nonnegative_finite(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(message);
}

// {
//   責務: [require_value_range: 評価値が有限で -1 以上 1 以下であることを確かめる],
//   処理: [1: 有限性と範囲を検証する],
//   引数: [value: 検査する値] [message: エラーの内容],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外ならinvalid_argument]
// }
void require_value_range(const double value, const char* message) {
    if (!std::isfinite(value) || value < -1.0 || value > 1.0)
        throw std::invalid_argument(message);
}

// {
//   責務: [validate_priors: 事前確率が全て有限かつ非負であることを確かめる],
//   処理: [1: 各事前確率を検証する],
//   引数: [priors: 根の合法手ごとの事前確率],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正な値があればinvalid_argument]
// }
void validate_priors(std::span<const double> priors) {
    for (const double prior : priors)
        require_nonnegative_finite(prior, "prior must be finite and non-negative");
}

// {
//   責務: [splitmix64: 固定seedから64ビットの決定論的な乱数列を進める（処理系に依存しない実装）],
//   処理: [1: 状態を黄金比の定数で進める] [2: 混合関数で撹拌して返す],
//   引数: [state: 乱数の状態（更新される）],
//   戻り値: [value: 64ビットの乱数],
//   副作用: [state を更新する],
//   エラー: [なし]
// }
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// {
//   責務: [gumbel_noise: 固定seedの乱数列から Gumbel(0,1) の雑音を1つ作る],
//   処理: [1: 乱数を (0,1) の一様値へ写す] [2: -log(-log(u)) を返す],
//   引数: [state: 乱数の状態（更新される）],
//   戻り値: [noise: Gumbel 雑音（有限）],
//   副作用: [state を更新する],
//   エラー: [なし]
// }
double gumbel_noise(std::uint64_t& state) {
    const std::uint64_t bits = splitmix64(state) >> 11;
    const double u = (static_cast<double>(bits) + 0.5) * 0x1.0p-53;
    return -std::log(-std::log(u));
}

// {
//   責務: [log_prior: 事前確率の対数を返す（0の事前確率は -infinity）],
//   処理: [1: 0なら負の無限大を返す] [2: 正なら自然対数を返す],
//   引数: [prior: 事前確率（有限・非負）],
//   戻り値: [value: 対数値],
//   副作用: [なし],
//   エラー: [なし]
// }
double log_prior(const double prior) {
    if (prior <= 0.0)
        return -std::numeric_limits<double>::infinity();
    return std::log(prior);
}

// {
//   責務: [stop_by_control: 期限・取消の状態から停止理由を返す],
//   処理: [1: 取消が要求されていれば cancelled] [2: 期限を過ぎていれば deadline] [3: どちらでもなければ nullopt],
//   引数: [control: 期限と取消],
//   戻り値: [reason: 停止理由。続行なら nullopt],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<StopReason> stop_by_control(const SearchControl& control) {
    if (control.cancel != nullptr && control.cancel->requested())
        return StopReason::cancelled;
    if (control.deadline.has_value() && std::chrono::steady_clock::now() >= *control.deadline)
        return StopReason::deadline;
    return std::nullopt;
}

// {
//   責務: [check_simulate_value: simulate の戻り値が評価値の範囲にあるかを確かめる],
//   処理: [1: 有限かつ -1 以上 1 以下か検証する],
//   引数: [value: simulate の戻り値],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外ならinvalid_argument]
// }
void check_simulate_value(const double value) {
    require_value_range(value, "simulate must return a finite value in [-1, 1]");
}

// {
//   責務: [sort_by_score_desc: 候補証拠をスコアの降順に並べる（同点は添字の小さい方を先にする）],
//   処理: [1: スコアの大きい順に並べる] [2: 同点は添字の昇順],
//   引数: [items: 並べ替える候補証拠],
//   戻り値: [],
//   副作用: [items を並べ替える],
//   エラー: [なし]
// }
void sort_by_score_desc(std::vector<RootEvidence>& items) {
    std::sort(items.begin(), items.end(), [](const RootEvidence& a, const RootEvidence& b) {
        if (a.score != b.score)
            return a.score > b.score;
        return a.index < b.index;
    });
}

} // namespace

// {
//   責務: [stop_reason_name: 停止理由の表示名を返す],
//   処理: [1: 列挙値を英小文字の名前へ写す],
//   引数: [reason: 停止理由],
//   戻り値: [name: 停止理由の名前],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string stop_reason_name(const StopReason reason) {
    switch (reason) {
    case StopReason::completed:
        return "completed";
    case StopReason::budget_exhausted:
        return "budget_exhausted";
    case StopReason::deadline:
        return "deadline";
    case StopReason::cancelled:
        return "cancelled";
    case StopReason::no_candidates:
        return "no_candidates";
    }
    return "unknown";
}

// {
//   責務: [request: 取消を要求する],
//   処理: [1: 取消フラグを真にする],
//   引数: [なし],
//   戻り値: [],
//   副作用: [requested の結果が真になる],
//   エラー: [なし]
// }
void CancelToken::request() noexcept {
    flag_.store(true, std::memory_order_relaxed);
}

// {
//   責務: [requested: 取消が要求されたかを返す],
//   処理: [1: 取消フラグを読む],
//   引数: [なし],
//   戻り値: [requested: 要求があれば真],
//   副作用: [なし],
//   エラー: [なし]
// }
bool CancelToken::requested() const noexcept {
    return flag_.load(std::memory_order_relaxed);
}

// {
//   責務: [GumbelRootSearch: 設定を指定して作る],
//   処理: [1: 候補数が1以上か確かめる] [2: 尺度・重みが有限で非負か確かめる],
//   引数: [config: 設定値],
//   戻り値: [search: 作った探索器],
//   副作用: [なし],
//   エラー: [候補数0・尺度や重みが不正なら invalid_argument]
// }
GumbelRootSearch::GumbelRootSearch(GumbelConfig config) : config_(config) {
    if (config_.candidate_count == 0)
        throw std::invalid_argument("candidate_count must be at least 1");
    require_nonnegative_finite(config_.gumbel_scale, "gumbel_scale must be finite and non-negative");
    require_nonnegative_finite(config_.c_visit, "c_visit must be finite and non-negative");
    require_nonnegative_finite(config_.c_scale, "c_scale must be finite and non-negative");
}

// {
//   責務: [EvaluateVisits: 訪問列（根の合法手の添字の列）を順に1回ずつ評価し、評価値の列を返す（逐次・バッチの共通の口）],
//   引数: [indices: 訪問の順序どおりの添字の列]
//   戻り値: [values: indices と同じ長さの評価値の列],
//   副作用: [評価関数を呼ぶ],
//   エラー: [なし（長さ違いは呼び出し側で検査する）]
// }
using EvaluateVisits = std::function<std::vector<double>(std::span<const std::size_t> indices)>;

// {
//   責務: [ChunkSize: 残りの訪問数から1回の評価で使う訪問数を決める],
//   引数: [pending: まだ評価していない訪問数（1以上）]
//   戻り値: [size: 1回に評価する訪問数（1以上。pending より大きい値は切り詰められる）],
//   副作用: [なし],
//   エラー: [なし]
// }
using ChunkSize = std::function<std::size_t(std::size_t pending)>;

// {
//   責務: [kMaxSequence: 1回に組み立てる訪問列の最大長（予算が大きくても一度に大きな配列を作らない）],
//   フィールド: [値: 65536]
// }
constexpr std::size_t kMaxSequence = 65536;

// {
//   責務: [remaining_ms_of: 期限までの残り時間（ミリ秒）を返す（期限が無ければ 0）],
//   処理: [1: 期限が無ければ 0 を返す] [2: 期限までの時間を計り、負なら 0 にする],
//   引数: [control: 期限と取消],
//   戻り値: [remaining: 残りのミリ秒（0以上）],
//   副作用: [なし],
//   エラー: [なし]
// }
double remaining_ms_of(const SearchControl& control) {
    if (!control.deadline.has_value())
        return 0.0;
    const double ms =
        std::chrono::duration<double, std::milli>(*control.deadline - std::chrono::steady_clock::now()).count();
    return std::max(0.0, ms);
}

// {
//   責務: [run_search_core: Gumbel根候補選択と Sequential Halving の本体を、訪問の評価方法（逐次・バッチ）に依らず実行する],
//   処理: [1: 入力を検証する] [2: 固定seedのGumbel雑音で候補を選び、強制候補と救済枠を加える] [3: 予算が候補数未満なら候補を縮小する] [4: round ごとに訪問列を作り、chunk_for の大きさで evaluate に渡す] [5: 期限・取消・予算切れで停止し、完了 round の生き残りから選ぶ],
//   引数: [config: 設定値] [priors: 根の合法手ごとの事前確率] [forced: 必ず候補に入れる手の添字] [root_value: 根の評価値] [budget: 使うシミュレーション数の上限] [seed: Gumbel雑音の再現seed] [evaluate: 訪問列を順に評価する関数] [chunk_for: 1回に評価する訪問数を決める関数] [control: 期限と取消],
//   戻り値: [result: 選んだ手・候補証拠・停止理由・評価呼び出し回数],
//   副作用: [evaluate を呼ぶ],
//   エラー: [不正な事前確率・評価値・範囲外の添字は invalid_argument。evaluate が長さの違う値を返した場合も invalid_argument]
// }
SearchResult run_search_core(const GumbelConfig& config, std::span<const double> priors,
                             std::span<const std::size_t> forced, double root_value, std::uint64_t budget,
                             std::uint64_t seed, const EvaluateVisits& evaluate, const ChunkSize& chunk_for,
                             const SearchControl& control) {
    validate_priors(priors);
    require_value_range(root_value, "root_value must be finite and in [-1, 1]");
    for (const std::size_t index : forced) {
        if (index >= priors.size())
            throw std::invalid_argument("forced index is out of range");
    }
    SearchResult result;
    const std::size_t n = priors.size();
    if (n == 0) {
        result.stop_reason = StopReason::no_candidates;
        return result;
    }
    std::uint64_t rng_state = seed;
    std::vector<double> gumbel(n);
    std::vector<double> base(n);
    for (std::size_t i = 0; i < n; ++i) {
        gumbel[i] = config.gumbel_scale * gumbel_noise(rng_state);
        base[i] = log_prior(priors[i]) + gumbel[i];
    }
    std::vector<char> chosen(n, 0);
    std::vector<std::size_t> active;
    for (const std::size_t index : forced) {
        if (chosen[index] == 0) {
            chosen[index] = 1;
            active.push_back(index);
        }
    }
    std::vector<std::size_t> by_base(n);
    for (std::size_t i = 0; i < n; ++i)
        by_base[i] = i;
    std::sort(by_base.begin(), by_base.end(), [&](const std::size_t a, const std::size_t b) {
        if (base[a] != base[b])
            return base[a] > base[b];
        return a < b;
    });
    for (const std::size_t index : by_base) {
        if (active.size() >= config.candidate_count)
            break;
        if (chosen[index] == 0) {
            chosen[index] = 1;
            active.push_back(index);
        }
    }
    std::vector<std::size_t> by_gumbel(n);
    for (std::size_t i = 0; i < n; ++i)
        by_gumbel[i] = i;
    std::sort(by_gumbel.begin(), by_gumbel.end(), [&](const std::size_t a, const std::size_t b) {
        if (gumbel[a] != gumbel[b])
            return gumbel[a] > gumbel[b];
        return a < b;
    });
    std::size_t quota_added = 0;
    for (const std::size_t index : by_gumbel) {
        if (quota_added >= config.quota)
            break;
        if (chosen[index] == 0) {
            chosen[index] = 1;
            active.push_back(index);
            ++quota_added;
        }
    }
    std::vector<std::uint64_t> visits(n, 0);
    std::vector<double> value_sum(n, 0.0);
    auto completed_q = [&](const std::size_t index) {
        if (visits[index] == 0)
            return root_value;
        return value_sum[index] / static_cast<double>(visits[index]);
    };
    auto max_visits = [&]() {
        std::uint64_t best = 0;
        for (const std::size_t index : active)
            best = std::max(best, visits[index]);
        return static_cast<double>(best);
    };
    auto score_of = [&](const std::size_t index) {
        const double sigma = (config.c_visit + max_visits()) * config.c_scale;
        return base[index] + sigma * completed_q(index);
    };
    std::vector<RootEvidence> evidence;
    auto refresh_scores = [&]() {
        for (auto& item : evidence) {
            item.visits = visits[item.index];
            item.mean_q = completed_q(item.index);
            item.score = score_of(item.index);
        }
    };
    std::vector<std::size_t> in_play = active;
    std::sort(in_play.begin(), in_play.end(), [&](const std::size_t a, const std::size_t b) {
        if (base[a] != base[b])
            return base[a] > base[b];
        return a < b;
    });
    if (budget < in_play.size())
        in_play.resize(static_cast<std::size_t>(budget));
    for (const std::size_t index : active) {
        RootEvidence item;
        item.index = index;
        item.prior = priors[index];
        item.gumbel = gumbel[index];
        evidence.push_back(item);
    }
    if (budget == 0 || in_play.empty()) {
        refresh_scores();
        sort_by_score_desc(evidence);
        result.candidates = evidence;
        result.selected = evidence.empty() ? std::nullopt : std::optional<std::size_t>(evidence.front().index);
        result.stop_reason = StopReason::budget_exhausted;
        result.fallback_used = true;
        return result;
    }
    std::vector<std::size_t> survivors = in_play;
    std::vector<std::size_t> pool = survivors;
    std::uint64_t used = 0;
    std::optional<StopReason> stop;
    std::size_t rounds_total = 0;
    for (std::size_t m = survivors.size(); m > 1; m = (m + 1) / 2)
        ++rounds_total;
    std::size_t round = 0;
    auto sync_evidence = [&]() {
        for (auto& item : evidence) {
            item.evaluated = std::find(in_play.begin(), in_play.end(), item.index) != in_play.end();
        }
        refresh_scores();
        sort_by_score_desc(evidence);
    };
    // {
    //   責務: [run_visits: 訪問列を順に評価し、結果を訪問回数と価値の和へ反映する],
    //   処理: [1: 予算・期限・取消を、評価1回ごとに確かめる] [2: chunk_for の大きさで evaluate を呼ぶ] [3: 値を検査して反映する],
    //   引数: [sequence: 訪問する添字の列（順序を保つ）],
    //   戻り値: [done: 実際に反映した訪問数],
    //   副作用: [visits・value_sum・used・stop・result.evaluate_calls を更新する],
    //   エラー: [評価結果の長さ違い・範囲外の値は invalid_argument]
    // }
    auto run_visits = [&](const std::vector<std::size_t>& sequence) -> std::size_t {
        std::size_t done = 0;
        while (done < sequence.size()) {
            if (used >= budget)
                break;
            stop = stop_by_control(control);
            if (stop.has_value())
                break;
            const std::size_t pending = sequence.size() - done;
            const std::size_t chunk = std::min(std::max<std::size_t>(1, chunk_for(pending)), pending);
            const std::span<const std::size_t> part(sequence.data() + done, chunk);
            const std::vector<double> values = evaluate(part);
            if (values.size() != chunk)
                throw std::invalid_argument("evaluate must return one value per visit");
            ++result.evaluate_calls;
            for (std::size_t k = 0; k < chunk; ++k) {
                check_simulate_value(values[k]);
                ++visits[part[k]];
                value_sum[part[k]] += values[k];
                ++used;
            }
            done += chunk;
        }
        return done;
    };
    while (survivors.size() > 1 && used < budget && !stop.has_value()) {
        const std::size_t rounds_left = rounds_total > round ? rounds_total - round : 1;
        const std::uint64_t remaining = budget - used;
        const std::uint64_t round_budget = std::max<std::uint64_t>(1, remaining / rounds_left);
        const std::uint64_t per = std::max<std::uint64_t>(1, round_budget / survivors.size());
        const std::uint64_t planned = per * survivors.size();
        const std::uint64_t target = std::min(planned, remaining);
        std::uint64_t position = 0;
        while (position < target && !stop.has_value()) {
            const std::size_t count =
                static_cast<std::size_t>(std::min<std::uint64_t>(target - position, kMaxSequence));
            std::vector<std::size_t> sequence;
            sequence.reserve(count);
            for (std::size_t i = 0; i < count; ++i)
                sequence.push_back(survivors[static_cast<std::size_t>((position + i) / per)]);
            const std::size_t done = run_visits(sequence);
            position += done;
            if (done < count)
                break;
        }
        if (position < planned)
            break;
        ++result.completed_rounds;
        std::vector<std::size_t> ranked = survivors;
        refresh_scores();
        std::sort(ranked.begin(), ranked.end(), [&](const std::size_t a, const std::size_t b) {
            const double sa = score_of(a);
            const double sb = score_of(b);
            if (sa != sb)
                return sa > sb;
            return a < b;
        });
        ranked.resize((ranked.size() + 1) / 2);
        survivors = ranked;
        pool = survivors;
        ++round;
    }
    if (!stop.has_value()) {
        while (used < budget && !survivors.empty() && !stop.has_value()) {
            const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(budget - used, kMaxSequence));
            const std::vector<std::size_t> sequence(count, survivors.front());
            if (run_visits(sequence) < count)
                break;
        }
    }
    sync_evidence();
    std::optional<std::size_t> best;
    double best_score = -std::numeric_limits<double>::infinity();
    for (const std::size_t index : pool) {
        // 最終手は、設定に応じて Gumbel 雑音を含めた score か、含めない事前確率の対数の score で選ぶ。
        const double prior_term = config.final_gumbel_noise ? base[index] : log_prior(priors[index]);
        const double s = prior_term + (config.c_visit + max_visits()) * config.c_scale * completed_q(index);
        if (!best.has_value() || s > best_score || (s == best_score && index < *best)) {
            best = index;
            best_score = s;
        }
    }
    result.selected = best;
    result.candidates = evidence;
    result.simulations_used = used;
    if (stop.has_value()) {
        result.stop_reason = *stop;
    } else {
        result.stop_reason = StopReason::completed;
    }
    if (result.stop_reason == StopReason::completed && used < budget)
        result.stop_reason = StopReason::budget_exhausted;
    if (best.has_value() && used > 0) {
        result.confidence = static_cast<double>(visits[*best]) / static_cast<double>(used);
    }
    result.marginal_value_estimate = 1.0 - result.confidence;
    result.fallback_used = used == 0;
    return result;
}

// {
//   責務: [search: 根の合法手から有望な手を選ぶ（Gumbel候補選択と Sequential Halving）],
//   処理: [1: 入力を検証する] [2: 固定seedのGumbel雑音で候補を選び、強制候補と救済枠を加える] [3: 予算が候補数未満なら候補を縮小する] [4: round ごとに予算を配分し、半数に絞る] [5: 期限・取消・予算切れで停止し、完了 round の生き残りから選ぶ],
//   引数: [priors: 根の合法手ごとの事前確率] [forced: 必ず候補に入れる手の添字] [root_value: 根の評価値] [budget: 使うシミュレーション数の上限] [seed: Gumbel雑音の再現seed] [simulate: 1回のシミュレーション] [control: 期限と取消],
//   戻り値: [result: 選んだ手・候補証拠・停止理由],
//   副作用: [simulate を呼ぶ],
//   エラー: [不正な事前確率・評価値・範囲外の添字・simulate が範囲外の値を返した場合は invalid_argument]
// }
SearchResult GumbelRootSearch::search(std::span<const double> priors, std::span<const std::size_t> forced,
                                      double root_value, std::uint64_t budget, std::uint64_t seed,
                                      const SimulateFn& simulate, const SearchControl& control) const {
    // 逐次の版は1回の評価で1回のシミュレーションを行う（推論のまとめは行わない）。
    const EvaluateVisits evaluate = [&simulate](std::span<const std::size_t> indices) {
        std::vector<double> values;
        values.reserve(indices.size());
        for (const std::size_t index : indices)
            values.push_back(simulate(index));
        return values;
    };
    const ChunkSize one_by_one = [](std::size_t) { return std::size_t{1}; };
    return run_search_core(config_, priors, forced, root_value, budget, seed, evaluate, one_by_one, control);
}

// {
//   責務: [search_batched: search と同じ探索を、推論をまとめて行う版で実行する（adaptive batching の接続点）],
//   処理: [1: search と同じ候補選択・予算配分を行う] [2: 訪問の順序は変えず、plan_batch が決めた大きさ（上限 limits.max_batch）ごとに推論を呼ぶ] [3: 期限・取消は推論の呼び出しごとに確かめる],
//   引数: [priors: 根の合法手ごとの事前確率] [forced: 必ず候補に入れる手の添字] [root_value: 根の評価値] [budget: 使うシミュレーション数の上限] [seed: Gumbel雑音の再現seed] [simulate_batch: まとめた推論] [limits: バッチ上限と最大待ち] [latency_ms: 推論1回の遅延の見積もり（ミリ秒）] [control: 期限と取消],
//   戻り値: [result: search と同じ形の結果（evaluate_calls に推論の回数）],
//   副作用: [simulate_batch を呼ぶ],
//   エラー: [search と同じ入力エラー。simulate_batch の戻りの長さ違い・範囲外の値は invalid_argument。limits.max_batch が0なら invalid_argument]
// }
SearchResult GumbelRootSearch::search_batched(std::span<const double> priors, std::span<const std::size_t> forced,
                                              double root_value, std::uint64_t budget, std::uint64_t seed,
                                              const BatchSimulateFn& simulate_batch, const BatchLimits& limits,
                                              double latency_ms, const SearchControl& control) const {
    if (limits.max_batch == 0)
        throw std::invalid_argument("max_batch must be at least 1");
    const EvaluateVisits evaluate = [&simulate_batch](std::span<const std::size_t> indices) {
        return simulate_batch(indices);
    };
    // 1回の推論に載せる訪問数は、残りの訪問数と期限から plan_batch で決める。
    const ChunkSize planned_chunk = [&limits, latency_ms, &control](std::size_t pending) {
        BatchSignals signals;
        signals.pending_nodes = pending;
        signals.latency_ms = latency_ms;
        signals.remaining_ms = remaining_ms_of(control);
        return plan_batch(signals, limits).batch_size;
    };
    return run_search_core(config_, priors, forced, root_value, budget, seed, evaluate, planned_chunk, control);
}

// {
//   責務: [config: 設定値を返す],
//   戻り値: [config: 設定値の参照],
//   副作用: [なし],
//   エラー: [なし]
// }
const GumbelConfig& GumbelRootSearch::config() const noexcept {
    return config_;
}

// {
//   責務: [PuctRootBaseline: 探索係数を指定して作る],
//   引数: [exploration: 探索係数 c（0以上の有限値）],
//   戻り値: [baseline: 作った比較対象],
//   副作用: [なし],
//   エラー: [cが負または非有限なら invalid_argument]
// }
PuctRootBaseline::PuctRootBaseline(const double exploration) : exploration_(exploration) {
    require_nonnegative_finite(exploration_, "exploration must be finite and non-negative");
}

// {
//   責務: [search: PUCT で予算分のシミュレーションを配分し、訪問の最も多い手を選ぶ],
//   処理: [1: 入力を検証する] [2: 各回で完成Q + c * prior * sqrt(N) / (1 + n) の最大を選ぶ] [3: 期限・取消で停止する] [4: 訪問最大の手を選ぶ],
//   引数: [priors: 根の合法手ごとの事前確率] [root_value: 根の評価値] [budget: 使うシミュレーション数の上限] [simulate: 1回のシミュレーション] [control: 期限と取消],
//   戻り値: [result: 選んだ手・候補証拠・停止理由],
//   副作用: [simulate を呼ぶ],
//   エラー: [不正な入力は invalid_argument]
// }
SearchResult PuctRootBaseline::search(std::span<const double> priors, const double root_value,
                                      const std::uint64_t budget, const SimulateFn& simulate,
                                      const SearchControl& control) const {
    validate_priors(priors);
    require_value_range(root_value, "root_value must be finite and in [-1, 1]");

    SearchResult result;
    const std::size_t n = priors.size();
    if (n == 0) {
        result.stop_reason = StopReason::no_candidates;
        return result;
    }

    std::vector<std::uint64_t> visits(n, 0);
    std::vector<double> value_sum(n, 0.0);
    std::uint64_t used = 0;
    std::optional<StopReason> stop;
    while (used < budget) {
        stop = stop_by_control(control);
        if (stop.has_value())
            break;
        const double sqrt_total = std::sqrt(static_cast<double>(used + 1));
        std::size_t pick = 0;
        double pick_score = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < n; ++i) {
            const double q = visits[i] == 0 ? root_value : value_sum[i] / static_cast<double>(visits[i]);
            const double s = q + exploration_ * priors[i] * sqrt_total / (1.0 + static_cast<double>(visits[i]));
            if (i == 0 || s > pick_score) {
                pick = i;
                pick_score = s;
            }
        }
        const double value = simulate(pick);
        check_simulate_value(value);
        ++visits[pick];
        value_sum[pick] += value;
        ++used;
    }

    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < n; ++i) {
        RootEvidence item;
        item.index = i;
        item.prior = priors[i];
        item.visits = visits[i];
        item.mean_q = visits[i] == 0 ? root_value : value_sum[i] / static_cast<double>(visits[i]);
        item.score = item.mean_q;
        item.evaluated = true;
        result.candidates.push_back(item);
        if (!best.has_value() || visits[i] > visits[*best] ||
            (visits[i] == visits[*best] && item.mean_q > result.candidates[*best].mean_q))
            best = i;
    }
    sort_by_score_desc(result.candidates);
    result.selected = best;
    result.simulations_used = used;
    if (stop.has_value()) {
        result.stop_reason = *stop;
    } else {
        result.stop_reason = budget == 0 ? StopReason::budget_exhausted : StopReason::completed;
    }
    if (best.has_value() && used > 0)
        result.confidence = static_cast<double>(visits[*best]) / static_cast<double>(used);
    result.marginal_value_estimate = 1.0 - result.confidence;
    result.fallback_used = used == 0;
    return result;
}

// {
//   責務: [allocate_budget: 局面の難しさから探索予算（シミュレーション数）を決める],
//   処理: [1: 入力の範囲を検証する] [2: 難しさを重み付きで足し、1で頭打ちにする] [3: 最小と最大の間に線形に写し、整数に丸める],
//   引数: [signals: 局面の入力] [policy: 予算の範囲と重み],
//   戻り値: [budget: シミュレーション数（min_budget 以上 max_budget 以下）],
//   副作用: [なし],
//   エラー: [入力が範囲外・非有限、または min_budget > max_budget なら invalid_argument]
// }
std::uint64_t allocate_budget(const BudgetSignals& signals, const BudgetPolicy& policy) {
    if (policy.min_budget > policy.max_budget)
        throw std::invalid_argument("min_budget must not exceed max_budget");
    require_nonnegative_finite(signals.normalized_entropy, "normalized_entropy must be finite and non-negative");
    require_nonnegative_finite(signals.top_gap, "top_gap must be finite and non-negative");
    require_nonnegative_finite(signals.value_uncertainty, "value_uncertainty must be finite and non-negative");
    require_nonnegative_finite(policy.entropy_weight, "entropy_weight must be finite and non-negative");
    require_nonnegative_finite(policy.gap_weight, "gap_weight must be finite and non-negative");
    require_nonnegative_finite(policy.uncertainty_weight, "uncertainty_weight must be finite and non-negative");
    require_nonnegative_finite(policy.tactical_bonus, "tactical_bonus must be finite and non-negative");

    // 上位候補の差が小さいほど難しい。差は0〜1に収める。
    const double gap_term = 1.0 - std::min(1.0, signals.top_gap);
    double difficulty = policy.entropy_weight * std::min(1.0, signals.normalized_entropy) +
                        policy.gap_weight * gap_term +
                        policy.uncertainty_weight * std::min(1.0, signals.value_uncertainty);
    if (signals.tactical)
        difficulty += policy.tactical_bonus;
    difficulty = std::min(1.0, difficulty);

    const double span = static_cast<double>(policy.max_budget - policy.min_budget);
    const double budget = static_cast<double>(policy.min_budget) + span * difficulty;
    return static_cast<std::uint64_t>(std::llround(budget));
}

// {
//   責務: [plan_batch: 待機ノード数と残り時間からバッチの大きさと待ち時間を決める（残り時間が少ないほど待たない）],
//   処理: [1: 入力を検証する] [2: 待機数を1以上 max_batch 以下に収める] [3: 残り時間の一部と推論遅延の一部のうち小さい方を待ち時間とし、max_wait_ms で頭打ちにする],
//   引数: [signals: 入力] [limits: 上限],
//   戻り値: [plan: バッチ計画],
//   副作用: [なし],
//   エラー: [入力が負または非有限、max_batch が0なら invalid_argument]
// }
BatchPlan plan_batch(const BatchSignals& signals, const BatchLimits& limits) {
    if (limits.max_batch == 0)
        throw std::invalid_argument("max_batch must be at least 1");
    require_nonnegative_finite(signals.latency_ms, "latency_ms must be finite and non-negative");
    require_finite(signals.remaining_ms, "remaining_ms must be finite");
    require_nonnegative_finite(limits.max_wait_ms, "max_wait_ms must be finite and non-negative");

    BatchPlan plan;
    plan.batch_size = std::clamp<std::size_t>(signals.pending_nodes, 1, limits.max_batch);
    if (plan.batch_size >= limits.max_batch || signals.remaining_ms <= 0.0) {
        plan.wait_ms = 0.0;
        return plan;
    }
    // 待ちは残り時間の10%と推論遅延の25%の小さい方にし、上限で頭打ちにする。
    const double by_remaining = signals.remaining_ms * 0.1;
    const double by_latency = signals.latency_ms * 0.25;
    plan.wait_ms = std::min({by_remaining, by_latency, limits.max_wait_ms});
    return plan;
}

// {
//   責務: [default_manifest: 既定の公式 manifest（v1）を返す],
//   処理: [1: Issue #312 の部品・simulation 点・時間帯を並べる],
//   引数: [なし],
//   戻り値: [manifest: 既定の manifest],
//   副作用: [なし],
//   エラー: [なし]
// }
EgoGuitarManifest default_manifest() {
    EgoGuitarManifest manifest;
    manifest.id = "ego_guitar";
    manifest.display_name = "エゴギターマシーン";
    manifest.version = "v1";
    manifest.issue = "#312";
    manifest.official = true;
    manifest.generic_preset_reference = "#302";
    manifest.components = {
        "gumbel_root",       "sequential_halving", "puct_baseline",    "budget_allocator",
        "adaptive_batching", "tactical_rescue",    "deadline_control", "merry_slime_expert_interface",
    };
    manifest.budget_points = {10, 16, 32, 64, 128, 256};
    manifest.time_bands = {"10-50ms", "50-200ms", "0.2-1s", "1s+"};
    return manifest;
}

// {
//   責務: [validate_manifest: manifest の必須項目と値の範囲を検証する],
//   処理: [1: 識別子・版・Issue が空でないか確かめる] [2: 公式個体で汎用Preset参照が無いときは拒否する] [3: 部品・時間帯が空でなく、simulation 点が昇順で正の値か確かめる],
//   引数: [manifest: 検証する manifest],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正なら invalid_argument]
// }
void validate_manifest(const EgoGuitarManifest& manifest) {
    if (manifest.id.empty() || manifest.version.empty() || manifest.issue.empty())
        throw std::invalid_argument("manifest id, version and issue must not be empty");
    if (manifest.official && manifest.generic_preset_reference.empty())
        throw std::invalid_argument("official manifest must reference a generic preset");
    if (manifest.components.empty() || manifest.time_bands.empty())
        throw std::invalid_argument("manifest components and time_bands must not be empty");
    if (manifest.budget_points.empty())
        throw std::invalid_argument("manifest budget_points must not be empty");
    std::uint64_t previous = 0;
    for (const std::uint64_t point : manifest.budget_points) {
        if (point == 0 || point <= previous)
            throw std::invalid_argument("budget_points must be positive and strictly increasing");
        previous = point;
    }
}

} // namespace kadoka::ego_guitar
