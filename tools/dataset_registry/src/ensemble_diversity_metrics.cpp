#include "kadoka/dataset/ensemble_diversity_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::dataset {

namespace {

/*
{
  "責務": {
    "validate_members": "メンバー入力が指標計算の前提を満たすか検査する"
  },
  "引数": {
    "members": "検査するメンバーの正誤"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "メンバーが2件未満、サンプルが0件、IDが空または重複、サンプル数が不一致の場合"
  }
}
*/
void validate_members(std::span<const EnsembleMemberOutcome> members) {
    if (members.size() < 2)
        throw std::invalid_argument("アンサンブルには2件以上のメンバーが必要です");
    const std::size_t sample_count = members.front().correct.size();
    if (sample_count == 0)
        throw std::invalid_argument("評価サンプルが0件です");
    std::set<std::string> ids;
    for (const EnsembleMemberOutcome& member : members) {
        if (member.member_id.empty())
            throw std::invalid_argument("メンバーIDが空です");
        if (!ids.insert(member.member_id).second)
            throw std::invalid_argument("メンバーIDが重複しています");
        if (member.correct.size() != sample_count)
            throw std::invalid_argument("メンバー間でサンプル数が一致しません");
    }
}

/*
{
  "責務": {
    "error_phi_correlation": "2メンバーの誤り指示関数のPearson相関（phi係数）を求める"
  },
  "引数": {
    "first": "1つ目のメンバーの正誤（true は正解）",
    "second": "2つ目のメンバーの正誤（true は正解）"
  },
  "戻り値": {
    "correlation": "相関係数。どちらかの誤りが全サンプルで同じ（全て誤り、または全て正解）なら empty"
  },
  "処理": [
    "誤りを1、正解を0とする指示関数に変換する",
    "分散が0になるかは整数の件数だけで判定し、浮動小数点の誤差に影響されないようにする"
  ]
}
*/
std::optional<double> error_phi_correlation(const std::vector<bool>& first, const std::vector<bool>& second) {
    const std::size_t n = first.size();
    std::uint64_t first_errors = 0;
    std::uint64_t second_errors = 0;
    std::uint64_t both_errors = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const bool first_error = !first[i];
        const bool second_error = !second[i];
        first_errors += first_error ? 1 : 0;
        second_errors += second_error ? 1 : 0;
        both_errors += (first_error && second_error) ? 1 : 0;
    }
    const std::uint64_t total = n;
    /* 誤りが全て同じ（分散0）の場合は相関を定義しない。 */
    if (first_errors == 0 || first_errors == total || second_errors == 0 || second_errors == total)
        return std::nullopt;
    const double count = static_cast<double>(total);
    const double fe = static_cast<double>(first_errors);
    const double se = static_cast<double>(second_errors);
    const double numerator = count * static_cast<double>(both_errors) - fe * se;
    const double denominator = std::sqrt(fe * (count - fe) * se * (count - se));
    return std::clamp(numerator / denominator, -1.0, 1.0);
}

} /* namespace */

/*
{
  "責務": {
    "compute_ensemble_diversity_metrics": "メンバーの正誤から、多数決の強さ・誤り相関・一意正解の寄与を計算する"
  },
  "引数": {
    "members": "同じサンプル群に対する各メンバーの正誤"
  },
  "戻り値": {
    "metrics": "アンサンブルの強さと多様性の指標"
  },
  "処理": [
    "入力を検査し、各サンプルの正解票数から多数決の正答率を求める",
    "メンバーごとの正答率と、他の全メンバーが誤った時だけ正解したサンプル数を数える",
    "全メンバー組の誤り相関を入力順で求め、定義できた組の平均を求める"
  ],
  "エラー": {
    "invalid_argument": "validate_members の検査に失敗した場合"
  }
}
*/
EnsembleDiversityMetrics compute_ensemble_diversity_metrics(std::span<const EnsembleMemberOutcome> members) {
    validate_members(members);
    const std::size_t sample_count = members.front().correct.size();
    const std::size_t member_count = members.size();

    EnsembleDiversityMetrics metrics;
    metrics.sample_count = sample_count;
    metrics.member_count = static_cast<std::uint32_t>(member_count);

    /* 多数決は正解票が過半数（2 * 正解票 > メンバー数）の時だけ正解とする。同数は誤りとする。 */
    std::uint64_t majority_correct = 0;
    std::vector<std::uint64_t> unique_wins(member_count, 0);
    for (std::size_t sample = 0; sample < sample_count; ++sample) {
        std::size_t correct_votes = 0;
        for (const EnsembleMemberOutcome& member : members)
            correct_votes += member.correct[sample] ? 1 : 0;
        if (2 * correct_votes > member_count)
            ++majority_correct;
        if (correct_votes == 1) {
            for (std::size_t m = 0; m < member_count; ++m) {
                if (members[m].correct[sample])
                    ++unique_wins[m];
            }
        }
    }

    const double count = static_cast<double>(sample_count);
    metrics.majority_vote_accuracy = static_cast<double>(majority_correct) / count;

    double accuracy_sum = 0.0;
    metrics.members.reserve(member_count);
    for (std::size_t m = 0; m < member_count; ++m) {
        std::uint64_t correct = 0;
        for (bool value : members[m].correct)
            correct += value ? 1 : 0;
        EnsembleMemberDiversity entry;
        entry.member_id = members[m].member_id;
        entry.accuracy = static_cast<double>(correct) / count;
        entry.unique_win_count = unique_wins[m];
        entry.unique_win_share = static_cast<double>(unique_wins[m]) / count;
        accuracy_sum += entry.accuracy;
        metrics.members.push_back(std::move(entry));
    }
    metrics.mean_member_accuracy = accuracy_sum / static_cast<double>(member_count);

    double correlation_sum = 0.0;
    std::size_t defined_pairs = 0;
    for (std::size_t i = 0; i < member_count; ++i) {
        for (std::size_t j = i + 1; j < member_count; ++j) {
            PairwiseErrorCorrelation pair;
            pair.first_id = members[i].member_id;
            pair.second_id = members[j].member_id;
            pair.correlation = error_phi_correlation(members[i].correct, members[j].correct);
            if (pair.correlation) {
                correlation_sum += *pair.correlation;
                ++defined_pairs;
            }
            metrics.pairs.push_back(std::move(pair));
        }
    }
    if (defined_pairs > 0)
        metrics.mean_error_correlation = correlation_sum / static_cast<double>(defined_pairs);
    return metrics;
}

} /* namespace kadoka::dataset */
