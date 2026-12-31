#pragma once

// {
//   責務: [炭素呼吸の公式AIをCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する],
//   依存: [kadoka_shogi_core（合法手・局面遷移・攻撃判定）] [kadoka_shogi_alpha_beta（評価関数の境界と詰み点）] [kadoka_shogi_best_manifest（競技個体）] [kadoka_shogi_carbon_breathing（守備構造モデル）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/carbon/carbon_model.hpp"
#include "kadoka/engine.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::carbon {

/*
{
  "責務": { "CarbonBreathingOptions": "炭素呼吸の根手探索の設定を保持する" },
  "フィールド": {
    "minimax_depth": "根手の評価に使う固定深さのminimax（search の depth_limit があればそれを使う）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（初期値 #339）",
    "bond_bias_cp": "相手の攻撃を受けている時、一致する金銀1枚あたりに与える加点（cp）（初期値 #339）",
    "bias_cap_cp": "ダイヤモンドの加点の上限（cp）。上限を超えて囲いを評価しない（初期値 #339）",
    "sublimation_cp": "安全な時に守備駒を攻撃へ転換する手の加点（cp）（初期値 #339）"
  },
  "補足": ["既定値は初期の設定（#339）。変えた時は設定の hash も変える", "加点は相手が攻めている時だけ与える（攻められていない時に囲いを評価しない）"]
}
*/
struct CarbonBreathingOptions {
    int minimax_depth = 2;
    std::int64_t default_node_limit = 20000; // 初期値 #339
    int bond_bias_cp = 40;                   // 初期値 #339
    int bias_cap_cp = 150;                   // 初期値 #339
    int sublimation_cp = 30;                 // 初期値 #339
};

/*
{
  "責務": { "CarbonBreathingEngine": "炭素呼吸の根手探索をCoreのEngineとして動かす。合法手・終局判定はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ投了相当の結果を返す",
    "各根手を固定深さのminimaxで評価する（ノード上限と時間上限を超えたら、その根手の評価を捨てて止める）",
    "完了した根手の中から最良を選ぶ（詰みは加点より優先される）",
    "完了した評価が1つも無ければ最初の合法手を返す（合法fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": [
    "葉の評価は KingSafetyEvaluator に、攻められている時だけ守備構造の加点を足す",
    "相手の協力を前提にしない。手番側の視点のスコアを返す"
  ]
}
*/
class CarbonBreathingEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [CarbonBreathingEngine: 探索の設定を保持して探索器を作る],
    //   引数: [options: 探索の設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [minimax_depth が1未満、default_node_limit が1未満、bond_bias_cp が0未満、bias_cap_cp が0未満ならinvalid_argument]
    // }
    explicit CarbonBreathingEngine(CarbonBreathingOptions options = {});

    // {
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: "carbon_breathing"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手を炭素呼吸の評価で選ぶ],
    //   処理: [1: 合法手を生成する] [2: 各根手を固定深さminimaxで予算付きに評価する] [3: 完了した根手の最良を返す] [4: 完了が無ければ最初の合法手を返す],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由の説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    CarbonBreathingOptions options_;
};

// {
//   責務: [make_carbon_breathing_participant: Registryに登録する carbon_breathing の競技個体を作る],
//   引数: [なし],
//   戻り値: [participant: family・model・設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_carbon_breathing_participant();

} // namespace kadoka::carbon
