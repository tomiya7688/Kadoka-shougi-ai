#pragma once

/*
{
  "責務": [
    "シーソーの左右対称性（LR MirrorTransform・成分別の対称度・合成スコア・RepairGain）を提供する"
  ],
  "依存": [
    "kadoka_shogi_core（Position・Move・攻撃判定・合法手）"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <string>

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "SymmetryWeights": "合成スコアの各成分の重みを表す（0以上・合計が正であること）"
  },
  "フィールド": {
    "piece": "駒種と手番が一致する割合の重み",
    "ownership": "所有者（手番）が一致する割合の重み",
    "shape": "駒種を抽象化（成り・馬龍を元の駒へ）して所有者と一致する割合の重み",
    "control": "左右の利きマップ（各マス・各色）が一致する割合の重み",
    "mobility": "筋ごとの可動手数の左右釣り合いの重み"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "負・NaN・全てゼロの重みは validate_symmetry_weights が invalid_argument"
  ]
}
*/
struct SymmetryWeights {
    double piece{1.0};
    double ownership{1.0};
    double shape{1.0};
    double control{1.0};
    double mobility{1.0};
};

/*
{
  "責務": {
    "SymmetryComponents": "1つの局面の左右対称度を成分ごとに表す（各値は [0,1]、1が完全対称）"
  },
  "フィールド": {
    "piece・ownership・shape・control・mobility": "各成分の対称度",
    "total": "重み付き平均による合成スコア [0,1]"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct SymmetryComponents {
    double piece{1.0};
    double ownership{1.0};
    double shape{1.0};
    double control{1.0};
    double mobility{1.0};
    double total{1.0};
};

/*
{
  "責務": {
    "validate_symmetry_weights": "重みが負・NaN・Infでなく、合計が正であるかを検査する"
  },
  "処理": [
    "1: 各重みが有限かつ0以上か確かめる",
    "2: 合計が正か確かめる"
  ],
  "引数": {
    "weights": "検査する重み"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲外なら invalid_argument"
  ]
}
*/
void validate_symmetry_weights(const SymmetryWeights& weights);

/*
{
  "責務": {
    "mirror_square": "マスを左右（筋 f を 10-f）へ写す。段は変えない"
  },
  "引数": {
    "square": "写す升（1..9）"
  },
  "戻り値": [
    "写した先の升"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲外の升は invalid_argument"
  ]
}
*/
[[nodiscard]] shogi::Square mirror_square(shogi::Square square);

/*
{
  "責務": {
    "mirror_lr": "局面を左右反転したもの（LR MirrorTransform）を返す。駒の所有者・成り・持駒・手番は保持する"
  },
  "処理": [
    "1: SFEN の盤面部を段ごとに取り出す",
    "2: 各段の9マスの並びを反転する",
    "3: 反転した盤面部で局面を組み直す"
  ],
  "引数": {
    "position": "反転する局面"
  },
  "戻り値": [
    "左右反転した局面（mirror_lr(mirror_lr(p)) == p）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "SFEN の再解析に失敗すると std::invalid_argument"
  ]
}
*/
[[nodiscard]] shogi::Position mirror_lr(const shogi::Position& position);

/*
{
  "責務": {
    "measure_symmetry": "局面の左右対称度を成分ごとに測り、重み付き平均で合成する"
  },
  "処理": [
    "1: 全81マスの駒を左右の対応マスと比べ piece・ownership・shape を求める",
    "2: weights.control が正なら利きマップの一致率を求める",
    "3: weights.mobility が正なら両色の筋別可動手数の釣り合いを求める",
    "4: 重みで正規化した平均を total とする"
  ],
  "引数": {
    "position": "測る局面",
    "weights": "成分の重み（validate 済みであること）"
  },
  "戻り値": [
    "各成分と合成値（すべて [0,1]）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] SymmetryComponents measure_symmetry(const shogi::Position& position, const SymmetryWeights& weights);

/*
{
  "責務": {
    "repair_gain": "1手で左右対称度がどれだけ回復（増加）したかを返す（RepairGain）"
  },
  "処理": [
    "1: 手後の合成値から手前の合成値を引く"
  ],
  "引数": {
    "before": "指す前の局面",
    "after": "指した後の局面",
    "weights": "成分の重み"
  },
  "戻り値": [
    "after.total - before.total（負なら悪化）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] double repair_gain(const shogi::Position& before, const shogi::Position& after,
                                 const SymmetryWeights& weights);

/*
{
  "責務": {
    "residual_asymmetry": "残存する非対称度（1 - 合成値）を返す"
  },
  "引数": {
    "components": "測定済みの成分"
  },
  "戻り値": [
    "1 - total（[0,1]）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] double residual_asymmetry(const SymmetryComponents& components);

} // namespace kadoka::specialty::seesaw
