#pragma once

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/ghost/board_ghost_net.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::shogi::ghost {

/*
{
  "責務": { "PlanesEncoder": "局面を手番側視点の特徴面へ変換する接続口（共通 feature schema は #397 / #382 の担当）" },
  "引数": { "position": "局面" },
  "戻り値": { "planes": "input_channels * 81 の特徴面" }
}
*/
using PlanesEncoder = std::function<std::vector<float>(const Position&)>;

/*
{
  "責務": { "ActionIndexer": "合法手を policy logit の番号へ対応づける接続口（共通 action encoding は #397 / #382 の担当）" },
  "引数": { "position": "局面", "move": "合法手" },
  "戻り値": { "index": "81 * policy_channels 未満の番号" }
}
*/
using ActionIndexer = std::function<std::size_t(const Position&, const Move&)>;

/*
{
  "責務": { "GhostEvaluator": "Board-GhostNet の value を共通 αβ探索の評価関数にする（Full の接続、#401）" },
  "処理": ["特徴面へ変換して推論し、value を整数へ拡大する"],
  "フィールド": {
    "net_": "モデル（参照。探索中は寿命が必要）",
    "encoder_": "特徴面の変換",
    "intrinsic_only_": "ghost を切るか"
  }
}
*/
class GhostEvaluator final : public alpha_beta::Evaluator {
  public:
    // value 1.0 に対応する整数スコア。詰み点より十分小さい（#401 の仮の値）
    static constexpr int kValueScale = 10000; // 仮の値 #401

    /*
    {
      "責務": { "GhostEvaluator": "評価関数を作る" },
      "引数": { "net": "モデル", "encoder": "特徴面の変換", "intrinsic_only": "ghost を切るか" },
      "エラー": "encoder が空なら std::invalid_argument"
    }
    */
    GhostEvaluator(const BoardGhostNet& net, PlanesEncoder encoder, bool intrinsic_only = false);

    /*
    {
      "責務": { "evaluate": "手番側視点の value を整数スコアで返す" },
      "引数": { "position": "評価する局面" },
      "戻り値": { "score": "[-kValueScale, kValueScale]" }
    }
    */
    [[nodiscard]] int evaluate(const Position& position) const override;

  private:
    const BoardGhostNet& net_;
    PlanesEncoder encoder_;
    bool intrinsic_only_;
};

/*
{
  "責務": { "ghost_raw_move": "Raw: Policy の logit が最大の合法手を返す（#401）" },
  "処理": ["合法手を作る", "各手の番号の logit を比べる。同点は合法手の列で先の手"],
  "引数": { "net": "モデル", "position": "局面", "encoder": "特徴面の変換", "indexer": "着手番号", "intrinsic_only": "ghost を切るか" },
  "戻り値": { "move": "合法手が無ければ空" },
  "エラー": "番号が policy の範囲外なら std::out_of_range、接続口が空なら std::invalid_argument"
}
*/
[[nodiscard]] std::optional<Move> ghost_raw_move(const BoardGhostNet& net, const Position& position,
                                                 const PlanesEncoder& encoder, const ActionIndexer& indexer,
                                                 bool intrinsic_only = false);

/*
{
  "責務": { "ghost_integrated_move": "Integrated: Policy の事前分布と 1 手先の Value を合わせて手を選ぶ（#401）" },
  "処理": [
    "合法手の logit だけで softmax を取り事前分布にする",
    "子局面に合法手が無ければ勝ち（1）、それ以外は子局面の value の符号を反転する",
    "value + prior_weight * prior が最大の手を返す。同点は先の手"
  ],
  "引数": {
    "net": "モデル",
    "position": "局面",
    "encoder": "特徴面の変換",
    "indexer": "着手番号。prior_weight が 0 なら使わない",
    "prior_weight": "事前分布の重み。0 なら Value だけで選ぶ",
    "intrinsic_only": "ghost を切るか"
  },
  "戻り値": { "move": "合法手が無ければ空" },
  "エラー": "ghost_raw_move と同じ"
}
*/
[[nodiscard]] std::optional<Move> ghost_integrated_move(const BoardGhostNet& net, const Position& position,
                                                        const PlanesEncoder& encoder, const ActionIndexer& indexer,
                                                        double prior_weight, bool intrinsic_only = false);

/*
{
  "責務": { "ghost_full_search": "Full: 共通の反復深化αβ探索と時間管理で手を選ぶ（#401）" },
  "引数": { "net": "モデル", "position": "局面", "encoder": "特徴面の変換", "options": "深さ・ノード数・時間の上限", "intrinsic_only": "ghost を切るか" },
  "戻り値": { "result": "共通探索の結果" },
  "エラー": "共通探索と同じ"
}
*/
[[nodiscard]] alpha_beta::SearchResult ghost_full_search(const BoardGhostNet& net, const Position& position,
                                                         const PlanesEncoder& encoder,
                                                         const alpha_beta::SearchOptions& options,
                                                         bool intrinsic_only = false);

/*
{
  "責務": { "ghost_reference_move": "Pure / Reference の ID の定義どおりに手を選ぶ（#317、#401）" },
  "処理": ["探索型は ghost_full_search、Value なしは ghost_raw_move、それ以外は ghost_integrated_move（Policy なしは重み 0）"],
  "引数": { "variant": "参照の定義", "net": "モデル", "position": "局面", "encoder": "特徴面の変換", "indexer": "着手番号", "options": "探索の上限" },
  "戻り値": { "move": "合法手が無ければ空" },
  "エラー": "module_only の定義は着手を選ばないので std::invalid_argument",
  "補足": ["統合の prior の重みは仮の値 1.0（#401）"]
}
*/
[[nodiscard]] std::optional<Move> ghost_reference_move(const GhostReferenceVariant& variant, const BoardGhostNet& net,
                                                       const Position& position, const PlanesEncoder& encoder,
                                                       const ActionIndexer& indexer,
                                                       const alpha_beta::SearchOptions& options);

} // namespace kadoka::shogi::ghost
