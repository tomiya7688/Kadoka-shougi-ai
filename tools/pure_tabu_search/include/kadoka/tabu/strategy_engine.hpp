#pragma once

// {
//   責務: [戦略表現のTabu SearchをCoreのEngineとして動かすadapterを提供する（Registry・公式リーグへは未接続 #485）],
//   依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta（固定の評価関数）]
// }

#include "kadoka/engine.hpp"
#include "kadoka/tabu/pure_tabu_engine.hpp"
#include "kadoka/tabu/strategy_search.hpp"

#include <cstdint>
#include <string>

namespace kadoka::tabu {

/*
{
  "責務": { "PureTabuStrategyOptions": "戦略探索Engineの設定を保持する" },
  "フィールド": {
    "search": "戦略探索の設定",
    "default_node_limit": "node_limit が無い時のノード上限（暫定値 #542）"
  }
}
*/
struct PureTabuStrategyOptions {
    StrategyConfig search{};
    std::uint64_t default_node_limit = 20000; // 暫定値 #542
};

/*
{
  "責務": { "PureTabuStrategyEngine": "根の手と相手の各応手への返し手（3手の戦略）を解として根の手を選ぶ" },
  "フィールド": { "options_": "探索の設定", "last_": "直近の探索の指標" },
  "補足": [
    "深さは3に固定する。depth_limit が1か2の時は対照（根手tabu）の固定深さ探索へ委譲する",
    "千日手・連続王手は履歴つき探索で Core の adjudicate_repetition により判定する"
  ]
}
*/
class PureTabuStrategyEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [PureTabuStrategyEngine: 設定を保持する探索器を作る],
    //   引数: [options: 設定],
    //   戻り値: [探索器],
    //   エラー: [answer_neighborhood か default_node_limit が0ならinvalid_argument]
    // }
    explicit PureTabuStrategyEngine(PureTabuStrategyOptions options = {});

    // {
    //   責務: [name: 表示名を返す],
    //   戻り値: [name: "pure_tabu_strategy"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 履歴を現在の局面だけにして探索する],
    //   引数: [position: 局面] [limits: 探索の制限],
    //   戻り値: [合法手（無ければ空）と指標],
    //   処理: [1: 1局面の履歴で履歴つき探索を呼ぶ]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [search: 対局履歴を使って千日手・連続王手を評価しながら根の手を選ぶ],
    //   引数: [request: 局面・制限・履歴],
    //   戻り値: [合法手と保証値・ノード数・深さ・停止理由],
    //   処理: [1: 履歴を検証する] [2: 戦略探索を実行する] [3: 未評価なら合法fallbackを返す],
    //   副作用: [last_ を更新する],
    //   エラー: [履歴が空か末尾が局面と違えばinvalid_argument]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    // {
    //   責務: [history_aware: 履歴を使うことを返す],
    //   戻り値: [true]
    // }
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    // {
    //   責務: [last_metrics: 直近の探索の指標を返す（比較の集計用）],
    //   戻り値: [指標]
    // }
    [[nodiscard]] const StrategyResult& last_metrics() const noexcept {
        return last_;
    }

  private:
    PureTabuStrategyOptions options_;
    StrategyResult last_{};
};

} // namespace kadoka::tabu
