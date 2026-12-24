#include "kadoka/tuning/population_training.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::tuning {
namespace {

/* 初期個体の抽選と進化の抽選で同じ乱数列を使わないための定数（初期抽選の seed と排他にする） */
constexpr std::uint64_t kExploreSeedSalt = 0x9E3779B97F4A7C15ULL;

/* {
  "責務": "unit_interval: 乱数エンジンから[0, 1)の実数を取り出す",
  "処理": ["1: 上位53ビットを取り出す", "2: 2^-53を掛けて[0,1)の値にする"],
  "引数": {"engine": "乱数エンジン"},
  "戻り値": "0以上1未満の実数",
  "補足": "auto_tuning.cpp の同名の関数と同じ規則。処理系の分布実装に依存しないため、独自に作る"
} */
double unit_interval(std::mt19937_64& engine) {
    return static_cast<double>(engine() >> 11) * 0x1.0p-53;
}

/* {
  "責務": "perturb_values: 継承元の設定を、確率的に再抽選または係数倍して変異させる",
  "処理": [
    "1: パラメータごとに、resample_probability の確率で範囲内を一様に抽選する",
    "2: それ以外は、縮小係数か拡大係数を等確率で選んで掛ける",
    "3: 結果を範囲内に収める"
  ],
  "引数": {"space": "探索空間", "options": "進化規則の設定", "source": "継承元の設定（空間の順）", "engine": "乱数エンジン"},
  "戻り値": "変異後の設定（空間の順）",
  "副作用": "乱数エンジンを進める",
  "エラー": "設定の件数が空間と一致しない場合は logic_error"
} */
std::vector<ParameterValue> perturb_values(const ParameterSpace& space, const PopulationOptions& options,
                                           const std::vector<ParameterValue>& source, std::mt19937_64& engine) {
    if (source.size() != space.parameters.size())
        throw std::logic_error("member values must match the parameter space");

    std::vector<ParameterValue> values;
    values.reserve(space.parameters.size());
    for (std::size_t i = 0; i < space.parameters.size(); ++i) {
        const ParameterSpec& spec = space.parameters[i];
        double value = 0.0;
        if (unit_interval(engine) < options.resample_probability) {
            value = spec.min + (spec.max - spec.min) * unit_interval(engine);
        } else {
            const double factor = unit_interval(engine) < 0.5 ? options.perturb_low : options.perturb_high;
            value = source[i].value * factor;
        }
        values.push_back(ParameterValue{spec.name, std::clamp(value, spec.min, spec.max)});
    }
    return values;
}

} /* namespace */

void validate_options(const PopulationOptions& options) {
    if (options.population_size < 2 || options.population_size > kMaxPopulationSize)
        throw std::invalid_argument("population_size must be between 2 and kMaxPopulationSize");
    /* 上位と下位を重ならせないため、割合は0より大きく0.5以下にする（NaNもここで拒否される） */
    if (!(options.truncation_ratio > 0.0 && options.truncation_ratio <= 0.5))
        throw std::invalid_argument("truncation_ratio must be in (0, 0.5]");
    if (!(std::isfinite(options.perturb_low) && options.perturb_low > 0.0) ||
        !(std::isfinite(options.perturb_high) && options.perturb_high > 0.0))
        throw std::invalid_argument("perturb factors must be finite and positive");
    if (!(options.resample_probability >= 0.0 && options.resample_probability <= 1.0))
        throw std::invalid_argument("resample_probability must be in [0, 1]");
}

PopulationScheduler::PopulationScheduler(ParameterSpace space, PopulationOptions options,
                                         std::string initial_checkpoint_id)
    : space_(std::move(space)), options_(options), engine_(options.seed ^ kExploreSeedSalt) {
    validate_options(options_);
    validate_space(space_);

    /* 初期個体は既存の乱数探索で作り、探索空間の検査も同時に行う */
    const std::vector<CandidateConfig> initial =
        RandomSearchStrategy{}.generate(space_, options_.population_size, options_.seed);
    members_.reserve(initial.size());
    for (const CandidateConfig& candidate : initial) {
        PopulationMember member;
        member.member_id = candidate.index;
        member.values = candidate.values;
        member.checkpoint_id = initial_checkpoint_id;
        members_.push_back(std::move(member));
    }
}

std::size_t PopulationScheduler::next_member() const {
    /* 累計stepが最も少ない個体を選ぶと、逐次実行でも全個体が均等に進む */
    const auto next =
        std::min_element(members_.begin(), members_.end(), [](const PopulationMember& a, const PopulationMember& b) {
            if (a.steps_done != b.steps_done)
                return a.steps_done < b.steps_done;
            return a.member_id < b.member_id;
        });
    return next->member_id;
}

PopulationDecision PopulationScheduler::report(const std::size_t member_id, const double score, const std::size_t steps,
                                               std::string checkpoint_id) {
    if (!std::isfinite(score))
        throw std::invalid_argument("score must be finite");
    if (steps == 0)
        throw std::invalid_argument("steps must be at least 1");
    if (checkpoint_id.empty())
        throw std::invalid_argument("checkpoint_id must not be empty");
    if (member_id >= members_.size())
        throw std::out_of_range("member_id is out of range");

    PopulationMember& self = members_[member_id];
    self.score = score;
    self.steps_done += steps;
    self.checkpoint_id = std::move(checkpoint_id);

    PopulationDecision decision;
    decision.member_id = member_id;
    decision.checkpoint_id = self.checkpoint_id;
    decision.values = self.values;

    /* 評価済みの個体を、値が大きい順（同点は番号が小さい順）に並べる */
    std::vector<const PopulationMember*> ranked;
    for (const PopulationMember& member : members_) {
        if (member.score.has_value())
            ranked.push_back(&member);
    }
    if (ranked.size() < 2)
        return decision;
    std::sort(ranked.begin(), ranked.end(), [](const PopulationMember* a, const PopulationMember* b) {
        if (*a->score != *b->score)
            return *a->score > *b->score;
        return a->member_id < b->member_id;
    });

    const std::size_t n = ranked.size();
    const std::size_t top_count = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::floor(static_cast<double>(n) * options_.truncation_ratio)));
    const auto position = static_cast<std::size_t>(std::find(ranked.begin(), ranked.end(), &self) - ranked.begin());
    /* 末尾 top_count 件（下位）に入らない個体は、現在の設定とcheckpointを続ける */
    if (position < n - top_count)
        return decision;

    /* 上位の中で、この個体より値が良い個体だけを継承元の候補にする */
    std::vector<std::size_t> sources;
    for (std::size_t i = 0; i < top_count; ++i) {
        if (*ranked[i]->score > *self.score)
            sources.push_back(ranked[i]->member_id);
    }
    if (sources.empty())
        return decision;

    const auto pick = std::min(sources.size() - 1,
                               static_cast<std::size_t>(unit_interval(engine_) * static_cast<double>(sources.size())));
    const PopulationMember& source = members_[sources[pick]];

    self.values = perturb_values(space_, options_, source.values, engine_);
    self.checkpoint_id = source.checkpoint_id;
    ++self.exploit_count;

    decision.action = PopulationAction::Exploit;
    decision.source_member_id = source.member_id;
    decision.checkpoint_id = self.checkpoint_id;
    decision.values = self.values;
    return decision;
}

std::span<const PopulationMember> PopulationScheduler::members() const {
    return members_;
}

const PopulationMember& PopulationScheduler::member(const std::size_t member_id) const {
    if (member_id >= members_.size())
        throw std::out_of_range("member_id is out of range");
    return members_[member_id];
}

/* {
  "責務": "default_learning_space: 学習設定の既定の探索空間を返す",
  "処理": ["1: 9項目の学習設定の範囲を並べて ParameterSpace を作る"],
  "引数": {},
  "戻り値": "既定の探索空間",
  "補足": "範囲は仮の既定値（#235）。実測に基づく調整は学習の実装後に行う"
} */
ParameterSpace default_learning_space() {
    ParameterSpace space;
    space.parameters = {
        {"learning_rate", 1e-5, 1e-2, 1},     /* 学習率（#235） */
        {"entropy_coef", 0.0, 0.05, 1},       /* エントロピー係数（#235） */
        {"replay_mix", 0.0, 1.0, 1},          /* リプレイ混合率（#235） */
        {"search_budget", 16.0, 4096.0, 1},   /* 探索予算。実装側で整数に丸める（#235） */
        {"exploration", 0.0, 2.0, 1},         /* 探索の揺らぎ（#235） */
        {"loss_weight_policy", 0.1, 2.0, 1},  /* 方策の損失の重み（#235） */
        {"loss_weight_value", 0.1, 2.0, 1},   /* 価値の損失の重み（#235） */
        {"td_lambda", 0.0, 1.0, 1},           /* TD lambda（#235） */
        {"distillation_weight", 0.0, 1.0, 1}, /* 蒸留の重み（#235） */
    };
    return space;
}

} /* namespace kadoka::tuning */
