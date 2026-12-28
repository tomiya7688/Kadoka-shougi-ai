#pragma once

#include "kadoka/reevaluation/reevaluation.hpp"
#include "kadoka/relabel/relabeler.hpp"

#include <optional>

namespace kadoka::reevaluation {

/* {
  "責務": "将棋の再評価対象（replayしたサンプル）を共通の識別子へ写す",
  "処理": ["1: gameをshogiにして3つのIDを写す", "2: 検証して返す"],
  "引数": {"source": "Relabelerの元サンプル"},
  "戻り値": "共通のSampleKey",
  "副作用": "なし",
  "エラー": "空のIDがあればstd::invalid_argument"
} */
[[nodiscard]] SampleKey shogi_sample_key(const relabel::RelabelSource& source);

/* {
  "責務": "RelabelRecordを共通のReevaluationResultへ写す",
  "処理": ["1: 評価器ごとの成否を分ける", "2: 全成功・一部失敗・全失敗の状態を決める"],
  "引数": {"record": "Multi-engine Relabelingの結果"},
  "戻り値": "共通の再評価結果",
  "副作用": "なし。元のrecordは変更しない",
  "エラー": "識別子が空ならstd::invalid_argument"
} */
[[nodiscard]] ReevaluationResult to_reevaluation_result(const relabel::RelabelRecord& record);

/* {
  "責務": "RelabelRecordの成功した評価からensemble disagreementを計算する",
  "処理": ["1: 成功した評価の行動をUSI表記で集める", "2: 共通の不一致を計算する"],
  "引数": {"record": "Multi-engine Relabelingの結果"},
  "戻り値": "成功が2件未満ならnullopt、それ以外は0から1の不一致",
  "副作用": "なし"
} */
[[nodiscard]] std::optional<double> relabel_disagreement(const relabel::RelabelRecord& record);

} /* namespace kadoka::reevaluation */
