#pragma once

/*
{
  "責務": { "board_delta": "着手前後の盤面変化量（BoardDelta）を、10成分の正規化差分の重み付き和として計算する" },
  "補足": ["依存: kadoka_shogi_core（局面・合法手・攻撃判定）"]
}
*/

#include "kadoka/attack.hpp"
#include "kadoka/dynamic_machine/relations.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dynamic_machine {

using shogi::Board;
using shogi::Color;
using shogi::Position;
using shogi::Square;

/*
{
  "責務": { "DeltaComponent": "BoardDelta を構成する10成分の識別子を表す" },
  "フィールド": {
    "PiecePlacement": "占有の変化（駒の種類か色が異なる升数）",
    "Material": "盤上と持駒の価値の変化（玉を除く駒価値の差の絶対値の合計）",
    "Control": "81升×2色の利きの有無が変わった数",
    "Mobility": "両色の擬似合法手数の差の絶対値の合計",
    "LegalMoveSet": "両色の合法手数の差の絶対値の合計",
    "Contact": "接触グラフ（攻撃・防御・pin・skewer・開き・交換・玉への接触）の辺の対称差",
    "Structure": "構造（歩形・囲い・前方の歩・開いた筋と斜め・ブロック）の要素の対称差",
    "Threat": "脅威（王手・詰み・駒取り・成り・戦術目標）の要素の対称差",
    "KingSafety": "玉の周囲の危険度・守り駒数・逃げ場の数の差の絶対値の合計",
    "Promotion": "成り駒数の差の絶対値の合計"
  }
}
*/
enum class DeltaComponent : std::uint8_t {
    PiecePlacement = 0,
    Material,
    Control,
    Mobility,
    LegalMoveSet,
    Contact,
    Structure,
    Threat,
    KingSafety,
    Promotion,
};

// 成分の総数。DeltaComponent の値の個数と一致させる。
inline constexpr std::size_t kDeltaComponentCount = 10;

/*
{
  "責務": { "component_name": "成分の英名を返す（ログ・データタグ・表示に使う）" },
  "処理": ["成分の列挙値に対応する英名を選ぶ"],
  "引数": { "component": "成分" },
  "戻り値": { "name": "成分の英名（例: piece_placement）" },
  "エラー": { "unknown": "定義外の値は unknown を返す" }
}
*/
[[nodiscard]] std::string_view component_name(DeltaComponent component) noexcept;

/*
{
  "責務": { "kComponentScales": "各成分の生の差分を正規化するための固定スケール（その成分の現実的な最大値の目安）" },
  "補足": [
    "正規化は raw / scale。飽和させない（線形）ため、スケールの設定が結果の順序を決める",
    "値は仮の値。実測後に見直す。#359"
  ]
}
*/
inline constexpr std::array<double, kDeltaComponentCount> kComponentScales{
    81.0,  // PiecePlacement: 盤上の占有が変わった升数（最大81） #359
    40.0,  // Material: 盤上と持駒の価値差の絶対値の合計 #359
    162.0, // Control: 81升×2色の利きの変化数（最大162） #359
    100.0, // Mobility: 両色の擬似合法手数の差の絶対値の合計 #359
    100.0, // LegalMoveSet: 両色の合法手数の差の絶対値の合計 #359
    80.0,  // Contact: 接触グラフの辺の対称差 #359
    40.0,  // Structure: 構造の要素の対称差 #359
    40.0,  // Threat: 脅威の要素の対称差 #359
    36.0,  // KingSafety: 玉の危険度・守り・逃げ場の差の合計 #359
    4.0,   // Promotion: 成り駒数の差の絶対値の合計 #359
};

/*
{
  "責務": { "PositionFeatures": "1局面の盤面特徴量を、手番に依らず両色について保持する" },
  "フィールド": {
    "board": "盤面の複製（占有の比較に使う）",
    "control": "色ごとの81升の利きの有無（升の添字は square_index で求める）",
    "pseudo_mobility": "色ごとの擬似合法手数",
    "legal_moves": "色ごとの合法手数（相手玉を取れる局面では玉取りを除いた擬似合法手数で近似する）",
    "material_on_board": "色ごとの盤上の駒価値（玉を除く）",
    "material_in_hand": "色ごとの持駒の価値",
    "king_danger": "色ごとの玉の周囲で敵の利きに入る升数と王手の有無の合計",
    "promoted_pieces": "色ごとの成り駒数",
    "threatened_pieces": "色ごとの敵の利きに入る非玉駒数",
    "checking_moves": "色ごとの王手になる擬似合法手数（相手玉を取る手は除く。相手玉が既に王手を受けている局面では0）",
    "open_files": "色ごとの自分の歩の無い筋数",
    "attack_edges": "両色の攻撃の辺の数の合計（色ごとに、敵駒を取れる擬似合法手の移動元と行先の組を重複なく数える）",
    "relations": "接触グラフ・構造・脅威の要素と、玉の守り駒数・逃げ場の数"
  },
  "補足": ["色の添字は Color の値（黒=0, 白=1）"]
}
*/
struct PositionFeatures {
    Board board{};
    std::array<std::array<bool, 81>, 2> control{};
    std::array<int, 2> pseudo_mobility{};
    std::array<int, 2> legal_moves{};
    std::array<int, 2> material_on_board{};
    std::array<int, 2> material_in_hand{};
    std::array<int, 2> king_danger{};
    std::array<int, 2> promoted_pieces{};
    std::array<int, 2> threatened_pieces{};
    std::array<int, 2> checking_moves{};
    std::array<int, 2> open_files{};
    int attack_edges{0};
    BoardRelations relations{};
};

/*
{
  "責務": { "piece_value": "駒種の価値を返す（持駒と盤上の材料差の計算に使う）" },
  "処理": ["駒種ごとの固定価値を選ぶ（玉と空は0）"],
  "引数": { "type": "駒種" },
  "戻り値": { "value": "駒の価値（歩=1から竜=12）" }
}
*/
[[nodiscard]] int piece_value(shogi::PieceType type) noexcept;

/*
{
  "責務": { "square_index": "升を 0..80 の添字に変換する" },
  "処理": ["筋と段（1..9）から (筋-1)*9+(段-1) を求める"],
  "引数": { "square": "変換する升（有効な升であること）" },
  "戻り値": { "index": "0..80 の添字" }
}
*/
[[nodiscard]] std::size_t square_index(Square square) noexcept;

/*
{
  "責務": { "extract_features": "局面から両色分の盤面特徴量を抽出する（Core の局面から BoardDelta の入力を作る adapter）" },
  "処理": [
    "盤面・持駒から材料・成り駒・開いた筋を数える",
    "色ごとに手番を付け替えた局面で擬似合法手と合法手を数える",
    "81升の利きと玉の周囲の危険度を数える",
    "敵の利きに入る非玉駒と攻撃の辺を数える",
    "王手になる擬似合法手を数える（相手玉を取る手は除く）"
  ],
  "引数": { "position": "抽出する局面（手番は結果に影響しない）" },
  "戻り値": { "features": "抽出した特徴量" }
}
*/
[[nodiscard]] PositionFeatures extract_features(const Position& position);

/*
{
  "責務": { "DynamicSignature": "1着手の盤面変化量を成分ごとに分解して保存する（同じ総量でも内訳を区別するため）" },
  "フィールド": {
    "raw": "成分ごとの生の差分",
    "normalized": "raw を scale で割った値",
    "weighted": "重みを掛けた値",
    "total": "weighted の合計（BoardDelta。L2 距離では重み付き二乗和の平方根）",
    "promotion_activity": "成る手の PromotionDelta（#357 の成分ごとの絶対値の合計）。2局面だけの評価では0"
  }
}
*/
struct DynamicSignature {
    std::array<double, kDeltaComponentCount> raw{};
    std::array<double, kDeltaComponentCount> normalized{};
    std::array<double, kDeltaComponentCount> weighted{};
    double total{0.0};
    double promotion_activity{0.0};
};

/*
{
  "責務": { "DeltaDistance": "成分の差分から総量を作る距離の種類" },
  "フィールド": { "WeightedL1": "重み×正規化差分の和（公式）", "WeightedL2": "重み×正規化差分の二乗和の平方根（比較用）" }
}
*/
enum class DeltaDistance : std::uint8_t {
    WeightedL1 = 0,
    WeightedL2,
};

// PromotionDelta の合計を割る固定の尺度。仮の値。#359
inline constexpr double kPromotionActivityScale = 40.0;

/*
{
  "責務": { "BoardDeltaEvaluator": "2局面の特徴量の差から BoardDelta と成分内訳を計算する差し替え可能な評価器" },
  "フィールド": { "weights_": "成分ごとの非負の重み（既定はすべて1.0）", "distance_": "総量の作り方（既定は重み付き L1）" },
  "補足": ["成分の差は絶対値で測るため、良し悪しではなく変化の大きさを見る（方向を問わない）"]
}
*/
class BoardDeltaEvaluator {
  public:
    /*
    {
      "責務": { "BoardDeltaEvaluator": "重みを検証して評価器を作る" },
      "処理": ["重みが有限で0以上であることを確かめる", "重みを保存する"],
      "引数": { "weights": "成分ごとの重み（既定は全成分1.0）", "distance": "総量の距離（既定は重み付き L1）" },
      "戻り値": [],
      "エラー": { "std::invalid_argument": "重みが負または非有限のとき" }
    }
    */
    explicit BoardDeltaEvaluator(std::array<double, kDeltaComponentCount> weights = default_weights(),
                                 DeltaDistance distance = DeltaDistance::WeightedL1);

    /*
    {
      "責務": { "default_weights": "全成分の既定の重み（1.0）を返す" },
      "引数": {},
      "戻り値": { "weights": "全成分が1.0の配列" }
    }
    */
    [[nodiscard]] static std::array<double, kDeltaComponentCount> default_weights() noexcept;

    /*
    {
      "責務": { "evaluate": "着手前後の特徴量から成分内訳つきの BoardDelta を計算する" },
      "処理": ["成分ごとの生の差分を求める", "scale で正規化する", "重みを掛けて合計する"],
      "引数": { "before": "着手前の特徴量", "after": "着手後の特徴量" },
      "戻り値": { "signature": "成分内訳と総量" }
    }
    */
    [[nodiscard]] DynamicSignature evaluate(const PositionFeatures& before, const PositionFeatures& after) const;

    /*
    {
      "責務": { "evaluate": "2局面から直接 BoardDelta を計算する（特徴量の抽出を含む）" },
      "処理": ["両局面の特徴量を抽出する", "特徴量の版の evaluate に渡す"],
      "引数": { "before": "着手前の局面", "after": "着手後の局面" },
      "戻り値": { "signature": "成分内訳と総量" }
    }
    */
    [[nodiscard]] DynamicSignature evaluate(const Position& before, const Position& after) const;

    /*
    {
      "責務": { "evaluate_move": "指し手が分かる場合の BoardDelta を計算する（成る手は #357 の PromotionDelta を成り成分に足す）" },
      "処理": [
        "2局面の特徴量から evaluate する",
        "成る手なら kadoka::mei の promotion_delta_features を求め、絶対値の合計を尺度で割って成り成分に足し、総量を作り直す"
      ],
      "引数": {
        "position": "着手前の局面",
        "move": "position の合法手",
        "before": "position の特徴量",
        "after": "着手後の特徴量"
      },
      "戻り値": { "signature": "成分内訳と総量" }
    }
    */
    [[nodiscard]] DynamicSignature evaluate_move(const Position& position, const shogi::Move& move,
                                                 const PositionFeatures& before, const PositionFeatures& after) const;

    /*
    {
      "責務": { "weights": "設定された重みを返す" },
      "引数": {},
      "戻り値": { "weights": "成分ごとの重み" }
    }
    */
    [[nodiscard]] const std::array<double, kDeltaComponentCount>& weights() const noexcept;

  private:
    /*
    {
      "責務": { "combine": "正規化済みの成分から重み付きの値と総量を作り直す" },
      "引数": { "signature": "normalized を入れた内訳" },
      "戻り値": []
    }
    */
    void combine(DynamicSignature& signature) const noexcept;

    std::array<double, kDeltaComponentCount> weights_{};
    DeltaDistance distance_{DeltaDistance::WeightedL1};
};

/*
{
  "責務": { "kHighTransitionThreshold": "高遷移とみなす BoardDelta の既定のしきい値" },
  "補足": ["値は仮の値。実測後に定義する設定値。#359"]
}
*/
inline constexpr double kHighTransitionThreshold = 1.0; // 仮の値。実測後に定める #359

// 成分の急な変化とみなす正規化値。仮の値。#359
inline constexpr double kExplosionThreshold = 0.25;

/*
{
  "責務": { "dataset_tags": "1着手の変化量から、データセット用のタグを作る" },
  "処理": [
    "総量が0より大きく threshold 以上なら high_transition を付ける",
    "重み付き合計の半分以上を占める成分があれば dominant:成分名 を付ける（総量が0なら付けない）",
    "正規化値が kExplosionThreshold 以上の material・control・mobility は 成分名_explosion を付ける"
  ],
  "引数": {
    "signature": "変化量の内訳",
    "threshold": "高遷移のしきい値（0以上の有限値）"
  },
  "戻り値": { "tags": "付けたタグの列（付与順は high_transition が先）" },
  "エラー": { "std::invalid_argument": "threshold が負または非有限のとき" }
}
*/
[[nodiscard]] std::vector<std::string> dataset_tags(const DynamicSignature& signature,
                                                    double threshold = kHighTransitionThreshold);

/*
{
  "責務": { "transition_tags": "指し手の種類から、遷移のデータセット用タグを作る" },
  "処理": ["取る手は capture、打つ手は drop、成る手は promotion、王手は check を付ける"],
  "引数": {
    "position": "着手前の局面",
    "move": "position の合法手"
  },
  "戻り値": { "tags": "付けたタグの列（capture・drop・promotion・check の順）" }
}
*/
[[nodiscard]] std::vector<std::string> transition_tags(const Position& position, const shogi::Move& move);

} // namespace kadoka::dynamic_machine
