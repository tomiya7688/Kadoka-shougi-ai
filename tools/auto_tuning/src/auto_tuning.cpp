#include "kadoka/tuning/auto_tuning.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::tuning {
namespace {

// {
//   責務: [unit_interval: 乱数エンジンから[0, 1)の実数を取り出す],
//   処理: [1: 上位53ビットを取り出す] [2: 2^-53を掛けて[0,1)の値にする],
//   引数: [engine: 乱数エンジン],
//   戻り値: [value: 0以上1未満の実数]
// }
double unit_interval(std::mt19937_64& engine) {
    // 処理系の分布実装に依らないよう、上位53ビットから直接作る
    return static_cast<double>(engine() >> 11) * 0x1.0p-53;
}

// {
//   責務: [parameter_value: パラメータの格子上の位置から値を求める],
//   処理: [1: 分割数が1なら下限を返す] [2: 最後の点は上限と一致させる] [3: それ以外は線形に補間する],
//   引数: [spec: パラメータ仕様] [digit: 0始まりの格子位置],
//   戻り値: [value: 格子点の値]
// }
double parameter_value(const ParameterSpec& spec, const std::size_t digit) {
    if (spec.steps == 1)
        return spec.min;
    if (digit + 1 == spec.steps)
        return spec.max;
    return spec.min + (spec.max - spec.min) * static_cast<double>(digit) / static_cast<double>(spec.steps - 1);
}

// {
//   責務: [grid_total: 格子点の総数を求め、オーバーフローを検出する],
//   処理: [1: 各パラメータの分割数を順に掛ける] [2: 結果が size_t を超えたら例外にする],
//   引数: [space: 探索空間],
//   戻り値: [total: 格子点の総数],
//   エラー: [総数が size_t を超えるとlength_error]
// }
std::size_t grid_total(const ParameterSpace& space) {
    std::size_t total = 1;
    for (const auto& spec : space.parameters) {
        // 0 分割は総数を 0 にして後段の除算を壊すため、先に拒否する
        if (spec.steps == 0)
            throw std::invalid_argument("parameter steps must be at least 1: " + spec.name);
        if (spec.steps > std::numeric_limits<std::size_t>::max() / total)
            throw std::length_error("grid size overflows size_t");
        total *= spec.steps;
    }
    return total;
}

} // namespace

void validate_space(const ParameterSpace& space) {
    std::set<std::string_view> names;
    for (const auto& spec : space.parameters) {
        if (spec.name.empty())
            throw std::invalid_argument("parameter name must not be empty");
        if (!names.insert(spec.name).second)
            throw std::invalid_argument("parameter name must be unique: " + spec.name);
        if (!std::isfinite(spec.min) || !std::isfinite(spec.max) || spec.min > spec.max)
            throw std::invalid_argument("parameter range must be finite and ordered: " + spec.name);
        // 差が無限大になる範囲は、補間で候補値が無限大になるため拒否する
        if (!std::isfinite(spec.max - spec.min))
            throw std::invalid_argument("parameter range width must be finite: " + spec.name);
        if (spec.steps == 0)
            throw std::invalid_argument("parameter steps must be at least 1: " + spec.name);
    }
}

std::vector<CandidateConfig> RandomSearchStrategy::generate(const ParameterSpace& space, const std::size_t count,
                                                            const std::uint64_t seed) const {
    validate_space(space);
    std::mt19937_64 engine(seed);
    std::vector<CandidateConfig> candidates;
    candidates.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        CandidateConfig candidate;
        candidate.index = i;
        candidate.values.reserve(space.parameters.size());
        for (const auto& spec : space.parameters) {
            // [0, 1)の一様な実数を、下限と上限の間に線形に写す（上限そのものは出ない）
            const double value = spec.min + (spec.max - spec.min) * unit_interval(engine);
            candidate.values.push_back(ParameterValue{spec.name, value});
        }
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

std::vector<CandidateConfig> GridSearchStrategy::generate(const ParameterSpace& space, const std::size_t count,
                                                          const std::uint64_t /*seed*/) const {
    validate_space(space);
    const std::size_t total = grid_total(space);
    const std::size_t produced = std::min(count, total);

    std::vector<CandidateConfig> candidates;
    candidates.reserve(produced);
    for (std::size_t k = 0; k < produced; ++k) {
        CandidateConfig candidate;
        candidate.index = k;
        candidate.values.resize(space.parameters.size());
        // 最後のパラメータが最も速く変わる辞書順で、k を混合基数の桁に分解する
        std::size_t remainder = k;
        for (std::size_t p = space.parameters.size(); p > 0; --p) {
            const auto& spec = space.parameters[p - 1];
            const std::size_t digit = remainder % spec.steps;
            remainder /= spec.steps;
            candidate.values[p - 1] = ParameterValue{spec.name, parameter_value(spec, digit)};
        }
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

std::optional<std::size_t> select_best(const std::span<const ObjectiveResult> results) {
    for (const auto& result : results) {
        if (!std::isfinite(result.objective))
            throw std::invalid_argument("objective must be finite");
    }
    if (results.empty())
        return std::nullopt;

    // 目的関数の値が大きい順に比べ、同点は候補indexが小さい方を選ぶ
    const auto best =
        std::max_element(results.begin(), results.end(), [](const ObjectiveResult& a, const ObjectiveResult& b) {
            if (a.objective != b.objective)
                return a.objective < b.objective;
            return a.candidate_index > b.candidate_index;
        });
    return best->candidate_index;
}

} // namespace kadoka::tuning
