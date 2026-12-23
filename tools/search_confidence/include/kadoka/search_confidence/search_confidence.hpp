#pragma once

#include <cstdint>

namespace kadoka::search_confidence {

/* {
  "責務": {"SearchConfidenceConfig": "探索の安定性からconfidenceを計算する際の正規化の尺度と既定値を保持する"},
  "フィールド": {
    "margin_scale_cp": "root marginを0.5へ正規化する評価値差（centipawn、正）。既定値100は既存の候補差（confidence scorer）の尺度に合わせる（#206）",
    "score_scale_cp": "depth増加時のscore変動を0.5へ正規化する評価値差（centipawn、正）。既定値100は仕様未確定の目安（#206）",
    "completion_depth_scale": "completed_depthを0.5へ正規化する深さ（ply、正）。既定値8は既存の深さ指標（confidence scorer）の尺度に合わせる（#206）"
  },
  "補足": ["各尺度は正の有限値のみ有効。値の意味は固定式の定義を正本とし、重みは全指標で等しい"]
} */
struct SearchConfidenceConfig {
    double margin_scale_cp = 100.0;      /* 既定値100cp: root marginの半減尺度（#206） */
    double score_scale_cp = 100.0;       /* 既定値100cp: score変動の半減尺度（#206） */
    double completion_depth_scale = 8.0; /* 既定値8ply: 完了深さの半減尺度（#206） */
};

/* {
  "責務": {"SearchConfidenceInputs": "探索結果から得た、信頼度計算に使う観測値を保持する"},
  "フィールド": {
    "root_margin_cp": "最善手と次点手の評価値差（centipawn、0以上の有限値）",
    "best_move_changes": "直近window_size iterationの中でbest moveが変わった回数",
    "window_size": "best moveの変化を数える直近のiteration数（1以上）。既定値4は仕様未確定の目安で、実測後に調整する（#206）",
    "score_delta_cp": "depthを増やした時のscore変動の絶対値（centipawn、0以上の有限値）",
    "pv_match_ratio": "前回と今回のPV先頭数手の一致率（0以上1以下）",
    "completed_depth": "完了したiterationの深さ（ply、0以上）"
  }
} */
struct SearchConfidenceInputs {
    double root_margin_cp = 0.0;
    std::uint32_t best_move_changes = 0;
    std::uint32_t window_size = 4; /* 既定値4: 直近4 iterationを見る（#206） */
    double score_delta_cp = 0.0;
    double pv_match_ratio = 1.0;
    std::uint32_t completed_depth = 0;
};

/* {
  "責務": {"SearchConfidenceResult": "各安定性指標の正規化値と、それらの平均であるconfidenceを保持する"},
  "フィールド": {
    "root_margin": "root marginの正規化値（0以上1未満）",
    "best_move_stability": "best moveが変わらなかった割合（0以上1以下）",
    "score_stability": "score変動の正規化値（0より大きく1以下）",
    "pv_stability": "PV先頭数手の一致率（入力値をそのまま保持）",
    "completion": "完了深さの正規化値（0以上1未満）",
    "confidence": "上記5指標の単純平均（0以上1以下）。勝率ではなく、選択手の安定度を表す"
  }
} */
struct SearchConfidenceResult {
    double root_margin = 0.0;
    double best_move_stability = 0.0;
    double score_stability = 0.0;
    double pv_stability = 0.0;
    double completion = 0.0;
    double confidence = 0.0;
};

/* {
  "責務": {"score_search_confidence": "探索の安定性観測から、同じ入力に対して常に同じconfidenceを計算する"},
  "処理": [
    "設定と観測値の有効範囲を検証する",
    "root margin、best move安定度、score安定度、PV一致率、完了深さを0から1へ正規化する",
    "5指標の単純平均をconfidenceとして返す"
  ],
  "引数": {
    "inputs": "探索結果から得た観測値",
    "config": "正規化の尺度。省略時は既定値"
  },
  "戻り値": {"result": "各指標の正規化値とconfidence"},
  "エラー": {"std::invalid_argument": "非有限値、範囲外の値、window_sizeが0、best_move_changesがwindow_sizeを超える、尺度が正でない場合"},
  "補足": ["confidenceは追加探索でroot best moveが変わりにくさの目安であり、勝率として解釈しない"]
} */
SearchConfidenceResult score_search_confidence(const SearchConfidenceInputs& inputs,
                                               const SearchConfidenceConfig& config = {});

} /* namespace kadoka::search_confidence */
