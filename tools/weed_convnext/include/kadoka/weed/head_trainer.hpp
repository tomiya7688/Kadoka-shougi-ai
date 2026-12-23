#pragma once

#include "kadoka/weed/board_convnext.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::weed {

/*
{
  "責務": {
    "TrainSample": "頭部の教師あり学習に使う1局面の教師データを保持する"
  },
  "処理": [
    "1: 入力 planes・合法手・教師の手・WDL を格納する"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "planes": "入力 planes（input_planes x 81、CHW）",
    "legal_moves": "合法手の Policy index（空は不可、重複は不可）",
    "teacher_move": "教師の手の Policy index（legal_moves の要素であること）",
    "wdl": "局面の結果（0 は勝ち、1 は引き分け、2 は負け。手番側から見た値）"
  },
  "副作用": "なし",
  "エラー": "検査は train_heads の中で行い、違反は std::invalid_argument",
  "補足": "対局結果そのものを学習の入力にするのは v0 の範囲外（#398）"
}
*/
struct TrainSample {
    std::vector<float> planes;
    std::vector<uint32_t> legal_moves;
    uint32_t teacher_move = 0;
    uint32_t wdl = 0;
};

/*
{
  "責務": {
    "HeadTrainConfig": "頭部の学習の設定（学習率とエポック数）を保持する"
  },
  "処理": [
    "1: 学習率とエポック数を格納する"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "learning_rate": "SGD の学習率（仮の値 #398）",
    "epochs": "教師データを回す回数（仮の値 #398）"
  },
  "副作用": "なし",
  "エラー": "学習率が正でない、またはエポック数が 0 なら train_heads が std::invalid_argument を投げる",
  "補足": "既定値は学習率 0.05、エポック数 20（仮の値 #398）"
}
*/
struct HeadTrainConfig {
    float learning_rate = 0.05f; // 仮の値 #398
    uint32_t epochs = 20;        // 仮の値 #398
};

/*
{
  "責務": {
    "HeadTrainReport": "頭部の学習の前後の損失（教師データ全体の平均）を保持する"
  },
  "処理": [
    "1: 学習前の損失と学習後の損失を格納する"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "initial_loss": "学習前の損失（Policy の交差エントロピーと WDL の交差エントロピーの和の平均）",
    "final_loss": "学習後の損失"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": "損失が下がったかを試験で確認する"
}
*/
struct HeadTrainReport {
    double initial_loss = 0.0;
    double final_loss = 0.0;
};

/*
{
  "責務": {
    "train_heads": "trunk を凍結したまま、Policy と Value の全結合層を教師データで SGD により更新する"
  },
  "処理": [
    "1: 各教師データの入力を検査し、trunk の出力と head への入力を一度だけ求めて保存する",
    "2: 学習前の損失を求める",
    "3: 各エポックで教師データを順に回し、合法手の softmax と WDL の softmax の勾配で全結合層を更新する",
    "4: 学習後の損失を求めて返す"
  ],
  "引数": {
    "model": "学習する推論モデル（trunk の重みは変更しない）",
    "samples": "教師データ（空は不可）",
    "config": "学習の設定"
  },
  "戻り値": "学習前後の損失"
}
*/
HeadTrainReport train_heads(BoardConvNeXtModel& model, const std::vector<TrainSample>& samples,
                            const HeadTrainConfig& config);

} // namespace kadoka::weed
