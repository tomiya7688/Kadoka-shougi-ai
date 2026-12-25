#pragma once

// {
//   責務: [流砂の番人の対局状態FlowStateV0を提供する（手番側の連続した駒取りと、流れが切れた手数を記録する）],
//   依存: [kadoka_shogi_specialty（EpisodeState）]
// }

#include "kadoka/specialty/episode_state.hpp"

#include <cstdint>

namespace kadoka::specialty {

// {
//   責務: [FlowStateV0: 手番側の連続した駒取りを符号付きで数え、流れが切れた手数を記録する（O(1)・盤面の走査はしない）],
//   処理: [1: 採用された着手が駒取りかを、移動先の駒の有無で判定する]
//         [2: 駒取りなら手番側の符号（先手+1・後手-1）で連続回数を加算する。符号が変わる時は1から数え直す]
//         [3: 駒取りでなければ直前が連続中だった時だけ turning_ply を記録し、連続を0に戻す]
//         [4: 手数 ply を1つ進める],
//   フィールド: [capture_streak: 手番側の連続駒取り回数（先手は正・後手は負・0は連続なし）]
//              [turning_ply: 直近に流れが切れた手数（切れていなければ0）]
//              [ply: 対局開始からの採用着手数],
//   副作用: [on_game_start と on_transition で内部状態を書き換える],
//   エラー: [移動先のマスが不正な場合は Position::at の例外に従う]
// }
class FlowStateV0 final : public EpisodeState {
  public:
    // 手番側の連続駒取り回数（符号付き）
    int capture_streak = 0;
    // 直近に流れが切れた手数（切れていなければ0）
    std::uint32_t turning_ply = 0;
    // 対局開始からの採用着手数
    std::uint32_t ply = 0;

    // {
    //   責務: [on_game_start: 対局の開始局面で全フィールドを初期化する],
    //   引数: [start: 対局の開始局面（内容は使わない）],
    //   戻り値: [なし],
    //   副作用: [capture_streak・turning_ply・ply を 0 にする],
    //   エラー: [なし]
    // }
    void on_game_start(const shogi::Position& start) override;

    // {
    //   責務: [on_transition: 採用された着手を連続駒取りと流れの切れた手数へ反映する],
    //   処理: [1: 移動先に駒があれば駒取りとして手番側の符号で連続回数を更新する] [2: 駒取りでなければ連続を切り turning_ply を記録する] [3: ply を1つ進める],
    //   引数: [before: 指す前の局面（手番の判定に使う）] [move: 採用された指し手] [after: 指した後の局面（使わない）],
    //   戻り値: [なし],
    //   副作用: [capture_streak・turning_ply・ply を書き換える],
    //   エラー: [移動先のマスが不正な場合は Position::at の例外に従う]
    // }
    void on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) override;

    // {
    //   責務: [digest: 状態の内容を表す64bitのダイジェストを返す（同じ履歴からは必ず同じ値になる）],
    //   処理: [1: capture_streak・turning_ply・ply を固定の順序と区切りの文字列にする] [2: fnv1a64 でハッシュする],
    //   引数: [なし],
    //   戻り値: [digest: EpisodeStateDigest（DecisionKey の一部）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::uint64_t digest() const;
};

} // namespace kadoka::specialty
