#include "kadoka/specialty/fear_horizon.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::specialty {

// {
//   責務: [fear_horizon_extensions: 応手ごとの恐れから、怖い応手だけに探索延長の手数を割り当てる],
//   処理: [1: perceived_fears が空なら検査せずに空の列を返す] [2: fear_threshold と各 perceived_fear が有限かを否定形で確かめる] [3: extension_plies が負なら拒否する] [4: 各応手について perceived_fear が閾値以上なら extension_plies、未満なら 0 を入れる] [5: 入力と同じ長さ・同じ順の列を返す],
//   引数: [perceived_fears: 相手の応手ごとの perceived fear の列] [fear_threshold: 怖い応手とみなす閾値（perceived fear がこの値以上なら延長する）] [extension_plies: 怖い応手に与える延長の手数（0 以上）],
//   戻り値: [extensions: 応手ごとの延長手数の列（perceived_fears と同じ長さ・同じ順）。perceived_fears が空なら空],
//   副作用: [なし],
//   エラー: [fear_threshold または perceived_fears の要素が非有限なら invalid_argument] [extension_plies が負なら invalid_argument]
// }
std::vector<int> fear_horizon_extensions(std::span<const double> perceived_fears, const double fear_threshold,
                                         const int extension_plies) {
    // 空なら検査より先に空の列を返す（fear_ordering と同じ方針）
    if (perceived_fears.empty())
        return {};

    // 否定形で書き、NaN や inf も非有限として扱う
    if (!std::isfinite(fear_threshold))
        throw std::invalid_argument("fear_horizon_extensions: fear_threshold must be finite");
    for (const double fear : perceived_fears) {
        if (!std::isfinite(fear))
            throw std::invalid_argument("fear_horizon_extensions: perceived_fear must be finite");
    }
    if (extension_plies < 0)
        throw std::invalid_argument("fear_horizon_extensions: extension_plies must be non-negative");

    // 閾値ちょうどは怖い側に含める（>=）
    std::vector<int> extensions(perceived_fears.size(), 0);
    for (std::size_t i = 0; i < perceived_fears.size(); ++i) {
        if (perceived_fears[i] >= fear_threshold)
            extensions[i] = extension_plies;
    }
    return extensions;
}

} // namespace kadoka::specialty
