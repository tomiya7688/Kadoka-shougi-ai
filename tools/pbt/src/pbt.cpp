#include "kadoka/pbt/pbt.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace kadoka::pbt {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを確認する" },
  "処理": ["値が有限なら何もしない", "非有限なら例外を送出する"],
  "引数": { "value": "検査する値", "message": "失敗時の説明" },
  "戻り値": {},
  "エラー": { "invalid_argument": "値が無限大またはNaN" }
}
*/
void require_finite(double value, const char* message) {
    // NaNと無限大は比較が破綻するため、先に拒否する。
    if (!std::isfinite(value)) {
        throw std::invalid_argument(message);
    }
}

/*
{
  "責務": { "validate_fraction": "交代の割合が0より大きく0.5以下であることを確認する" },
  "処理": ["割合が有限かを確認する", "0より大きく0.5以下かを確認する"],
  "引数": { "truncation_fraction": "検査する割合" },
  "戻り値": {},
  "エラー": { "invalid_argument": "割合が範囲外、または非有限" }
}
*/
void validate_fraction(double truncation_fraction) {
    require_finite(truncation_fraction, "交代の割合は有限でなければなりません");
    // 0.5を超えると上位と下位が重なるため拒否する。
    if (truncation_fraction <= 0.0 || truncation_fraction > 0.5) {
        throw std::invalid_argument("交代の割合は0より大きく0.5以下でなければなりません");
    }
}

/*
{
  "責務": { "validate_policy": "摂動の倍率が空でなく、有限で正であることを確認する" },
  "処理": ["倍率の個数が1以上か確認する", "各倍率が有限で0より大きいか確認する"],
  "引数": { "policy": "検査する摂動方針" },
  "戻り値": {},
  "エラー": { "invalid_argument": "倍率が空、または0以下・非有限" }
}
*/
void validate_policy(const PerturbationPolicy& policy) {
    if (policy.factors.empty()) {
        throw std::invalid_argument("摂動の倍率は1つ以上必要です");
    }
    for (const double factor : policy.factors) {
        require_finite(factor, "摂動の倍率は有限でなければなりません");
        if (factor <= 0.0) {
            throw std::invalid_argument("摂動の倍率は0より大きくなければなりません");
        }
    }
}

/*
{
  "責務": { "mix_seed": "全体の乱数初期値と個体の識別子から、個体ごとの乱数初期値を作る" },
  "処理": ["識別子を定数で混ぜ、全体の乱数初期値と排他的論理和を取る"],
  "引数": { "seed": "全体の乱数初期値", "member_id": "個体の識別子" },
  "戻り値": { "seed": "個体ごとの乱数初期値" }
}
*/
std::uint64_t mix_seed(std::uint64_t seed, std::size_t member_id) {
    // 黄金比に基づく定数で、個体ごとに異なる系列を得る。
    return seed ^ (static_cast<std::uint64_t>(member_id) * 0x9E3779B97F4A7C15ULL);
}

} // namespace

void validate_values(const tuning::ParameterSpace& space, std::span<const tuning::ParameterValue> values) {
    if (values.size() != space.parameters.size()) {
        throw std::invalid_argument("学習設定の個数が探索空間と一致しません");
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto& spec = space.parameters[i];
        if (values[i].name != spec.name) {
            throw std::invalid_argument("学習設定の名前が探索空間の順と一致しません");
        }
        require_finite(values[i].value, "学習設定の値は有限でなければなりません");
        if (values[i].value < spec.min || values[i].value > spec.max) {
            throw std::invalid_argument("学習設定の値が探索範囲の外です");
        }
    }
}

std::vector<tuning::ParameterValue> inherit_values(const tuning::ParameterSpace& space,
                                                   std::span<const tuning::ParameterValue> source_values) {
    // 複製する前に、勝った個体の設定が空間と一致することを確かめる。
    validate_values(space, source_values);
    return std::vector<tuning::ParameterValue>(source_values.begin(), source_values.end());
}

std::vector<tuning::ParameterValue> perturb_values(const tuning::ParameterSpace& space,
                                                   std::span<const tuning::ParameterValue> current,
                                                   const PerturbationPolicy& policy, std::uint64_t seed) {
    validate_values(space, current);
    validate_policy(policy);

    std::mt19937_64 engine(seed);
    std::vector<tuning::ParameterValue> result;
    result.reserve(current.size());
    for (std::size_t i = 0; i < current.size(); ++i) {
        // 倍率の候補から1つを選ぶ。既定の2個では偏りは問題にならない。
        const double factor = policy.factors[engine() % policy.factors.size()];
        const auto& spec = space.parameters[i];
        // 探索範囲の外へ出ないように丸める。
        const double moved = std::clamp(current[i].value * factor, spec.min, spec.max);
        result.push_back(tuning::ParameterValue{current[i].name, moved});
    }
    return result;
}

std::vector<ExploitAction> plan_exploit(std::span<const MemberScore> members, double truncation_fraction) {
    validate_fraction(truncation_fraction);
    std::unordered_set<std::size_t> seen;
    for (const auto& member : members) {
        require_finite(member.objective, "個体の評価値は有限でなければなりません");
        if (!seen.insert(member.member_id).second) {
            throw std::invalid_argument("個体の識別子が重複しています");
        }
    }

    const std::size_t count = members.size();
    // 個体が2未満、または割合から件数が0になる場合は交代を作らない。
    const auto swap_count = static_cast<std::size_t>(std::floor(static_cast<double>(count) * truncation_fraction));
    if (count < 2 || swap_count == 0) {
        return {};
    }

    // 評価の大きい順に並べる。同点は識別子の小さい方を先にして決定的にする。
    std::vector<MemberScore> sorted(members.begin(), members.end());
    std::sort(sorted.begin(), sorted.end(), [](const MemberScore& a, const MemberScore& b) {
        if (a.objective != b.objective) {
            return a.objective > b.objective;
        }
        return a.member_id < b.member_id;
    });

    // 最下位の個体を最上位の個体と組み、以下同様に対を作る。
    std::vector<ExploitAction> exploits;
    exploits.reserve(swap_count);
    for (std::size_t j = 0; j < swap_count; ++j) {
        exploits.push_back(ExploitAction{sorted[count - 1 - j].member_id, sorted[j].member_id});
    }
    return exploits;
}

double population_median(std::span<const MemberScore> members) {
    if (members.empty()) {
        throw std::invalid_argument("中央値を求める個体がありません");
    }
    std::vector<double> values;
    values.reserve(members.size());
    for (const auto& member : members) {
        require_finite(member.objective, "個体の評価値は有限でなければなりません");
        values.push_back(member.objective);
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    if (values.size() % 2 == 1) {
        return values[middle];
    }
    return (values[middle - 1] + values[middle]) / 2.0;
}

MemberAction decide_member_action(std::size_t steps_done, double objective, double population_median,
                                  const StopPolicy& policy) {
    if (policy.max_steps == 0) {
        throw std::invalid_argument("学習ステップ数の上限は1以上でなければなりません");
    }
    if (policy.grace_steps > policy.max_steps) {
        throw std::invalid_argument("打ち切りの開始ステップは上限以下でなければなりません");
    }
    require_finite(objective, "個体の評価値は有限でなければなりません");
    require_finite(population_median, "中央値は有限でなければなりません");

    if (steps_done >= policy.max_steps) {
        return MemberAction::BudgetExhausted;
    }
    // 中央値を下回る個体は、最小ステップ数を過ぎてから打ち切る。
    if (steps_done >= policy.grace_steps && objective < population_median) {
        return MemberAction::StopEarly;
    }
    return MemberAction::Continue;
}

GenerationPlan run_generation(const SegmentTrainer& trainer, std::span<const MemberState> members,
                              const tuning::ParameterSpace& space, std::size_t steps, double truncation_fraction,
                              const PerturbationPolicy& policy, std::uint64_t seed) {
    // 学習を始める前に、入力をすべて検査する。
    tuning::validate_space(space);
    validate_fraction(truncation_fraction);
    validate_policy(policy);
    if (steps == 0) {
        throw std::invalid_argument("1世代の学習ステップ数は1以上でなければなりません");
    }
    if (members.empty()) {
        throw std::invalid_argument("個体が1つもありません");
    }
    std::unordered_set<std::size_t> seen;
    for (const auto& member : members) {
        if (!seen.insert(member.member_id).second) {
            throw std::invalid_argument("個体の識別子が重複しています");
        }
        validate_values(space, member.values);
    }

    // 個体を順次に学習する。同時に複数の学習を起動しない。
    GenerationPlan plan;
    std::vector<MemberState> trained(members.begin(), members.end());
    plan.scores.reserve(members.size());
    for (auto& member : trained) {
        const SegmentResult result = trainer.run_segment(member, steps);
        require_finite(result.objective, "学習の評価値は有限でなければなりません");
        member.checkpoint_ref = result.checkpoint_ref;
        member.steps_done += steps;
        plan.scores.push_back(MemberScore{member.member_id, result.objective});
    }

    plan.exploits = plan_exploit(plan.scores, truncation_fraction);

    // 次世代の状態を、入力の順に作る。
    plan.next_states = trained;
    for (const ExploitAction& exploit : plan.exploits) {
        const auto source = std::find_if(trained.begin(), trained.end(), [&](const MemberState& state) {
            return state.member_id == exploit.source_member_id;
        });
        auto target = std::find_if(plan.next_states.begin(), plan.next_states.end(), [&](const MemberState& state) {
            return state.member_id == exploit.target_member_id;
        });
        // plan_exploitは入力に存在する識別子だけを返すため、見つからないことはない。
        if (source == trained.end() || target == plan.next_states.end()) {
            throw std::logic_error("交代の対が個体の一覧に存在しません");
        }
        // 負けた個体は勝った個体の重みと学習ステップ数を引き継ぎ、設定を複製して摂動する。
        target->checkpoint_ref = source->checkpoint_ref;
        target->steps_done = source->steps_done;
        target->values =
            perturb_values(space, inherit_values(space, source->values), policy, mix_seed(seed, target->member_id));
    }
    return plan;
}

} // namespace kadoka::pbt
