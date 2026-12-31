#include "kadoka/gumbel_root/gumbel_root_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <vector>

namespace kadoka::gumbel_root {
namespace {

// {
//   責務: [Candidate: 根の1候補の探索途中の状態（手・Gumbel込みの事前スコア・訪問数・評価の合計）を保持する],
//   フィールド: [action: 合法手の添字] [prior_score: Gumbel noise と policy 対数確率の和] [visits: 評価回数] [value_sum: 評価値の合計]
// }
struct Candidate {
    std::size_t action = 0;
    double prior_score = 0.0;
    std::uint32_t visits = 0;
    double value_sum = 0.0;

    // {
    //   責務: [score: 事前スコアに評価の係数付き平均を足した、残す順位の値を返す],
    //   処理: [1: 訪問0なら平均を0とする] [2: prior + scale * 平均を返す],
    //   引数: [scale: 評価値に掛ける係数],
    //   戻り値: [score: 順位の値],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double score(double scale) const {
        const double mean = visits == 0 ? 0.0 : value_sum / static_cast<double>(visits);
        return prior_score + scale * mean;
    }
};

// {
//   責務: [validate_config: 根探索の固定条件が有効かを確かめる],
//   処理: [1: 予算と初期候補数が1以上か確かめる] [2: value_scaleが0以上の有限値か確かめる],
//   引数: [config: 検査する固定条件],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件に合わない時はinvalid_argument]
// }
void validate_config(const RootSearchConfig& config) {
    if (config.budget == 0)
        throw std::invalid_argument("gumbel root: budget must be >= 1");
    if (config.initial_candidates == 0)
        throw std::invalid_argument("gumbel root: initial_candidates must be >= 1");
    if (!std::isfinite(config.value_scale) || config.value_scale < 0.0)
        throw std::invalid_argument("gumbel root: value_scale must be finite and >= 0");
}

// {
//   責務: [open_uniform: 乱数機から (0,1) の一様乱数を作る（標準ライブラリの分布に依存しない形）],
//   処理: [1: 64bitの乱数の上位53bitを使う] [2: 中点を足して0と1を含まない値にする],
//   引数: [gen: 乱数機],
//   戻り値: [u: (0,1) の値],
//   副作用: [乱数機の状態が1つ進む],
//   エラー: [なし]
// }
double open_uniform(std::mt19937_64& gen) {
    const std::uint64_t x = gen();
    return (static_cast<double>(x >> 11) + 0.5) / 9007199254740992.0;
}

// {
//   責務: [ranks_before: 候補aが候補bより先に並ぶかを返す（スコアの降順・同点は合法手の添字の昇順）],
//   処理: [1: スコアが大きい方を先にする] [2: 同点なら合法手の添字が小さい方を先にする],
//   引数: [a: 候補a] [b: 候補b] [scale: 評価値に掛ける係数] [use_visits: trueなら評価込みのスコア、falseなら事前スコア],
//   戻り値: [before: aを先にするならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool ranks_before(const Candidate& a, const Candidate& b, double scale, bool use_visits) {
    const double sa = use_visits ? a.score(scale) : a.prior_score;
    const double sb = use_visits ? b.score(scale) : b.prior_score;
    if (sa != sb)
        return sa > sb;
    return a.action < b.action;
}

// {
//   責務: [ceil_log2: 2以上の候補数を残すのに必要な半減の回数を返す],
//   処理: [1: 2のべき乗が候補数に届くまで数える],
//   引数: [count: 候補数（1以上）],
//   戻り値: [rounds: ceil(log2(count))。1なら0],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint32_t ceil_log2(std::size_t count) {
    std::uint32_t rounds = 0;
    std::size_t reach = 1;
    while (reach < count) {
        reach <<= 1;
        ++rounds;
    }
    return rounds;
}

// {
//   責務: [choose_best: 残候補から最終的な1手を選ぶ（評価済みの候補はスコア、未評価の候補は事前スコアで比べる）],
//   処理: [1: 評価済みの候補があれば、その中でスコアが最良のものを選ぶ] [2: 無ければ事前スコアが最良のものを選ぶ],
//   引数: [survivors: 残候補（空でないこと）] [scale: 評価値に掛ける係数],
//   戻り値: [action: 選んだ合法手の添字],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t choose_best(const std::vector<Candidate>& survivors, double scale) {
    const Candidate* best = nullptr;
    for (const Candidate& c : survivors) {
        if (c.visits == 0)
            continue;
        if (best == nullptr || ranks_before(c, *best, scale, true))
            best = &c;
    }
    if (best != nullptr)
        return best->action;
    best = &survivors.front();
    for (const Candidate& c : survivors) {
        if (ranks_before(c, *best, scale, false))
            best = &c;
    }
    return best->action;
}

} // namespace

// {
//   責務: [search_root: 根の合法手をGumbel noiseと逐次半減で絞り、予算内で評価して着手を1つ返す],
//   処理: [1: 固定条件と入力を検証する] [2: seedからGumbel noiseを作り、事前スコアを作る] [3: 事前スコア上位をm件（予算と合法手数以下）残す] [4: 残候補が2以上ある間、残予算を各round・各候補に配分して評価する] [5: 評価後に上位の半分を残す] [6: 取消されたら評価済みの候補から選ぶ],
//   引数: [logits: 合法手ごとのpolicy対数確率] [config: 固定条件] [value: 評価値の関数] [cancel: 取消判定（省略可）],
//   戻り値: [result: 選んだ手と統計。合法手が無ければnullopt],
//   副作用: [valueとcancelを呼び出す],
//   エラー: [予算0・初期候補0・value_scale不正・logitsの非有限値・評価値の非有限値はinvalid_argument]
// }
std::optional<RootSearchResult> search_root(std::span<const double> logits, const RootSearchConfig& config,
                                            const RootValueFn& value, const RootCancelFn& cancel) {
    validate_config(config);
    for (const double logit : logits) {
        if (!std::isfinite(logit))
            throw std::invalid_argument("gumbel root: logits must be finite");
    }
    if (logits.empty())
        return std::nullopt;

    // 補足: 合法手ごとに固定順で noise を作るため、候補数を変えても同じ添字には同じ noise が割り当てられる。
    std::mt19937_64 gen(config.seed);
    std::vector<Candidate> all;
    all.reserve(logits.size());
    for (std::size_t i = 0; i < logits.size(); ++i) {
        const double gumbel = -std::log(-std::log(open_uniform(gen)));
        all.push_back(Candidate{i, gumbel + logits[i], 0, 0.0});
    }

    // 補足: 予算が候補数未満なら候補数を予算まで縮小する。
    const std::size_t initial = std::min<std::size_t>(
        {static_cast<std::size_t>(config.initial_candidates), logits.size(), static_cast<std::size_t>(config.budget)});
    std::stable_sort(all.begin(), all.end(), [&](const Candidate& a, const Candidate& b) {
        return ranks_before(a, b, config.value_scale, false);
    });
    std::vector<Candidate> survivors(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(initial));

    RootSearchResult result;
    std::uint32_t remaining = config.budget;

    // 補足: 評価を1回行う。取消されたら false を返す。評価値が非有限なら例外を送出する。
    auto evaluate_once = [&](Candidate& candidate) -> bool {
        if (cancel && cancel()) {
            result.cancelled = true;
            return false;
        }
        const double v = value(candidate.action);
        if (!std::isfinite(v))
            throw std::invalid_argument("gumbel root: value must be finite");
        candidate.visits += 1;
        candidate.value_sum += v;
        remaining -= 1;
        result.evaluations += 1;
        return true;
    };

    while (survivors.size() > 1 && remaining > 0 && !result.cancelled) {
        // 補足: 残予算が候補数に足りない時は、評価済みの候補のうちスコア上位だけを残す。
        if (remaining < survivors.size()) {
            std::stable_sort(survivors.begin(), survivors.end(), [&](const Candidate& a, const Candidate& b) {
                return ranks_before(a, b, config.value_scale, true);
            });
            survivors.resize(remaining);
            continue;
        }

        const std::size_t count = survivors.size();
        const std::uint32_t rounds_left = ceil_log2(count);
        const std::uint32_t round_budget = remaining / rounds_left;
        // 補足: remaining >= count のため per >= 1 であり、全残候補が同じ回数ずつ評価される。
        std::uint32_t per = std::max<std::uint32_t>(1, round_budget / static_cast<std::uint32_t>(count));
        per = std::min<std::uint32_t>(per, remaining / static_cast<std::uint32_t>(count));

        for (Candidate& candidate : survivors) {
            for (std::uint32_t k = 0; k < per; ++k) {
                if (!evaluate_once(candidate))
                    break;
            }
            if (result.cancelled)
                break;
        }
        if (result.cancelled)
            break;

        result.rounds_completed += 1;
        std::stable_sort(survivors.begin(), survivors.end(), [&](const Candidate& a, const Candidate& b) {
            return ranks_before(a, b, config.value_scale, true);
        });
        survivors.resize((count + 1) / 2);
    }

    result.action = choose_best(survivors, config.value_scale);
    return result;
}

} // namespace kadoka::gumbel_root
