#pragma once

/*
{
  "責務": [
    "ゲーム対称性（対象の添字を写す置換）の定義・検査・値への適用・逆変換を提供する。盤面（Core）への接続は含まない（#267）"
  ],
  "依存": [
    "標準ライブラリのみ"
  ]
}
*/

#include <cstddef>
#include <stdexcept>
#include <vector>

namespace kadoka::symmetry {

/*
{
  "責務": {
    "IndexPermutation": "対象の添字 i を image[i] へ写す置換（全単射）を表す"
  },
  "フィールド": {
    "image": "添字 i の写し先。各要素は 0 以上 size 未満で、重複しないこと"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "make_symmetry と make_left_right_mirror が返した値は全単射である"
  ],
  "補足": [
    "直接組み立てた値は validate_permutation で検査すること"
  ]
}
*/
struct IndexPermutation {
    std::vector<std::size_t> image;
};

/*
{
  "責務": {
    "validate_permutation": "写し先の並びが全単射（長さ1以上・全要素が範囲内・重複なし）かを検査する"
  },
  "処理": [
    "1: 長さが1以上か確かめる",
    "2: 各写し先が 0 以上 size 未満か確かめる",
    "3: 同じ写し先が2回現れないか確かめる"
  ],
  "引数": {
    "image": "検査する写し先の並び"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "長さ0・範囲外・重複のいずれかで std::invalid_argument"
  ],
  "補足": [
    "長さ0は対称変換として扱わない。盤面の対称変換の下限は1マスであるため"
  ]
}
*/
void validate_permutation(const std::vector<std::size_t>& image);

/*
{
  "責務": {
    "make_symmetry": "写し先の並びを検査して IndexPermutation として返す"
  },
  "処理": [
    "1: validate_permutation で全単射を検査する",
    "2: 検査済みの並びを IndexPermutation に入れて返す"
  ],
  "引数": {
    "image": "添字 i の写し先の並び"
  },
  "戻り値": [
    "全単射の対称変換"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "全単射でなければ std::invalid_argument"
  ]
}
*/
[[nodiscard]] IndexPermutation make_symmetry(std::vector<std::size_t> image);

/*
{
  "責務": {
    "make_left_right_mirror": "幅 width・高さ height の格子の左右反転（添字 y*width+x を y*width+(width-1-x) へ写す）を作る"
  },
  "処理": [
    "1: 幅と高さが 1 以上 9 以下か確かめる",
    "2: 各マスの添字を同じ段の左右対称の添字へ写す並びを作る"
  ],
  "引数": {
    "width": "格子の幅（筋の数）。1 以上 9 以下",
    "height": "格子の高さ（段の数）。1 以上 9 以下"
  },
  "戻り値": [
    "左右反転の対称変換。段は変えず、2回適用すると元に戻る"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "幅または高さが範囲外なら std::invalid_argument"
  ],
  "補足": [
    "上限 9 は将棋盤の一辺に合わせた値で、既存のシーソー（seesaw_symmetry.cpp の kFiles・kRanks）と揃える。#267 の盤面接続で変更する場合は本文書も更新する"
  ]
}
*/
[[nodiscard]] IndexPermutation make_left_right_mirror(std::size_t width, std::size_t height);

/*
{
  "責務": {
    "inverse": "対称変換の逆変換を返す（inverse(p)[p.image[i]] == i）"
  },
  "処理": [
    "1: 元の写し先を検査する",
    "2: 写し先 image[i] に i を入れた並びを作る"
  ],
  "引数": {
    "permutation": "逆変換を求める対称変換"
  },
  "戻り値": [
    "逆変換の対称変換"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "元の写し先が全単射でなければ std::invalid_argument"
  ]
}
*/
[[nodiscard]] IndexPermutation inverse(const IndexPermutation& permutation);

/*
{
  "責務": {
    "apply_to_values": "添字ごとの値の並びを対称変換で写す。添字 i の値は添字 image[i] へ移る（同変な出力の写像）"
  },
  "処理": [
    "1: 値の個数と対称変換の大きさが一致するか確かめる",
    "2: 添字 i の値を結果の添字 image[i] へ入れる"
  ],
  "引数": {
    "permutation": "適用する対称変換",
    "values": "添字ごとの値の並び"
  },
  "戻り値": [
    "写された値の並び。apply_to_values(inverse(p), apply_to_values(p, v)) は v と一致する"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "個数が一致しなければ std::invalid_argument"
  ],
  "補足": [
    "T は既定構築できる型であること"
  ]
}
*/
template <typename T>
[[nodiscard]] std::vector<T> apply_to_values(const IndexPermutation& permutation, const std::vector<T>& values) {
    // 値の個数と対称変換の大きさが違うと写し先が定まらないため、先に拒否する
    if (values.size() != permutation.image.size()) {
        throw std::invalid_argument("値の個数と対称変換の大きさが一致しません");
    }
    std::vector<T> result(values.size());
    for (std::size_t index = 0; index < values.size(); ++index) {
        result[permutation.image[index]] = values[index];
    }
    return result;
}

} // namespace kadoka::symmetry
