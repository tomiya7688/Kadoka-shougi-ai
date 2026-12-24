#pragma once

// {
//   責務: [対局（エピソード）ごとの状態の共通I/Fを提供する。状態は採用された着手に対してだけ更新する],
//   依存: [kadoka_shogi_core（Position・Move）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

namespace kadoka::specialty {

// {
//   責務: [EpisodeState: 対局中に保持する状態の共通境界。Phase Aでは仮想のみ],
//   処理: [1: 対局開始時に初期化する] [2: 採用された着手の後にだけ遷移を反映する],
//   補足: [候補の仮想評価では呼ばない。状態を破壊しないことが呼び出し側の責任]
// }
class EpisodeState {
  public:
    // {
    //   責務: [~EpisodeState: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~EpisodeState() = default;

    // {
    //   責務: [on_game_start: 対局の開始局面で状態を初期化する],
    //   引数: [start: 対局の開始局面],
    //   戻り値: [なし],
    //   副作用: [内部状態を書き換える],
    //   エラー: [派生クラスの定義に従う]
    // }
    virtual void on_game_start(const shogi::Position& start) = 0;

    // {
    //   責務: [on_transition: 採用された着手を状態へ反映する],
    //   引数: [before: 指す前の局面] [move: 採用された指し手] [after: 指した後の局面],
    //   戻り値: [なし],
    //   副作用: [内部状態を書き換える],
    //   エラー: [派生クラスの定義に従う]
    // }
    virtual void on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) = 0;
};

} // namespace kadoka::specialty
