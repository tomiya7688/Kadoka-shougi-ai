#ifndef KADOKA_QUALITY_DIVERSITY_BEHAVIOR_GRID_HPP
#define KADOKA_QUALITY_DIVERSITY_BEHAVIOR_GRID_HPP

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::qd {

/*
{
  "責務": {
    "BehaviorAxis": "戦い方の記述子の1軸について、範囲と分割数を保持する"
  },
  "フィールド": {
    "name": "軸の名前（例: aggressive_defensive）。空であってはならない",
    "min": "軸の下限。有限かつmaxより小さい",
    "max": "軸の上限。有限かつminより大きい",
    "bins": "軸の分割数。1以上"
  },
  "補足": [
    "分割は等幅とし、値 v の添字は floor((v - min) / (max - min) * bins) で求める",
    "v が max と等しいときは末尾の添字に入れる",
    "範囲外の値は端の添字へ寄せる（記述子の算出誤差で格子の外へ出た個体を捨てないため）"
  ]
}
*/
struct BehaviorAxis {
    std::string name;
    double min = 0.0;
    double max = 1.0;
    std::uint32_t bins = 1;
};

/*
{
  "責務": {
    "validate_behavior_axes": "格子の軸定義が使える条件を満たすか検証する"
  },
  "処理": [
    "軸が1つ以上あり、軸ごとに名前が空でないことを確かめる",
    "min と max が有限で、min < max であることを確かめる",
    "bins が1以上であることを確かめる",
    "全セル数が uint64 に収まることを確かめる"
  ],
  "引数": {
    "axes": "検証する軸定義"
  },
  "戻り値": {
    "cell_count": "全セル数（軸の分割数の積）"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "軸が空、名前が空、範囲が不正、分割数が0、セル数がオーバーフローする"
  }
}
*/
[[nodiscard]] std::uint64_t validate_behavior_axes(std::span<const BehaviorAxis> axes);

/*
{
  "責務": {
    "behavior_cell_of": "戦い方の記述子を格子のセル番号へ変換する"
  },
  "処理": [
    "軸定義を検証し、記述子の次元が軸数と一致することを確かめる",
    "各値が有限であることを確かめる",
    "各軸の添字を等幅分割と端の寄せ方で求める",
    "添字を先頭の軸を最上位とする混合基数でまとめ、セル番号にする"
  ],
  "引数": {
    "axes": "格子の軸定義",
    "descriptor": "個体の記述子。軸と同じ順序・同じ次元数で並ぶ"
  },
  "戻り値": {
    "cell": "0以上、全セル数未満のセル番号"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "軸定義が不正、記述子の次元が一致しない、記述子に有限でない値が含まれる"
  }
}
*/
[[nodiscard]] std::uint64_t behavior_cell_of(std::span<const BehaviorAxis> axes, std::span<const double> descriptor);

/*
{
  "責務": {
    "behavior_cell_coordinates": "セル番号を軸ごとの添字へ戻す"
  },
  "処理": [
    "軸定義を検証する",
    "セル番号が全セル数未満であることを確かめる",
    "混合基数の逆変換で各軸の添字を求める"
  ],
  "引数": {
    "axes": "格子の軸定義",
    "cell": "セル番号"
  },
  "戻り値": {
    "coordinates": "軸の順に並んだ添字"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "軸定義が不正、セル番号が全セル数以上"
  }
}
*/
[[nodiscard]] std::vector<std::uint32_t> behavior_cell_coordinates(std::span<const BehaviorAxis> axes,
                                                                   std::uint64_t cell);

} // namespace kadoka::qd

#endif // KADOKA_QUALITY_DIVERSITY_BEHAVIOR_GRID_HPP
