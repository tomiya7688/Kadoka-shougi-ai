#pragma once

/*
{
  "責務": "学習済み Naive Bayes を Core の Engine として動かす adapter を提供する（Issue #481）",
  "依存": ["kadoka_shogi_core", "kadoka_shogi_pure_naive_bayes"],
  "補足": [
    "離散化特徴の定義は仕様不足のため本ファイルでは決めず、呼び出し側が FeatureExtractor として注入する（Issue #481）",
    "未実装（依存: #317, #517）: Registry 登録とリーグ登録。未実装（依存: #428, #547）: 学習パイプライン。未実装（依存: #473）: baseline 比較（Issue #481）"
  ]
}
*/

#include "kadoka/engine.hpp"
#include "kadoka/naive_bayes/naive_bayes.hpp"
#include "kadoka/position.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::naive_bayes {

/*
{
  "責務": { "FeatureExtractor": "局面から離散化特徴を作る関数の型" },
  "引数": { "position": "特徴を作る局面。手番は学習時と同じ視点（その局面の手番側）で扱う" },
  "戻り値": { "features": "特徴ごとの bin 値。モデルの schema と同じ個数であること" },
  "補足": ["離散化の閾値とbin定義は仕様不足（Issue #481）。ここでは決めない"]
}
*/
using FeatureExtractor = std::function<std::vector<std::uint32_t>(const Position&)>;

/*
{
  "責務": { "NaiveBayesEngineConfig": "Naive Bayes 個体の予算の設定を保持する" },
  "フィールド": {
    "score_scale_cp": "評価値 [-1,1] を cp へ写す倍率。仮の値（#481）、本文に根拠が無い"
  },
  "補足": ["node_limit が無いときは合法手の数を上限にする。全手を評価するため決定的に終わる"]
}
*/
struct NaiveBayesEngineConfig {
    std::int32_t score_scale_cp{1000}; // 仮の値（#481）: 根拠が本文に無い
};

/*
{
  "責務": { "NaiveBayesEngine": "各合法手の後継局面を Naive Bayes で評価し、評価値が最大の手を返す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、先頭を fallback として最初に確保する",
    "合法手を順に後継局面へ進め、終局・千日手は Core の判定で値を決め、それ以外は特徴を作って事後確率から値を得る",
    "後継の値は手番が相手のため符号を反転して根視点にする",
    "中断旗・時間上限・node 上限を各評価の前に確かめ、評価済みの手のうち最大の手を返す"
  ],
  "フィールド": {
    "model_": "学習済みモデル（探索中は変更しない）",
    "extract_": "局面から特徴を作る関数",
    "config_": "予算の設定",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "合法手と終局は Core の判定だけを使い、独自の合法手生成をしない",
    "同じ局面・モデル・予算なら同じ結果になる（乱数を使わない）",
    "評価値の符号は根視点。手番視点のモデル出力を反転して使う"
  ]
}
*/
class NaiveBayesEngine final : public Engine {
  public:
    /*
    {
      "責務": { "NaiveBayesEngine": "学習済みモデルと特徴関数を受けて Engine を作る" },
      "引数": {
        "model": "学習済みモデル。学習時の特徴 schema と extract の出力が一致すること",
        "extract": "局面から特徴を作る関数。空であってはならない",
        "config": "予算の設定"
      },
      "エラー": { "std::invalid_argument": "extract が空" }
    }
    */
    NaiveBayesEngine(pure_naive_bayes::NaiveBayesModel model, FeatureExtractor extract,
                     NaiveBayesEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_naive_bayes" }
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
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理し、後継の千日手判定へ実対局の履歴を渡す" },
      "処理": ["履歴が空、または末尾が探索対象と一致しなければ例外を投げ、そうでなければ探索本体へ渡す"],
      "引数": { "request": "局面・上限・履歴をまとめた要求" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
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
    /*
    {
      "責務": { "search_with_history": "履歴を受け取る探索本体。両方の search から呼ばれる" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限",
        "history": "局面履歴。末尾は position と一致する"
      },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history);

    pure_naive_bayes::NaiveBayesModel model_;
    FeatureExtractor extract_;
    NaiveBayesEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::naive_bayes
