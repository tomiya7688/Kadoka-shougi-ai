#pragma once

#include "kadoka/engine.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::successor {

/*
{
  "責務": { "kFeatureDim": "局面特徴量 φ の次元数を定める" },
  "補足": ["次元は 3（駒得、相手の王手、相手の合法手数）。変更は設計変更として扱う（#552）"]
}
*/
inline constexpr std::size_t kFeatureDim = 3;

/*
{
  "責務": { "FeatureVector": "根の手番から見た局面特徴量 φ を保持する固定長ベクトル" },
  "補足": ["要素の意味は feature_vector の説明を見る"]
}
*/
using FeatureVector = std::array<double, kFeatureDim>;

/*
{
  "責務": { "PolicyMatrix": "1つの policy の成功特徴量モデル M を保持する。ψ(s,a) = M φ(s')" },
  "補足": ["行 i・列 j の要素が M_ij。単位行列は特徴量をそのまま使う policy"]
}
*/
using PolicyMatrix = std::array<std::array<double, kFeatureDim>, kFeatureDim>;

/*
{
  "責務": { "SuccessorFeatureGpiConfig": "複数の policy の成功特徴量モデルと報酬の重みを保持する" },
  "フィールド": {
    "policies": "policy ごとの成功特徴量モデル M_i。空なら GPI の max が定義できない",
    "reward_weights": "報酬の重み w。報酬は w と φ の内積で表す"
  },
  "補足": [
    "既定値は暫定 preset（#552）。学習で w と M_i を調整する仕組みは未実装（学習の依存先は #552 の欠落リストに書く）",
    "値の尺度を決めるまで score_cp は 0 を返す（#552）"
  ]
}
*/
struct SuccessorFeatureGpiConfig {
    std::vector<PolicyMatrix> policies{
        PolicyMatrix{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}},
        PolicyMatrix{{{1.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}},
    };
    FeatureVector reward_weights{1.0, 0.5, -0.5};
};

/*
{
  "責務": { "feature_vector": "根の手番から見た局面特徴量 φ を作る" },
  "処理": [
    "φ0 は駒得（盤上と持ち駒の価値の差。根の手番側が正）",
    "φ1 は相手が王手されていれば 1、そうでなければ 0",
    "φ2 は相手の合法手数を 100 で割った値（暫定の正規化、#552）"
  ],
  "引数": {
    "after": "根の手を指した後の局面。手番は相手",
    "root": "根局面の手番"
  },
  "戻り値": { "phi": "根の手番から見た特徴量" },
  "補足": ["合法手の列挙と王手判定は Core の関数だけを使う"]
}
*/
[[nodiscard]] FeatureVector feature_vector(const Position& after, Color root);

/*
{
  "責務": { "gpi_value": "複数の policy の max により、特徴量 φ の価値を返す（Generalized Policy Improvement）" },
  "処理": [
    "policy ごとに ψ_i = M_i φ を作り、w と内積を取る",
    "内積の最大値を返す"
  ],
  "引数": {
    "config": "policy の集合と報酬の重み",
    "phi": "局面特徴量"
  },
  "戻り値": { "value": "policy 間の最大値。policy が空なら 0" }
}
*/
[[nodiscard]] double gpi_value(const SuccessorFeatureGpiConfig& config, const FeatureVector& phi);

/*
{
  "責務": { "SuccessorFeatureGpiEngine": "成功特徴量と GPI で候補手を評価し、価値が最大の合法手を指す Core 向けの Engine" },
  "処理": [
    "根が終端なら指さずに終える",
    "合法手を Core で列挙し、先頭を fallback として確保する",
    "候補を列挙順に評価し、中断・時間上限・node 上限を各候補の前に確かめる",
    "評価済みの候補のうち価値が最大の手を返す。同点は先に列挙された手"
  ],
  "フィールド": { "config_": "policy と報酬の重み", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": [
    "乱数を使わないため、同じ入力なら同じ結果になる。seed は持たない",
    "node_limit は評価する候補数の上限。途中で止めても評価済みの合法手を返す",
    "履歴は使わない（千日手の扱いは #552 の後続で決める）"
  ]
}
*/
class SuccessorFeatureGpiEngine final : public Engine {
  public:
    /*
    {
      "責務": { "SuccessorFeatureGpiEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "policy と報酬の重み。既定値は暫定 preset（#552）" }
    }
    */
    explicit SuccessorFeatureGpiEngine(SuccessorFeatureGpiConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_successor_features_gpi" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "GPI で候補手を評価し、価値が最大の合法手を返す" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "time_limit は時間上限、node_limit は評価する候補数の上限。depth_limit は使わない"
      },
      "戻り値": {
        "result": "best_move は合法手。nodes は評価した候補数。score_cp は 0。info は停止理由"
      },
      "副作用": { "状態": "なし。探索器の内部状態は残さない" },
      "補足": ["合法手が無い局面では best_move を既定値のままにする"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    SuccessorFeatureGpiConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::successor
