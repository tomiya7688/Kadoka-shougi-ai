#pragma once

// {
//   責務: [CMA-ESで求めた特徴重みを固定の評価関数にして、αβ探索で指すEngineを提供する],
//   依存: [kadoka_shogi_core（局面・合法手）] [kadoka_shogi_alpha_beta（αβ探索・評価関数の境界）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::pure_cma_es {

// Registry 上の識別子。Issue #486 の Registry ID として固定する。
inline constexpr std::string_view kPureCmaEsRegistryId = "pure_cma_es";

// 特徴量の個数（素材差・玉安全差）。CMA-ES の次元数と一致させる。
inline constexpr std::size_t kFeatureCount = 2;

// 探索の既定値（上限が指定されない場合に使う）。
inline constexpr unsigned kDefaultDepth = 3;
inline constexpr std::int64_t kDefaultNodeLimit = 1000000;

// 評価値の絶対値の上限。詰みの点数（alpha-beta の kMateScore）より小さく保つ。
inline constexpr int kEvaluationLimit = 500000;

// 特徴 schema の識別子（特徴の並び・意味を変えたら必ず変える）。Issue #486 の「特徴schema・設定version記録」。
inline constexpr std::string_view kFeatureSchemaId = "pure_cma_es.features.v1";

// 探索設定の version（上限の写し方・反復深化の方式を変えたら上げる）。Issue #486。
inline constexpr std::uint32_t kEngineConfigVersion = 2;

// 特徴名（kFeatureCount 個。feature_values の並びと一致させる）
inline constexpr std::array<std::string_view, kFeatureCount> kFeatureNames = {"material_diff", "king_safety_diff"};

/*
{
  "責務": { "reference_weights": "特徴重みの基準値（暫定preset #486）を返す" },
  "処理": ["素材差と玉安全差の重みを1にする（KingSafetyEvaluator と同じ向き）"],
  "戻り値": { "weights": "kFeatureCount 個の基準重み" },
  "補足": ["暫定の値。学習で置き換える。Issue #486 の「初期値は暫定preset」に従う"]
}
*/
[[nodiscard]] std::vector<double> reference_weights();

/*
{
  "責務": { "feature_values": "局面の特徴量を手番側の視点で返す" },
  "処理": [
    "素材差（MaterialEvaluator）を求める",
    "玉安全差（KingSafetyEvaluator から素材差を引いた値）を求める"
  ],
  "引数": { "position": "評価する局面（変更しない）" },
  "戻り値": { "features": "kFeatureCount 個の特徴量（手番側の視点）" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] std::array<double, kFeatureCount> feature_values(const shogi::Position& position);

/*
{
  "責務": { "LinearFeatureEvaluator": "特徴量と重みの内積を整数の評価値にする評価関数" },
  "処理": ["特徴量と重みの内積を求める", "四捨五入して整数にし、±kEvaluationLimit に収める"],
  "フィールド": { "weights_": "特徴重み（kFeatureCount 個、有限値）" },
  "補足": ["αβ探索の alpha_beta::Evaluator の派生。探索は評価関数の中身を知らない"]
}
*/
class LinearFeatureEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": { "LinearFeatureEvaluator": "重みを受け取って評価関数を作る" },
      "処理": ["重みの個数が kFeatureCount と一致するか確かめる", "各重みが有限か確かめる"],
      "引数": { "weights": "特徴重み" },
      "戻り値": { "evaluator": "作った評価関数" },
      "エラー": { "std::invalid_argument": "個数が違う、または重みが有限でない" }
    }
    */
    explicit LinearFeatureEvaluator(std::vector<double> weights);

    /*
    {
      "責務": { "evaluate": "局面を手番側の視点の整数評価値にする" },
      "処理": ["特徴量を求める", "重みとの内積を求め、整数にして上下限に収める"],
      "引数": { "position": "評価する局面（変更しない）" },
      "戻り値": { "score": "手番側の視点の評価値" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    // 特徴重み（有限値・kFeatureCount 個）
    std::vector<double> weights_{};
};

/*
{
  "責務": { "PureCmaEsEngine": "固定の特徴重みで評価し、反復深化αβ探索で手を選ぶ Engine" },
  "処理": [
    "上限（深さ・ノード・時間）を探索の設定に写す",
    "探索の前に合法手の先頭を fallback として確保する",
    "探索が最善手を返さなければ fallback を返す",
    "深さ1から順に反復深化し、完了した最後の深さの最善手を返す",
    "中断要求（request_cancel）を評価の前後で確認し、受けたら完了済みの深さの手を返す"
  ],
  "フィールド": {
    "evaluator_": "固定の特徴重みによる評価関数",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "学習は対局中に行わない（対局中は固定の重み）",
    "千日手・連続王手の扱いは Core の判定と αβ 探索に従う（追加の処理はしない）"
  ]
}
*/
class PureCmaEsEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "PureCmaEsEngine": "固定の特徴重みを受け取ってEngineを作る" },
      "処理": ["重みを評価関数に渡す（個数・有限性は評価関数が検証する）"],
      "引数": { "weights": "特徴重み（kFeatureCount 個）" },
      "戻り値": { "engine": "作ったEngine" },
      "エラー": { "std::invalid_argument": "重みの個数が違う、または有限でない" }
    }
    */
    explicit PureCmaEsEngine(std::vector<double> weights);

    /*
    {
      "責務": { "name": "Engine の表示名を返す" },
      "戻り値": { "name": "pure_cma_es" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "上限内で αβ 探索の最善手を返す" },
      "処理": [
        "合法手の先頭を fallback として確保する（合法手が無ければ空）",
        "depth_limit・node_limit・time_limit を探索の設定に写す（未指定は既定値・時間制限なし）",
        "深さ1から順にαβ探索を実行し、完了した最後の深さの最善手を採る（ノード・時間は合計で数える）",
        "中断要求・ノード・時間・深さのいずれかで止め、最善手が無ければ fallback を返す"
      ],
      "引数": {
        "position": "探索する局面（変更しない）",
        "limits": "深さ・ノード・時間の上限"
      },
      "戻り値": { "result": "最善手・評価値・ノード数（反復深化の合計）・完了した深さ・情報（pure_cma_es stop=停止理由）" },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "上限が0以下（αβ探索の検証に従う）" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "処理": ["中断旗を立てる（別スレッドから呼んでよい）"],
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は完了済みの深さの手で打ち切られる" },
      "エラー": { "なし": "" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "処理": ["中断旗を下ろす"],
      "副作用": { "cancel_": "false になる" },
      "エラー": { "なし": "" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "立っていれば true" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    // 固定の重みによる評価関数（探索中は変更しない）
    LinearFeatureEvaluator evaluator_;
    // 中断要求の旗（別スレッドから立てられる。探索の開始時には下ろさない）
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::pure_cma_es
