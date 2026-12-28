#pragma once

/* {"責務": "学習を使わない手作りの加算型評価関数と、項目ごとの内訳・ゲーム段階を提供する（Issue #206）",
    "依存": "[kadoka_shogi_alpha_beta（Evaluator 境界）]"} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <map>
#include <string>

namespace kadoka::handcrafted {

/* {"責務": "項目ごとの倍率（百分率）を保持する",
    "フィールド": "[material: 駒の価値] [hand_pieces: 持ち駒の加点] [king_safety: 玉の安全] [mobility: 利きの数] [piece_activity: 駒の位置] [pawn_structure: 歩の形] [threats: 浮き駒と当たり] [tempo: 手番]"} */
struct TermScales {
    int material = 100;
    int hand_pieces = 100;
    int king_safety = 100;
    int mobility = 100;
    int piece_activity = 100;
    int pawn_structure = 100;
    int threats = 100;
    int tempo = 100;
};

/* {"責務": "序盤側と終盤側の倍率を保持し、段階で線形に補間させる",
    "フィールド": "[opening: phase 0 の倍率] [endgame: phase 1 の倍率]",
    "補足": "既定値は対局による調整前の仮の値（Issue #206）"} */
struct Weights {
    TermScales opening{100, 50, 100, 100, 100, 100, 100, 100};
    TermScales endgame{100, 150, 150, 50, 60, 60, 100, 100};
};

/* {"責務": "評価の項目ごとの寄与（手番側の視点の cp）を保持する",
    "フィールド": "[material, hand_pieces, king_safety, mobility, piece_activity, pawn_structure, threats, tempo: 倍率を掛けた後の寄与] [total: 寄与の和] [phase: 0（序盤）から1（終盤）]"} */
struct EvaluationBreakdown {
    int material = 0;
    int hand_pieces = 0;
    int king_safety = 0;
    int mobility = 0;
    int piece_activity = 0;
    int pawn_structure = 0;
    int threats = 0;
    int tempo = 0;
    int total = 0;
    double phase = 0.0;
};

/* {"責務": "持ち駒と成駒の量から、局面の終盤度を 0 から 1 の連続値で求める（手数は使わない）",
    "引数": "[position: 局面]", "戻り値": "0（序盤）から1（終盤）の値"} */
[[nodiscard]] double game_phase(const shogi::Position& position);

/* {"責務": "重みを、設定 hash に使う名前と値の対応へ変換する",
    "引数": "[weights: 重み]", "戻り値": "キーが固定の文字列の map"} */
[[nodiscard]] std::map<std::string, std::string> weight_config(const Weights& weights);

/* {"責務": "手作りの特徴を足し合わせる、探索しない決定的な評価関数",
    "フィールド": "[weights_: 段階ごとの倍率]"} */
class HandcraftedEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {"責務": "重みを指定して評価関数を作る", "引数": "[weights: 段階ごとの倍率]", "戻り値": "評価関数"} */
    explicit HandcraftedEvaluator(Weights weights = {}) : weights_(weights) {}

    /* {"責務": "内訳の合計を手番側の視点の値として返す", "引数": "[position: 局面（変更しない）]", "戻り値": "評価値"} */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    /* {"責務": "項目ごとの寄与と段階を返す（解析・表示用）", "引数": "[position: 局面（変更しない）]", "戻り値": "内訳"} */
    [[nodiscard]] EvaluationBreakdown breakdown(const shogi::Position& position) const;

  private:
    Weights weights_;
};

} // namespace kadoka::handcrafted
