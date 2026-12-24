/*
{
  "責務": { "dynamic_distance": "特徴量ベクトルの距離、埋め込みの距離、多手先読みの割引和、寄与の偏りを計算する（dynamic_distance.hpp の実装）" },
  "補足": ["入力の検証は値を変えずに例外で拒否する"]
}
*/

#include "kadoka/dynamic_machine/dynamic_distance.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace kadoka::dynamic_machine {

namespace {

/*
{
  "責務": { "require_finite": "値の全てが有限であることを確かめる" },
  "処理": ["NaN と無限大を含む場合は例外を送出する"],
  "引数": { "values": "確かめる値の列", "name": "エラー文に出す引数名" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "非有限の値を含むとき" }
}
*/
void require_finite(std::span<const double> values, const char* name) {
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument(std::string(name) + " は有限の値である必要があります");
    }
}

/*
{
  "責務": { "require_same_size": "2つのベクトルの長さが一致することを確かめる" },
  "処理": ["長さが異なれば例外を送出する"],
  "引数": { "before": "1つ目のベクトル", "after": "2つ目のベクトル" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "長さが異なるとき" }
}
*/
void require_same_size(std::span<const double> before, std::span<const double> after) {
    if (before.size() != after.size())
        throw std::invalid_argument("ベクトルの長さが一致しません");
}

/*
{
  "責務": { "require_weights": "重みの列が長さの一致と非負・有限を満たすことを確かめる" },
  "処理": [
    "重みの長さが対象ベクトルの長さと一致することを確かめる",
    "各重みが有限で、負でないことを確かめる"
  ],
  "引数": {
    "size": "対象ベクトルの長さ",
    "weights": "成分ごとの重み"
  },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "長さの不一致、非有限、負の重みのとき" }
}
*/
void require_weights(std::size_t size, std::span<const double> weights) {
    if (weights.size() != size)
        throw std::invalid_argument("重みの長さがベクトルの長さと一致しません");
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("重みは有限で負でない必要があります");
    }
}

} // namespace

double weighted_l1_distance(std::span<const double> before, std::span<const double> after,
                            std::span<const double> weights) {
    require_same_size(before, after);
    require_weights(before.size(), weights);
    require_finite(before, "before");
    require_finite(after, "after");

    double total = 0.0;
    for (std::size_t i = 0; i < before.size(); ++i)
        total += weights[i] * std::abs(after[i] - before[i]);
    return total;
}

double weighted_l2_distance(std::span<const double> before, std::span<const double> after,
                            std::span<const double> weights) {
    require_same_size(before, after);
    require_weights(before.size(), weights);
    require_finite(before, "before");
    require_finite(after, "after");

    double total = 0.0;
    for (std::size_t i = 0; i < before.size(); ++i) {
        const double diff = after[i] - before[i];
        total += weights[i] * diff * diff;
    }
    return std::sqrt(total);
}

double cosine_change_distance(std::span<const double> before, std::span<const double> after) {
    require_same_size(before, after);
    require_finite(before, "before");
    require_finite(after, "after");

    double dot = 0.0;
    double norm_before = 0.0;
    double norm_after = 0.0;
    for (std::size_t i = 0; i < before.size(); ++i) {
        dot += before[i] * after[i];
        norm_before += before[i] * before[i];
        norm_after += after[i] * after[i];
    }

    const bool zero_before = norm_before == 0.0;
    const bool zero_after = norm_after == 0.0;
    if (zero_before && zero_after)
        return 0.0;
    if (zero_before || zero_after)
        return 1.0;

    const double cosine = dot / (std::sqrt(norm_before) * std::sqrt(norm_after));
    return 1.0 - std::clamp(cosine, -1.0, 1.0);
}

double latent_distance(std::span<const double> z_before, std::span<const double> z_after) {
    if (z_before.empty())
        throw std::invalid_argument("埋め込みは空であってはいけません");
    require_same_size(z_before, z_after);
    require_finite(z_before, "z_before");
    require_finite(z_after, "z_after");

    double total = 0.0;
    for (std::size_t i = 0; i < z_before.size(); ++i) {
        const double diff = z_after[i] - z_before[i];
        total += diff * diff;
    }
    return std::sqrt(total);
}

double dynamic_cascade(const double immediate, std::span<const double> replies, const double gamma) {
    if (!std::isfinite(gamma) || gamma < 0.0 || gamma > 1.0)
        throw std::invalid_argument("gamma は 0 以上 1 以下の有限値である必要があります");
    if (!std::isfinite(immediate))
        throw std::invalid_argument("immediate は有限の値である必要があります");
    require_finite(replies, "replies");

    double total = immediate;
    double discount = 1.0;
    for (const double reply : replies) {
        discount *= gamma;
        total += discount * reply;
    }
    return total;
}

double dominant_share(std::span<const double> contributions) {
    for (const double value : contributions) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("寄与は有限で負でない必要があります");
    }

    double sum = 0.0;
    double largest = 0.0;
    for (const double value : contributions) {
        sum += value;
        largest = std::max(largest, value);
    }
    if (sum == 0.0)
        return 0.0;
    return largest / sum;
}

} // namespace kadoka::dynamic_machine
