#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/pure_knn/knn_predictor.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::pure_knn {

// 近傍予測の型は kadoka::pure_knn の純粋部品を使う
using kadoka::pure_knn::KnnConfig;
using kadoka::pure_knn::KnnPrediction;
using kadoka::pure_knn::KnnPredictor;
using kadoka::pure_knn::KnnSample;

/*
{
  "責務": { "KnnFeatureFunction": "局面から固定特徴ベクトルを作る関数の型。索引の特徴と同じ schema で作る必要がある" },
  "引数": { "position": "特徴を作る局面" },
  "戻り値": { "features": "固定特徴ベクトル。索引の次元と一致すること" },
  "補足": ["特徴 schema は未確定のため、本体は注入の口だけを持つ（未実装（依存: #268、#473））"]
}
*/
using KnnFeatureFunction = std::function<std::vector<double>(const Position&)>;

/*
{
  "責務": { "KnnEngineConfig": "Core adapter の設定（近傍予測の設定と、静的評価の換算除数）を保持する" },
  "フィールド": {
    "knn": "近傍予測の設定（k と安定化項）。既定は KnnConfig の既定値",
    "score_scale_cp": "静的評価（cp）を [-1,1] へ写す除数。1 以上。既定 1000（仮の値（#480）。本文に根拠の値が無い）"
  },
  "補足": ["探索は決定的（乱数を使わない）ため seed は持たない"]
}
*/
struct KnnEngineConfig {
    KnnConfig knn{};
    std::int32_t score_scale_cp{1000};
};

/*
{
  "責務": { "KnnEngine": "合法後継ごとに近傍予測を行い、根視点の予測報酬が最大の手を選ぶ名前なし AI の Engine" },
  "処理": [
    "索引が無い、または除外後に空の局面は、固定の静的評価（MaterialEvaluator）へ fallback する",
    "終局と千日手は Core の判定を優先し、特徴による予測より先に報酬を決める",
    "中断旗と時間上限を各後継の評価前に確かめ、開始時点の静的最善手を合法な fallback として保持する",
    "評価済みの後継は予測値、未評価の後継は静的評価で比べ、最大の手を返す。同点は合法手の先頭"
  ],
  "補足": [
    "索引の予測値は、予測に渡した局面の手番視点で解釈する。根視点へは手番が根と違う時に符号を反転する（符号反転は単体試験で確認する）",
    "索引（訓練データ）の作成と特徴 schema は未実装（依存: #268、#473）。索引が無い場合は静的評価のみで動く"
  ]
}
*/
class KnnEngine final : public Engine {
  public:
    /*
    {
      "責務": { "KnnEngine": "索引・特徴関数・設定を受けて Engine を作る" },
      "引数": {
        "index": "訓練データで構築した予測器。nullptr なら静的評価のみで動く",
        "feature": "局面から特徴を作る関数。index が非 nullptr の時は必須",
        "config": "近傍予測と換算の設定"
      },
      "エラー": { "std::invalid_argument": "score_scale_cp が 1 未満、または index があるのに feature が空" }
    }
    */
    KnnEngine(std::shared_ptr<const KnnPredictor> index, KnnFeatureFunction feature, KnnEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_knn" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "千日手判定に履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。千日手判定に実対局の履歴を使う" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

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
    std::shared_ptr<const KnnPredictor> index_;
    KnnFeatureFunction feature_;
    KnnEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::pure_knn
