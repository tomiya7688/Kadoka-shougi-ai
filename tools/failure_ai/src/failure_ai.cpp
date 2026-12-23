#include "kadoka/failure_ai/failure_ai.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::failure_ai {
namespace {

/* {
  "責務": "require_nonnegative_features: 特徴量が有限かつ0以上であることを確認する",
  "処理": "1: 各要素の有限性と符号を検査する",
  "引数": "features: 検査する特徴量",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "非有限または負の要素があれば invalid_argument を送出する",
  "補足": "なし"
} */
void require_nonnegative_features(const std::vector<double>& features) {
    for (const double value : features) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("features must be finite and non-negative");
    }
}

/* {
  "責務": "require_position_key: 局面の識別子が空でないことを確認する",
  "処理": "1: 空文字列かを検査する",
  "引数": "position_key: 検査する識別子",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "空なら invalid_argument を送出する",
  "補足": "なし"
} */
void require_position_key(const std::string& position_key) {
    if (position_key.empty())
        throw std::invalid_argument("position_key must not be empty");
}

} // namespace

/* {
  "責務": "tally_failures: 観測から局面ごとの失敗回数を数え、最小失敗回数で絞り、失敗回数の多い順に上限件数まで返す",
  "処理": "1: 上限と最小失敗回数を検査する 2: 各観測の識別子と特徴量を検査する 3: 局面ごとに負け回数を数え、特徴量の食い違いを拒否する 4: 最小失敗回数未満を除く 5: 失敗回数の多い順（同数は識別子順）に並べ、上限件数で切る",
  "引数": "observations: 観測の一覧、max_positions: 返す失敗局面の上限件数（1以上）、min_failures: 採用する最小失敗回数（1以上）",
  "戻り値": "失敗局面の一覧（失敗回数の多い順）",
  "副作用": "なし",
  "エラー": "上限や最小失敗回数が0、識別子が空、特徴量が非有限・負・長さ不一致、同じ局面で特徴量が食い違う場合は invalid_argument を送出する",
  "補足": "負けなかった観測は失敗回数に含めないが、入力の検査は全観測に対して行う。"
} */
std::vector<FailureTally> tally_failures(std::span<const FailureObservation> observations, std::size_t max_positions,
                                         std::size_t min_failures) {
    if (max_positions == 0 || min_failures == 0)
        throw std::invalid_argument("max_positions and min_failures must be at least 1");

    struct Entry {
        std::size_t failures = 0;
        std::vector<double> features;
    };
    std::map<std::string, Entry> entries;
    std::size_t feature_size = 0;

    // 1 件目の特徴量の長さを基準にして、全観測の長さを揃える。
    for (const FailureObservation& observation : observations) {
        require_position_key(observation.position_key);
        require_nonnegative_features(observation.features);
        if (feature_size == 0)
            feature_size = observation.features.size();
        if (observation.features.empty() || observation.features.size() != feature_size)
            throw std::invalid_argument("all observations must have the same non-empty feature size");

        auto [found, inserted] = entries.try_emplace(observation.position_key);
        Entry& entry = found->second;
        if (inserted) {
            entry.features = observation.features;
        } else if (entry.features != observation.features) {
            throw std::invalid_argument("the same position_key must have the same features");
        }
        // 負けた観測だけを失敗回数に数える。
        if (observation.lost)
            ++entry.failures;
    }

    std::vector<FailureTally> tallies;
    for (auto& [key, entry] : entries) {
        if (entry.failures >= min_failures)
            tallies.push_back(FailureTally{key, entry.failures, std::move(entry.features)});
    }

    // 失敗回数の多い順、同数は識別子の昇順にして結果を決定的にする。
    std::sort(tallies.begin(), tallies.end(), [](const FailureTally& a, const FailureTally& b) {
        if (a.failures != b.failures)
            return a.failures > b.failures;
        return a.position_key < b.position_key;
    });
    if (tallies.size() > max_positions)
        tallies.resize(max_positions);
    return tallies;
}

/* {
  "責務": "make_failure_ai_config: 失敗局面の特徴量を失敗回数で重み付けして足し合わせ、非負で合計1の重みを作る",
  "処理": "1: 入力の空と特徴量名を検査する 2: 各局面の特徴量の長さを検査する 3: 失敗回数で重み付けした和を特徴量ごとに求める 4: 和の合計で割って合計1にする 5: 設定を検査して返す",
  "引数": "tallies: 失敗局面の一覧、feature_names: 特徴量の名前（特徴量と同じ長さ）",
  "戻り値": "対抗AIの設定（重みは非負で合計1）",
  "副作用": "なし",
  "エラー": "局面の一覧が空、特徴量名が空または長さが合わない、重みの合計が0になる（特徴量が全て0）場合は invalid_argument を送出する",
  "補足": "重みは失敗回数に比例する寄与で決まるため、失敗の多い局面の特徴が大きい重みになる。"
} */
FailureAiConfig make_failure_ai_config(std::span<const FailureTally> tallies,
                                       const std::vector<std::string>& feature_names) {
    if (tallies.empty())
        throw std::invalid_argument("tallies must not be empty");
    if (feature_names.empty())
        throw std::invalid_argument("feature_names must not be empty");

    std::vector<double> sums(feature_names.size(), 0.0);
    std::size_t total_failures = 0;
    for (const FailureTally& tally : tallies) {
        require_position_key(tally.position_key);
        if (tally.failures == 0)
            throw std::invalid_argument("failures must be at least 1");
        if (tally.features.size() != feature_names.size())
            throw std::invalid_argument("features must match feature_names in size");
        require_nonnegative_features(tally.features);

        // 失敗回数を重みとして、特徴量ごとに足し合わせる。
        for (std::size_t k = 0; k < sums.size(); ++k)
            sums[k] += static_cast<double>(tally.failures) * tally.features[k];
        total_failures += tally.failures;
    }

    const double total = std::accumulate(sums.begin(), sums.end(), 0.0);
    if (!std::isfinite(total) || total <= 0.0)
        throw std::invalid_argument("total feature mass must be positive and finite");

    FailureAiConfig config;
    config.feature_names = feature_names;
    config.weights.reserve(sums.size());
    for (const double sum : sums)
        config.weights.push_back(sum / total);
    config.source_positions = tallies.size();
    config.total_failures = total_failures;
    validate_failure_ai_config(config);
    return config;
}

/* {
  "責務": "validate_failure_ai_config: 対抗AIの設定が使える範囲にあるかを検査する",
  "処理": "1: 空でないことと名前と重みの長さが一致することを検査する 2: 各重みが有限かつ0以上1以下かを検査する 3: 重みの合計が1に許容誤差の範囲で等しいかを検査する 4: 元の件数が1以上かを検査する",
  "引数": "config: 検査する設定",
  "戻り値": "なし（問題がなければ何もしない）",
  "副作用": "なし",
  "エラー": "重みが空、名前と長さが不一致、重みが非有限・負・1超、合計が1から外れる、元の件数が0の場合は invalid_argument を送出する",
  "補足": "Issue #282 の対抗AIの学習・対局評価・Core への接続は未実装（依存: 学習基盤 / 対局評価 / Core）。"
} */
void validate_failure_ai_config(const FailureAiConfig& config) {
    if (config.weights.empty())
        throw std::invalid_argument("weights must not be empty");
    if (config.feature_names.size() != config.weights.size())
        throw std::invalid_argument("feature_names and weights must have the same size");
    if (config.source_positions == 0 || config.total_failures == 0)
        throw std::invalid_argument("source_positions and total_failures must be at least 1");

    double sum = 0.0;
    for (const double weight : config.weights) {
        if (!std::isfinite(weight) || weight < 0.0 || weight > 1.0)
            throw std::invalid_argument("weights must be finite and within [0, 1]");
        sum += weight;
    }
    if (std::abs(sum - 1.0) > kWeightSumTolerance)
        throw std::invalid_argument("weights must sum to 1");
}

} // namespace kadoka::failure_ai
