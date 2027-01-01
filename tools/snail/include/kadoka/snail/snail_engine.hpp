#pragma once

/*
{
  "責務": "ゆっくりこっくりカタツムリの根手探索を Core の Engine として動かす。Registry 登録用の個体情報と Pure/Reference の variant を提供する",
  "依存": ["kadoka_shogi_core（合法手・千日手・終局）", "kadoka_shogi_alpha_beta（評価関数と詰み点）", "kadoka_shogi_best_manifest（競技個体）", "kadoka_shogi_snail（目的関数）"],
  "補足": ["Issue #344。相手データ（#16 #323）は未接続のため既定は NeutralKnowledgeModel"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/snail/snail_objective.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace kadoka::snail {

/*
{
  "責務": "Snail の探索設定を保持する",
  "フィールド": {
    "objective": "目的関数の調整値（既定値。#344 で実測して決める）",
    "variant": "公式AIの variant（有効な項を絞る）",
    "minimax_depth": "根手の評価に使う固定深さ（既定値。#344 で実測して決める）",
    "default_node_limit": "node_limit が無い時のノード上限（既定値。#344 で実測して決める）",
    "knowledge": "相手の知識モデル。空なら NeutralKnowledgeModel",
    "cancel": "取り消しフラグ。空なら取り消しなし。立つと探索を打ち切り、完了した評価だけで選ぶ（stop=cancel）"
  },
  "補足": ["有効な項は objective.terms と variant の積集合で決まる", "cancel が指す先は探索の呼び出し中に寿命が尽きないこと"]
}
*/
struct SnailEngineOptions {
    SnailOptions objective{};
    SnailVariant variant = SnailVariant::Full;
    int minimax_depth = 2;                   /* 既定値（#344 で実測して決める） */
    std::int64_t default_node_limit = 20000; /* 既定値（#344 で実測して決める） */
    std::shared_ptr<const OpponentKnowledgeModel> knowledge{};
    const std::atomic<bool>* cancel = nullptr;
};

/*
{
  "責務": "variant に対応する Registry ID を返す",
  "引数": { "variant": "公式AIの variant" },
  "戻り値": { "id": "Registry ID（Full は snail_long_game_v1、他は pure_*_v1）" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string_view snail_registry_id(SnailVariant variant);

/*
{
  "責務": "ゆっくりこっくりカタツムリの根手探索を Engine として提供する",
  "処理": [
    "合法手を生成し、無ければ詰みの評価を返す",
    "各根手を固定深さの minimax（material 評価）で評価し、時間・ノード上限に達したら打ち切る",
    "完了した評価から Pwin・AdvantageFloor・LongGameValue の順に選ぶ（select_snail_move）",
    "評価が1つも終わらなければ最初の合法手を返す（合法 fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": ["手番側の視点の評価値を返す。相手の協力を前提にしない"]
}
*/
class SnailEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /*
    {
      "責務": "探索の設定を保持して探索器を作る",
      "引数": { "options": "探索の設定" },
      "戻り値": { "engine": "作った探索器" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "目的関数の設定が範囲外、minimax_depth が1未満、default_node_limit が1未満" }
    }
    */
    explicit SnailEngine(SnailEngineOptions options = {});

    /*
    {
      "責務": "Engine の表示名（Registry ID）を返す",
      "戻り値": { "name": "variant に対応する Registry ID" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": "履歴なしで根手を選ぶ。履歴は局面1つとして扱う",
      "引数": { "position": "探索する局面（変更しない）", "limits": "探索の制限" },
      "戻り値": { "result": "合法手・評価値・ノード数・深さ・説明" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": "履歴つきで根手を選ぶ。千日手の判定と進展の判定に履歴を使う",
      "引数": { "request": "局面・制限・履歴（履歴が空なら局面1つとして扱う）" },
      "戻り値": { "result": "合法手・評価値・ノード数・深さ・説明" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /*
    {
      "責務": "履歴を使うことを示す",
      "戻り値": { "aware": "true" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] bool history_aware() const override;

  private:
    SnailEngineOptions options_;
    SnailOptions objective_;
};

/*
{
  "責務": "Registry に登録する Snail の競技個体を作る",
  "処理": [
    "family と model_id に variant の Registry ID を入れ、種別 classical・層 raw にする",
    "目的関数の調整値と探索設定を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "variant": "公式AIの variant" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] best::Participant make_snail_participant(SnailVariant variant = SnailVariant::Full);

} /* namespace kadoka::snail */
