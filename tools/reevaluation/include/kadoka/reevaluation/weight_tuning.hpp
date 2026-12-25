#pragma once

#include "kadoka/reevaluation/reevaluation.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::reevaluation {

/* {
  "責務": "リーグ対局で観測した1サンプルの結果を、重み調整の入力として保持する",
  "フィールド": {
    "key": "観測したサンプルの識別子",
    "evidence": "再評価の依頼時点の信頼度根拠",
    "league_games": "このサンプルの元ラベルが使われたリーグ対局数（1以上）",
    "league_losses": "そのうち元ラベルに基づく判断が負けた対局数（league_games以下）"
  },
  "補足": "観測された誤り率 league_losses / league_games を、元ラベルの誤りの代理指標として使う。対局数が多いほど重みが大きい"
} */
struct LeagueReevaluationObservation {
    SampleKey key;
    ReevaluationEvidence evidence;
    std::size_t league_games = 0;
    std::size_t league_losses = 0;
};

/* {
  "責務": "重み調整の標本数・探索の細かさ・重みの下限を保持する",
  "フィールド": {
    "min_observations": "調整を行う最小の観測数（1以上）。未満なら既定の重みを保つ",
    "grid_steps": "信頼度の補数の重みを探索する区間の分割数（1以上）",
    "min_weight": "どちらの重みも下回らない下限（0以上0.5未満）"
  },
  "補足": "既定値はいずれも #212 の v1 仮の設定で、リーグ結果の実測で見直す前提。理由は各フィールドの説明を参照"
} */
struct WeightTuningConfig {
    std::size_t min_observations =
        30; // #212 観測が少ない時の揺れを避けるための v1 の仮の下限。格子探索の誤差が標本の揺れに埋もれない目安として置く
    std::size_t grid_steps = 20; // #212 0.05刻みで探索する v1 の仮の分割数。既定の0.5を格子に含めるため偶数にする
    double min_weight = 0.1; // #212 片方の信号を無視しないための v1 の仮の下限。0にすると一方の根拠が常に無視される
};

/* {
  "責務": "重み調整の結果と、調整したかどうかの理由を保持する",
  "フィールド": {
    "uncertainty_weight": "調整後の信頼度の補数の重み",
    "disagreement_weight": "調整後の評価器間の不一致の重み（1からuncertainty_weightを引いた値）",
    "used_observations": "調整に使った観測数",
    "adjusted": "既定の重みから変わったか",
    "loss_before": "既定の重みでの対局数重み付き二乗誤差",
    "loss_after": "調整後の重みでの対局数重み付き二乗誤差"
  },
  "補足": "観測数が min_observations 未満なら調整せず既定の重みを返し、adjusted は false になる"
} */
struct WeightTuningResult {
    double uncertainty_weight = 0.5;
    double disagreement_weight = 0.5;
    std::size_t used_observations = 0;
    bool adjusted = false;
    double loss_before = 0.0;
    double loss_after = 0.0;
};

/* {
  "責務": "リーグ対局の観測から、優先度の重みを格子探索で調整する",
  "処理": [
    "1: 設定と観測を検証する",
    "2: 観測数が不足なら既定の重み0.5・0.5を返す",
    "3: 既定の重みで対局数重み付き二乗誤差を求める",
    "4: 下限を守る格子上の信頼度の補数の重みを順に評価し、誤差が厳密に小さいものを採る",
    "5: 結果と誤差の前後を返す"
  ],
  "引数": {
    "observations": "リーグ対局の観測の一覧",
    "config": "標本数・探索の細かさ・下限"
  },
  "戻り値": "調整後の重みと結果の要約",
  "副作用": "なし",
  "エラー": "観測や設定が契約を満たさない時はstd::invalid_argument"
} */
WeightTuningResult tune_priority_weights(const std::vector<LeagueReevaluationObservation>& observations,
                                         const WeightTuningConfig& config = {});

} /* namespace kadoka::reevaluation */
