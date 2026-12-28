#include "kadoka/specialty/scariest_response.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::specialty {

// {
//   責務: [scariest_response: 応手ごとの危険度の列から最も怖い応手（最大危険度）の添字と値を求める],
//   処理: [1: risks が空なら検査せずに nullopt を返す] [2: 各危険度が有限かを否定形で確かめる] [3: 先頭から走査し、先に出た値より strictly に大きい時だけ添字と値を更新する（同値なら先の添字を保つ）] [4: 結果を返す],
//   引数: [risks: 応手ごとの危険度の列（大きいほど怖い）],
//   戻り値: [response: 最も怖い応手の添字と値。危険度の列が空なら nullopt],
//   副作用: [なし],
//   エラー: [risks が空の時は invalid_argument を送出しない] [非有限の危険度があれば invalid_argument]
// }
std::optional<ScariestResponse> scariest_response(std::span<const double> risks) {
    // 空なら検査より先に nullopt を返す（fear_state_v0 と同じ方針）
    if (risks.empty())
        return std::nullopt;

    // 否定形で書き、NaN や inf も非有限として扱う
    for (const double risk : risks) {
        if (!std::isfinite(risk))
            throw std::invalid_argument("scariest_response: risks must be finite");
    }

    // strictly に大きい時だけ更新し、同値なら先に出た添字を残す
    ScariestResponse best;
    best.index = 0;
    best.risk = risks[0];
    for (std::size_t i = 1; i < risks.size(); ++i) {
        if (risks[i] > best.risk) {
            best.index = i;
            best.risk = risks[i];
        }
    }
    return best;
}

} // namespace kadoka::specialty
