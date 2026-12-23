#pragma once

/* {
  "責務": "[SearchConfidence v1: 反復深化の各 iteration で得た根拠から、根の選択手がどれだけ安定しているかを 0 から 1 の信頼度にする（Issue #206）]",
  "依存": "[kadoka_shogi_core（指し手の型 shogi::Move）]",
  "補足": "[評価値の絶対値は使わない。信頼度は勝率ではなく、現在の探索で選んだ手が深さを跨いで安定した度合いを表す]"
} */

#include "kadoka/types.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::search_confidence {

/* {
  "責務": "[IterationObservation: 1 iteration（1 つの深さ）の探索で得た、信頼度の根拠になる値を保持する]",
  "フィールド": "[depth: 完了した深さ（1以上。観測の列では昇順に並べる）] [best_move: 根の最善手（合法手が無い時は空）] [best_score: 最善手の評価値（手番側の視点の cp）] [second_score: 根の次点候補の評価値（候補が1つだけの時は空）] [pv: 最善手から始まる読み筋（空でもよい）]",
  "補足": "[second_score が空の時は、迷う余地が無い（候補が1つ）と扱う]"
} */
struct IterationObservation {
    int depth = 0;
    std::optional<shogi::Move> best_move{};
    int best_score = 0;
    std::optional<int> second_score{};
    std::vector<shogi::Move> pv{};
};

/* {
  "責務": "[SearchConfidenceConfig: 信頼度の正規化の基準、安定度を見る範囲、各成分の重みを保持する]",
  "フィールド": "[window: 安定度を見る直近の iteration 数（2以上）] [pv_prefix_length: PV 先頭の比較手数（1以上）] [margin_scale_cp: 根の差 margin を margin / (margin + 基準) で正規化する基準（cp、正の有限値）] [score_scale_cp: 評価値の平均変動を基準 / (基準 + 変動) で正規化する基準（cp、正の有限値）] [depth_scale: 完了深さを depth / (depth + 基準) で正規化する基準（ply、正の有限値）] [weight_root_margin / weight_best_move_stability / weight_score_stability / weight_pv_stability / weight_completed_depth: 各成分の重み（0以上の有限値。利用できる成分の重みの合計は正であること）]",
  "補足": "[既定値は v1 の出発点。学習や対局による調整を行うまで固定し、変更時は仕様書と同時に更新する]"
} */
struct SearchConfidenceConfig {
    std::size_t window = 3;
    std::size_t pv_prefix_length = 3;
    double margin_scale_cp = 100.0;
    double score_scale_cp = 100.0;
    double depth_scale = 8.0;
    double weight_root_margin = 1.0;
    double weight_best_move_stability = 1.0;
    double weight_score_stability = 1.0;
    double weight_pv_stability = 1.0;
    double weight_completed_depth = 1.0;
};

/* {
  "責務": "[SearchConfidenceComponents: 信頼度の各成分を保持する。利用できない成分は空にする]",
  "フィールド": "[root_margin: 最後の観測の根の差（最善と次点の評価値差）を正規化した値（0以上1未満）。次点が無ければ1] [best_move_stability: 直近 window 個の観測で最善手が変わらなかった割合（観測2件以上）] [score_stability: 直近 window 個の観測での評価値の平均変動を正規化した値（観測2件以上）] [pv_stability: 直近2件の PV 先頭 pv_prefix_length 手の一致率（観測2件以上で最後の PV が空でない時）] [completed_depth: 最後の完了深さを正規化した値]"
} */
struct SearchConfidenceComponents {
    std::optional<double> root_margin{};
    std::optional<double> best_move_stability{};
    std::optional<double> score_stability{};
    std::optional<double> pv_stability{};
    std::optional<double> completed_depth{};
};

/* {
  "責務": "[SearchConfidenceResult: 信頼度と、その計算に使った成分を保持する]",
  "フィールド": "[components: 利用できた成分の値] [confidence: 利用できた成分の重み付き平均（0から1）] [evidence_count: 計算に寄与した成分の数]"
} */
struct SearchConfidenceResult {
    SearchConfidenceComponents components{};
    double confidence = 0.0;
    std::size_t evidence_count = 0;
};

/* {
  "責務": "[score_search_confidence: 深さの昇順の観測から、根の最善手の安定度を信頼度（0から1）にする]",
  "処理": "[1: 設定の値の範囲と観測の並びを検証する] [2: 最後の観測から根の差と完了深さを求める] [3: 直近 window 個の観測から最善手・評価値・PV の安定度を求める] [4: 利用できた成分の重み付き平均を信頼度とする]",
  "引数": "[observations: iteration ごとの観測（深さの昇順、1件以上）] [config: 正規化の基準・範囲・重み]",
  "戻り値": "[result: 成分・信頼度・寄与した成分数]",
  "副作用": "[なし]",
  "エラー": "[設定の値が範囲外、観測が空、深さが1未満か昇順でない、最後の観測の最善手が無い、次点が最善手より高い、利用できる成分の重みの合計が0の時は std::invalid_argument]"
} */
[[nodiscard]] SearchConfidenceResult score_search_confidence(const std::vector<IterationObservation>& observations,
                                                             const SearchConfidenceConfig& config);

} /* namespace kadoka::search_confidence */
