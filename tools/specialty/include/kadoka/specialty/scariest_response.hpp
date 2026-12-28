#pragma once

// {
//   責務: [候補手ごとの応手の危険度の列から、最も怖い応手（最大危険度）の添字と値を求める v0 を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <optional>
#include <span>

namespace kadoka::specialty {

// {
//   責務: [ScariestResponse: 最も怖い応手の添字と、その危険度をまとめる],
//   フィールド: [index: 最大危険度の応手の添字（同値なら先に出た添字）]
//              [risk: 最大危険度の値（有限）]
// }
struct ScariestResponse {
    // 最大危険度の応手の添字（同値なら先に出た添字）
    std::size_t index = 0;
    // 最大危険度の値（有限）
    double risk = 0.0;
};

// {
//   責務: [scariest_response: 応手ごとの危険度の列から最も怖い応手（最大危険度）の添字と値を求める],
//   処理: [1: risks が空なら検査せずに nullopt を返す] [2: 各危険度が有限かを否定形で確かめる] [3: 先頭から走査し、先に出た値より strictly に大きい時だけ添字と値を更新する（同値なら先の添字を保つ）] [4: 結果を返す],
//   引数: [risks: 応手ごとの危険度の列（大きいほど怖い）],
//   戻り値: [response: 最も怖い応手の添字と値。危険度の列が空なら nullopt],
//   副作用: [なし],
//   エラー: [risks が空の時は invalid_argument を送出しない] [非有限の危険度があれば invalid_argument]
// }
[[nodiscard]] std::optional<ScariestResponse> scariest_response(std::span<const double> risks);

} // namespace kadoka::specialty
