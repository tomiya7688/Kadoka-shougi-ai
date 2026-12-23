#include "kadoka/sampled_proposal/sampled_proposal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <vector>

namespace kadoka::sampled_proposal {

namespace {

/* {
  "責務": "unit_interval: 乱数源から [0, 1) の一様な値を作る（処理系に依存しない式で作る）",
  "処理": "64 bit の乱数の上位 53 bit を 2^53 で割る",
  "引数": { "rng": "乱数源（状態が進む）" },
  "戻り値": "[0, 1) の値",
  "副作用": "乱数源の状態が 1 回進む",
  "エラー": "なし"
} */
double unit_interval(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

/* {
  "責務": "check_finite: 値が有限であることを確かめる",
  "処理": "有限でなければ invalid_argument を送出する",
  "引数": { "value": "検査する値", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 有限でない場合"
} */
void check_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": "check_probability: 値が 0 以上 1 以下の有限な確率であることを確かめる",
  "処理": "範囲外なら invalid_argument を送出する",
  "引数": { "value": "検査する値", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 範囲外の場合"
} */
void check_probability(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(message);
}

} // namespace

/* {
  "責務": "normalize_priors: 事前確率を検査し、合計 1 の提案分布の元にする",
  "処理": [
    "1: 空でないこと、各値が有限で非負なことを確かめる",
    "2: 合計が有限で正であることを確かめる",
    "3: 合計で割って正規化する"
  ],
  "引数": { "raw": "非負の事前確率（行動番号順）" },
  "戻り値": "合計 1 の確率",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 空、非有限、負、または合計が 0 の場合"
} */
std::vector<double> normalize_priors(std::span<const double> raw) {
    if (raw.empty())
        throw std::invalid_argument("事前確率が空です");
    for (const double value : raw) {
        check_finite(value, "事前確率が有限ではありません");
        if (value < 0.0)
            throw std::invalid_argument("事前確率が負です");
    }
    const double total = std::accumulate(raw.begin(), raw.end(), 0.0);
    check_finite(total, "事前確率の合計が有限ではありません");
    if (!(total > 0.0))
        throw std::invalid_argument("事前確率の合計が 0 です");
    std::vector<double> normalized;
    normalized.reserve(raw.size());
    for (const double value : raw)
        normalized.push_back(value / total);
    return normalized;
}

/* {
  "責務": "validate_config: 設定値の範囲を確かめる",
  "処理": [
    "1: base_k が 1 以上で、max_k が base_k 以上であることを確かめる",
    "2: uniform_mix と audit_rate が 0 以上 1 以下であることを確かめる",
    "3: uncertainty_threshold が有限であることを確かめる"
  ],
  "引数": { "config": "検査する設定値" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 範囲外の値がある場合"
} */
void validate_config(const ProposalConfig& config) {
    if (config.base_k < 1)
        throw std::invalid_argument("base_k は 1 以上が必要です");
    if (config.max_k < config.base_k)
        throw std::invalid_argument("max_k は base_k 以上が必要です");
    check_probability(config.uniform_mix, "uniform_mix は 0 以上 1 以下が必要です");
    check_probability(config.audit_rate, "audit_rate は 0 以上 1 以下が必要です");
    check_finite(config.uncertainty_threshold, "uncertainty_threshold は有限が必要です");
}

/* {
  "責務": "expanded_k: 不確かさに応じて、今回引く回数を決める",
  "処理": [
    "1: 不確かさが閾値以下なら base_k を返す",
    "2: 閾値を超えるなら base_k + expand_step を返し、max_k で頭打ちにする"
  ],
  "引数": { "config": "設定値", "uncertainty": "現局面の有限の不確かさ" },
  "戻り値": "引く回数（base_k 以上、max_k 以下）",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 不確かさが有限でない場合、または設定値が範囲外の場合"
} */
std::size_t expanded_k(const ProposalConfig& config, const double uncertainty) {
    validate_config(config);
    check_finite(uncertainty, "不確かさは有限が必要です");
    if (uncertainty <= config.uncertainty_threshold)
        return config.base_k;
    const std::size_t widened = config.base_k + config.expand_step;
    return std::min(widened, config.max_k);
}

/* {
  "責務": "proposal_distribution: 提案分布 β = (1-ε)π + ε/N を作る",
  "処理": "π の各値を (1-ε) 倍し、一様な ε/N を足す",
  "引数": { "priors": "正規化済みの方策 π", "uniform_mix": "一様混合率 ε（0 以上 1 以下）" },
  "戻り値": "合計 1 の提案分布 β",
  "副作用": "なし",
  "エラー": "std::invalid_argument: priors が空、負・非有限を含む、または ε が範囲外の場合"
} */
std::vector<double> proposal_distribution(std::span<const double> priors, const double uniform_mix) {
    check_probability(uniform_mix, "uniform_mix は 0 以上 1 以下が必要です");
    if (priors.empty())
        throw std::invalid_argument("方策が空です");
    const double count = static_cast<double>(priors.size());
    std::vector<double> beta;
    beta.reserve(priors.size());
    for (const double pi : priors) {
        check_finite(pi, "方策の確率が有限ではありません");
        if (pi < 0.0)
            throw std::invalid_argument("方策の確率が負です");
        beta.push_back((1.0 - uniform_mix) * pi + uniform_mix / count);
    }
    return beta;
}

/* {
  "責務": "importance_weight: 1 回の引きに対する重要度の補正 ρ(a) = π(a) / β(a) を返す",
  "処理": "β(a) が正で有限、π(a) が非負で有限であることを確かめ、比を返す",
  "引数": { "pi": "方策の確率 π(a)", "beta": "提案分布の確率 β(a)" },
  "戻り値": "ρ(a) = π(a) / β(a)",
  "副作用": "なし",
  "エラー": "std::invalid_argument: β が正でない・有限でない、または π が負・有限でない場合"
} */
double importance_weight(const double pi, const double beta) {
    check_finite(pi, "π が有限ではありません");
    check_finite(beta, "β が有限ではありません");
    if (pi < 0.0)
        throw std::invalid_argument("π が負です");
    if (!(beta > 0.0))
        throw std::invalid_argument("β が正ではありません");
    return pi / beta;
}

/* {
  "責務": "coverage_mass: 候補集合が方策の確率質量をどれだけ覆うかを返す",
  "処理": "候補の行動番号（重複は 1 回だけ数える）について π の和を取る",
  "引数": { "priors": "正規化済みの方策 π", "actions": "候補の行動番号の一覧" },
  "戻り値": "0 以上 1 以下の被覆率",
  "副作用": "なし",
  "エラー": "std::out_of_range: 行動番号が範囲外の場合"
} */
double coverage_mass(std::span<const double> priors, std::span<const std::size_t> actions) {
    std::vector<bool> seen(priors.size(), false);
    double covered = 0.0;
    for (const std::size_t action : actions) {
        if (action >= priors.size())
            throw std::out_of_range("行動番号が範囲外です");
        if (seen[action])
            continue;
        seen[action] = true;
        covered += priors[action];
    }
    return covered;
}

/* {
  "責務": "reduction_ratio: 全合法手に対して候補を何割減らしたかを返す",
  "処理": "1 - 候補数 / 行動数 を返す",
  "引数": { "action_count": "行動数 N（1 以上）", "proposed_count": "候補数（N 以下）" },
  "戻り値": "0 以上 1 以下の削減率",
  "副作用": "なし",
  "エラー": "std::invalid_argument: N が 0、または候補数が N を超える場合"
} */
double reduction_ratio(const std::size_t action_count, const std::size_t proposed_count) {
    if (action_count == 0)
        throw std::invalid_argument("行動数は 1 以上が必要です");
    if (proposed_count > action_count)
        throw std::invalid_argument("候補数は行動数以下が必要です");
    return 1.0 - static_cast<double>(proposed_count) / static_cast<double>(action_count);
}

/* {
  "責務": "importance_corrected_mean: 引いた行動の標本から、方策 π による期待値を重要度補正付きで推定する",
  "処理": "K 回の引き a_k について (1/K) Σ ρ(a_k) f(a_k) を返す。ρ = π / β",
  "引数": {
    "priors": "正規化済みの方策 π",
    "proposal": "提案分布 β（priors と同じ長さ）",
    "drawn": "引いた行動番号の列（重複を含む）",
    "values": "行動ごとの値 f（priors と同じ長さ）"
  },
  "戻り値": "推定値。drawn が空なら 0.0",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 長さの不一致、値が有限でない、β が正でない行動を引いた場合など。std::out_of_range: 行動番号が範囲外の場合"
} */
double importance_corrected_mean(std::span<const double> priors, std::span<const double> proposal,
                                 std::span<const std::size_t> drawn, std::span<const double> values) {
    if (proposal.size() != priors.size() || values.size() != priors.size())
        throw std::invalid_argument("π、β、f の長さが一致しません");
    if (drawn.empty())
        return 0.0;
    double sum = 0.0;
    for (const std::size_t action : drawn) {
        if (action >= priors.size())
            throw std::out_of_range("行動番号が範囲外です");
        check_finite(values[action], "値 f が有限ではありません");
        sum += importance_weight(priors[action], proposal[action]) * values[action];
    }
    return sum / static_cast<double>(drawn.size());
}

/* {
  "責務": "ProposalSampler: 設定と seed から候補提案器を作る",
  "引数": { "config": "設定値", "seed": "乱数の seed" },
  "戻り値": "提案器",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 設定値が範囲外の場合"
} */
ProposalSampler::ProposalSampler(ProposalConfig config, const std::uint64_t seed) : config_(config), rng_(seed) {
    validate_config(config_);
}

/* {
  "責務": "propose: 方策の確率と不確かさから、今回の候補集合を作る",
  "処理": [
    "1: priors を正規化し、提案分布 β を作る",
    "2: expanded_k で引く回数を決める",
    "3: β から引き、重複を除いた候補集合を作る",
    "4: audit_rate の確率で提案の外から監査手を選ぶ"
  ],
  "引数": { "priors": "行動番号順の方策の非負の確率", "uncertainty": "現局面の有限の不確かさ" },
  "戻り値": "候補提案の結果",
  "副作用": "乱数源の状態が進む",
  "エラー": "std::invalid_argument: priors または不確かさが不正な場合"
} */
Proposal ProposalSampler::propose(std::span<const double> priors, const double uncertainty) {
    const std::vector<double> pi = normalize_priors(priors);
    const std::vector<double> beta = proposal_distribution(pi, config_.uniform_mix);
    const std::size_t k = expanded_k(config_, uncertainty);

    // 累積分布を作る。確率 0 の行動は累積が増えないので引かれない。
    std::vector<double> cumulative(beta.size());
    std::partial_sum(beta.begin(), beta.end(), cumulative.begin());
    const double total = cumulative.back();
    std::size_t last_positive = 0;
    for (std::size_t i = 0; i < beta.size(); ++i) {
        if (beta[i] > 0.0)
            last_positive = i;
    }

    Proposal result;
    result.k_used = k;
    result.draws = k;
    result.sampling_probability = beta;
    std::vector<bool> seen(pi.size(), false);
    for (std::size_t draw = 0; draw < k; ++draw) {
        const double point = unit_interval(rng_) * total;
        const auto found = std::upper_bound(cumulative.begin(), cumulative.end(), point);
        std::size_t action = static_cast<std::size_t>(found - cumulative.begin());
        if (action >= pi.size())
            action = last_positive; // 丸め誤差で末尾を越えた時は、確率が正の最後の行動にする。
        if (!seen[action]) {
            seen[action] = true;
            result.actions.push_back(action);
        }
    }

    // 監査: 確率 audit_rate で、提案されなかった行動から一様に 1 手を選ぶ。
    const bool audit = unit_interval(rng_) < config_.audit_rate;
    if (audit) {
        std::vector<std::size_t> outside;
        for (std::size_t i = 0; i < seen.size(); ++i) {
            if (!seen[i])
                outside.push_back(i);
        }
        if (!outside.empty()) {
            const double pick = unit_interval(rng_) * static_cast<double>(outside.size());
            std::size_t index = static_cast<std::size_t>(pick);
            index = std::min(index, outside.size() - 1);
            result.audit_action = outside[index];
        }
    }
    return result;
}

/* {
  "責務": "propose_from: ProposalSource から方策と不確かさを取り出し、提案器に渡す",
  "処理": "source.priors() と source.uncertainty() を取り、sampler.propose へ渡す",
  "引数": { "sampler": "候補提案器", "source": "方策と不確かさの供給元" },
  "戻り値": "候補提案の結果",
  "副作用": "乱数源の状態が進む",
  "エラー": "std::invalid_argument: 供給元の値が不正な場合"
} */
Proposal propose_from(ProposalSampler& sampler, const ProposalSource& source) {
    const std::vector<double> priors = source.priors();
    const double uncertainty = source.uncertainty();
    return sampler.propose(priors, uncertainty);
}

} // namespace kadoka::sampled_proposal
