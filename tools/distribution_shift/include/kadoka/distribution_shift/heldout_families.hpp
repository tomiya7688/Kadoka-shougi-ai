#pragma once

/* {
  "責務": "Issue #287 の held-out AI families の純粋な検査を提供する。学習に使う相手の系統と、評価だけに使う held-out の系統が重ならないことを確かめる",
  "依存": [
    "標準ライブラリのみ"
  ],
  "補足": [
    "学習データへの実際の適用・対局による out-of-distribution 評価は未実装（依存: 学習基盤 / 対局評価。Issue #287）",
    "系統の識別子は呼び出し側が与える文字列で、本モジュールは系統の意味を決めない"
  ]
} */

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::distribution_shift {

/* {
  "責務": {
    "HeldOutSplit": "学習に使う系統の一覧と、評価だけに使う held-out 系統の一覧の組"
  },
  "処理": [
    "両方の一覧を保持する"
  ],
  "フィールド": {
    "train_families": "学習に使ってよい系統の識別子",
    "heldout_families": "学習に使ってはいけない held-out 系統の識別子"
  },
  "補足": [
    "検査は validate_heldout_split で行う"
  ]
} */
struct HeldOutSplit {
    std::vector<std::string> train_families;
    std::vector<std::string> heldout_families;
};

/* {
  "責務": "held-out 系統の分割が妥当であることを確かめる。held-out は空であってはならず、どちらの一覧も空の識別子や重複を含まず、両者は重ならない",
  "処理": [
    "held-out 一覧が空なら例外にする",
    "空の識別子または一覧内の重複があれば例外にする",
    "学習と held-out に同じ識別子があれば例外にする"
  ],
  "引数": {
    "split": "検査する分割"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不正な分割は invalid_argument を送出する"
  ],
  "補足": [
    "held-out 一覧が空の分割は、未知の系統での評価が無いため許さない（Issue #287）"
  ]
} */
void validate_heldout_split(const HeldOutSplit& split);

/* {
  "責務": "学習に使う系統の一覧のうち、held-out の系統に当たるものを探す。学習の入力に held-out を混ぜていないかを確かめるために使う",
  "処理": [
    "学習に使う系統の識別子それぞれが held-out 一覧に含まれるかを調べる",
    "当たったものを重複を除き、辞書順に並べて返す"
  ],
  "引数": {
    "training_families": "学習の入力に使う系統の識別子",
    "heldout_families": "held-out 系統の識別子"
  },
  "戻り値": {
    "leaks": "学習の入力に混ざっている held-out 系統の識別子（無ければ空）"
  },
  "副作用": [],
  "エラー": [],
  "補足": [
    "空文字列の識別子は通常の文字列として比べる。妥当性は validate_heldout_split で検査する"
  ]
} */
std::vector<std::string> find_heldout_leaks(std::span<const std::string> training_families,
                                            std::span<const std::string> heldout_families);

/* {
  "責務": "学習候補の各サンプルの系統を見て、held-out 系統に属さないサンプルの添字だけを残す。学習データから held-out を実際に外す処理の純粋部分（Issue #287）",
  "処理": [
    "各サンプルの系統の識別子が空なら例外にする（所属が確かめられないサンプルは学習に入れない）",
    "系統が held-out 一覧に含まれるサンプルの添字を捨てる",
    "残した添字を昇順で返す"
  ],
  "引数": {
    "sample_families": "サンプルごとの系統の識別子（添字はサンプルの位置と対応する）",
    "heldout_families": "held-out 系統の識別子"
  },
  "戻り値": {
    "kept_indices": "学習に使ってよいサンプルの添字（昇順。held-out が無ければ全添字）"
  },
  "副作用": [],
  "エラー": [
    "空の系統の識別子があれば invalid_argument を送出する"
  ],
  "補足": [
    "学習データ（ファイルや局面）への実際の適用は学習基盤の接続（後続。Issue #287）",
    "held-out 一覧の妥当性は validate_heldout_split で別に検査する"
  ]
} */
std::vector<std::size_t> select_training_indices(std::span<const std::string> sample_families,
                                                 std::span<const std::string> heldout_families);

} // namespace kadoka::distribution_shift
