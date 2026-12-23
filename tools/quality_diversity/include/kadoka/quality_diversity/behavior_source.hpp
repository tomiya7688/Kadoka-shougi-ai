#ifndef KADOKA_QUALITY_DIVERSITY_BEHAVIOR_SOURCE_HPP
#define KADOKA_QUALITY_DIVERSITY_BEHAVIOR_SOURCE_HPP

#include <string_view>
#include <vector>

namespace kadoka::qd {

/*
{
  "責務": {
    "BehaviorDescriptorSource": "個体の戦い方の記述子を外部の対局記録から取り出す口を定義する。実装は含まない"
  },
  "処理": [
    "個体IDを受け取り、軸定義と同じ順序・次元数の記述子を返す",
    "実装は局面特徴の取り出し（攻撃/守備、物質/位置、手数分布など）に依存するため、本モジュールでは行わない"
  ],
  "補足": [
    "待っている前提: 局面特徴の取り出し（リーグ対局記録と局面特徴の仕組み）",
    "待っている前提: リーグ対局の実行による記録の生成（重い学習は本モジュールの範囲外）",
    "記述子の値が有限でない場合の扱いは実装側の責務とし、EliteArchive::insert が拒否する"
  ]
}
*/
class BehaviorDescriptorSource {
  public:
    // 派生クラスを基底ポインタから正しく破棄するため、デストラクタを virtual にする #236
    virtual ~BehaviorDescriptorSource() = default;

    /*
    {
      "責務": {
        "describe": "指定した個体の戦い方の記述子を返す"
      },
      "処理": [
        "個体IDに対応する対局記録から記述子の各軸の値を求める（実装側の責務）"
      ],
      "引数": {
        "individual_id": "記述子を求める個体ID"
      },
      "戻り値": {
        "descriptor": "軸定義と同じ順序・次元数の記述子"
      },
      "副作用": {
        "実装依存": "対局記録の読み出しを行う場合がある"
      },
      "エラー": {
        "実装依存": "対局記録が無い、個体IDが不明な場合は実装側が例外を投げる"
      }
    }
    */
    [[nodiscard]] virtual std::vector<double> describe(std::string_view individual_id) const = 0;
};

} // namespace kadoka::qd

#endif // KADOKA_QUALITY_DIVERSITY_BEHAVIOR_SOURCE_HPP
