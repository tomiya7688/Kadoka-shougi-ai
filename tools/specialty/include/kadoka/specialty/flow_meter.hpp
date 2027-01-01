#pragma once

// {
//   責務: [流砂の番人の流れメーターFlowMeterV0を提供する（採用された着手の駒取り・王手・成りを、手番側の符号つきの減衰付き値として履歴から逐次更新する）],
//   依存: [kadoka_shogi_specialty（EpisodeState）]
// }

#include "kadoka/specialty/episode_state.hpp"

#include <cstdint>

namespace kadoka::specialty {

// {
//   責務: [FlowMeterParams: 流れメーターの係数を表す（自動調整の入口。リーグの結果から値を差し替えられるように係数を1か所にまとめる）],
//   フィールド: [alpha: 直前の流れを残す割合（[0,1]）#372] [capture_weight: 駒取りの寄与（0以上）#372] [check_weight: 王手の寄与（0以上）#372] [promotion_weight: 成りの寄与（0以上）#372],
//   副作用: [なし],
//   エラー: [validate で範囲外・NaN・Inf があれば invalid_argument]
// }
struct FlowMeterParams {
    // 直前の流れを残す割合（仮の値。根拠は未実測のため Issue #372 で調整する）
    double alpha{0.8};
    // 駒取りの寄与（仮の値。Issue #372 で調整する）
    double capture_weight{0.2};
    // 王手の寄与（仮の値。Issue #372 で調整する）
    double check_weight{0.15};
    // 成りの寄与（仮の値。Issue #372 で調整する）
    double promotion_weight{0.1};

    // {
    //   責務: [validate: 係数が有限で範囲内かを検査する],
    //   処理: [1: alpha が有限かつ [0,1] か確かめる] [2: 3つの寄与が有限かつ 0 以上か確かめる],
    //   引数: [なし],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [範囲外・NaN・Inf があれば invalid_argument]
    // }
    void validate() const;
};

// {
//   責務: [FlowMeterV0: 手番側の駒取り・王手・成りを減衰付きで積み上げた流れの値を対局中に保持する（盤面の評価値は使わない・未来の結果も使わない）],
//   処理: [1: 対局開始時に値を0にする] [2: 採用着手ごとに手番側の符号つきの寄与を計算する] [3: 直前の値を alpha で減衰させて寄与を加え [-1,1] に収める] [4: 寄与があった手数を記録する],
//   フィールド: [value: 流れの値（先手視点・[-1,1]・正は先手に流れがある）] [ply: 採用着手数] [event_count: 寄与のあった着手数] [last_event_ply: 直近に寄与があった手数（なければ0）],
//   副作用: [on_game_start と on_transition で内部状態を書き換える],
//   エラー: [係数が不正なら構築時に invalid_argument。移動先のマスが不正な場合は Position::at の例外に従う]
// }
class FlowMeterV0 final : public EpisodeState {
  public:
    // {
    //   責務: [FlowMeterV0: 係数を検査して流れメーターを作る],
    //   引数: [params: 係数（既定値は仮の値・Issue #372）],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [係数が範囲外なら invalid_argument]
    // }
    explicit FlowMeterV0(FlowMeterParams params = {});

    // 流れの値（先手視点・[-1,1]）
    double value = 0.0;
    // 採用着手数
    std::uint32_t ply = 0;
    // 寄与のあった着手数
    std::uint32_t event_count = 0;
    // 直近に寄与があった手数（なければ0）
    std::uint32_t last_event_ply = 0;

    // {
    //   責務: [on_game_start: 対局の開始局面で流れの値と計数を初期化する],
    //   引数: [start: 対局の開始局面（内容は使わない）],
    //   戻り値: [なし],
    //   副作用: [value・ply・event_count・last_event_ply を初期化する],
    //   エラー: [なし]
    // }
    void on_game_start(const shogi::Position& start) override;

    // {
    //   責務: [on_transition: 採用された着手を流れの値へ反映する],
    //   処理: [1: 移動先の駒の有無で駒取り・指し手の成りで成り・指した後の王手で王手を判定する] [2: 手番側の符号で寄与を合計する] [3: value を alpha で減衰させて寄与を加え [-1,1] に収める] [4: 寄与があれば計数を更新する] [5: ply を1つ進める],
    //   引数: [before: 指す前の局面（手番と駒取りの判定に使う）] [move: 採用された指し手] [after: 指した後の局面（王手の判定に使う）],
    //   戻り値: [なし],
    //   副作用: [value・ply・event_count・last_event_ply を書き換える],
    //   エラー: [移動先のマスが不正な場合は Position::at の例外に従う]
    // }
    void on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) override;

  private:
    // 流れメーターの係数（構築時に検査済み）
    FlowMeterParams params_{};
};

} // namespace kadoka::specialty
