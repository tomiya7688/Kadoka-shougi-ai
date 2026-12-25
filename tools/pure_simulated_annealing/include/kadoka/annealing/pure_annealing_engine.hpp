#pragma once

// {
//   責務: [Simulated Annealingの根手探索をCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する],
//   依存: [kadoka_shogi_core（合法手・局面遷移）] [kadoka_shogi_alpha_beta（評価関数の境界と詰み点）] [kadoka_shogi_best_manifest（競技個体）]
// }

#include "kadoka/annealing/simulated_annealing.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::annealing {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kPureSimulatedAnnealingId = "pure_simulated_annealing";

/*
{
  "責務": { "PureAnnealingOptions": "Simulated Annealingの根手探索の設定を保持する" },
  "フィールド": {
    "seed": "候補の並べ替え・近傍選択・受理判定に使う乱数seed",
    "initial_temperature": "初期温度。空なら校正（評価差の中央値）で決める",
    "cooling_rate": "反復ごとに温度へ掛ける係数（0以上1以下）",
    "max_iterations": "反復の上限",
    "calibration_samples": "初期温度の校正に使う候補数（初期温度を指定しない時は1以上）",
    "minimax_depth": "根手の評価に使う固定深さのminimax（既定の深さ。search の depth_limit があればそれを使う）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（暫定値。#484 で調整）"
  },
  "補足": ["既定値は暫定の設定。対局試験の結果で変わり得るため、変えた時は設定の hash も変える"]
}
*/
struct PureAnnealingOptions {
    std::uint64_t seed = 0;
    std::optional<double> initial_temperature{};
    double cooling_rate = 0.95;
    std::size_t max_iterations = 64; // 暫定値 #484
    std::size_t calibration_samples = 8; // 暫定値 #484
    int minimax_depth = 2; // 暫定値 #484
    std::int64_t default_node_limit = 20000; // 暫定値 #484
};

/*
{
  "責務": { "PureAnnealingEngine": "Simulated Annealingの根手探索をCoreのEngineとして動かす。合法手・終局判定はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ詰みの評価を返す",
    "各根手を固定深さのminimaxで評価する（ノード上限と時間上限を超えたら評価を捨てて止める）",
    "評価を run_simulated_annealing に渡して最良の根手を得る",
    "評価が1つも終わらなければ最初の合法手を返す（合法fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する（対照群と同じ評価器）",
    "相手の協力を前提にしない。手番側の視点のスコアを返す"
  ]
}
*/
class PureAnnealingEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [PureAnnealingEngine: 探索の設定を保持して探索器を作る],
    //   引数: [options: 探索の設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [cooling_rate が0から1の範囲外、initial_temperature が負、初期温度未指定で calibration_samples が0、minimax_depth が1未満、default_node_limit が1未満ならinvalid_argument]
    // }
    explicit PureAnnealingEngine(PureAnnealingOptions options = {});

    // {
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: "pure_simulated_annealing"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手をSimulated Annealingで選ぶ],
    //   処理: [1: 合法手を生成する] [2: 根手の評価をrun_simulated_annealingに任せる] [3: 最良の根手と評価値を返す],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由の説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    PureAnnealingOptions options_;
};

// {
//   責務: [make_pure_annealing_participant: Registryに登録する pure_simulated_annealing の競技個体を作る],
//   引数: [なし],
//   戻り値: [participant: family・model・設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_pure_annealing_participant();

} // namespace kadoka::annealing
