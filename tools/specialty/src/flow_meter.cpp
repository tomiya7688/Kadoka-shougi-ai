#include "kadoka/specialty/flow_meter.hpp"

#include "kadoka/attack.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::specialty {
namespace {

// {
//   責務: [require_finite_nonnegative: 値が有限かつ 0 以上か確かめる],
//   処理: [1: 値が有限でなければ invalid_argument にする] [2: 負なら invalid_argument にする],
//   引数: [value: 検査する値] [name: エラー文に使う項目名],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [NaN・Inf・負の値があれば invalid_argument]
// }
void require_finite_nonnegative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and non-negative");
}

// {
//   責務: [side_sign: 手番の色を符号にする（先手は +1、後手は -1）],
//   処理: [1: 手番の色が先手なら +1 を返す] [2: それ以外は -1 を返す],
//   引数: [color: 手番の色],
//   戻り値: [sign: +1 または -1],
//   副作用: [なし],
//   エラー: [なし]
// }
int side_sign(const shogi::Color color) {
    return color == shogi::Color::Black ? 1 : -1;
}

} // namespace

// {
//   責務: [validate: 係数が有限で範囲内かを検査する],
//   処理: [1: alpha が有限かつ [0,1] か確かめる] [2: 3つの寄与が有限かつ 0 以上か確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外・NaN・Inf があれば invalid_argument]
// }
void FlowMeterParams::validate() const {
    if (!std::isfinite(alpha) || alpha < 0.0 || alpha > 1.0)
        throw std::invalid_argument("alpha must be finite and within [0,1]");
    require_finite_nonnegative(capture_weight, "capture_weight");
    require_finite_nonnegative(check_weight, "check_weight");
    require_finite_nonnegative(promotion_weight, "promotion_weight");
}

// {
//   責務: [FlowMeterV0: 係数を検査して流れメーターを作る],
//   処理: [1: 係数を検査する] [2: 係数を保持する],
//   引数: [params: 係数（既定値は仮の値・Issue #372）],
//   戻り値: [なし],
//   副作用: [params_ を設定する],
//   エラー: [係数が範囲外なら invalid_argument]
// }
FlowMeterV0::FlowMeterV0(FlowMeterParams params) : params_(params) {
    params_.validate();
}

// {
//   責務: [on_game_start: 対局の開始局面で流れの値と計数を初期化する],
//   引数: [なし（開始局面の内容は使わない）],
//   戻り値: [なし],
//   副作用: [value・ply・event_count・last_event_ply を初期化する],
//   エラー: [なし]
// }
void FlowMeterV0::on_game_start(const shogi::Position&) {
    value = 0.0;
    ply = 0;
    event_count = 0;
    last_event_ply = 0;
}

// {
//   責務: [on_transition: 採用された着手を流れの値へ反映する],
//   処理: [1: 移動先の駒の有無で駒取りを判定する] [2: 指し手の成りを判定する] [3: 指した後に相手の玉が王手を受けているかを判定する] [4: 手番側の符号で寄与を合計する] [5: value を alpha で減衰させて寄与を加え [-1,1] に収める] [6: 寄与があれば計数を更新する] [7: ply を1つ進める],
//   引数: [before: 指す前の局面（手番と駒取りの判定に使う）] [move: 採用された指し手] [after: 指した後の局面（王手の判定に使う）],
//   戻り値: [なし],
//   副作用: [value・ply・event_count・last_event_ply を書き換える],
//   エラー: [移動先のマスが不正な場合は Position::at の例外に従う]
// }
void FlowMeterV0::on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) {
    const shogi::Color mover = before.side_to_move();
    const shogi::Color opponent = mover == shogi::Color::Black ? shogi::Color::White : shogi::Color::Black;
    const bool capture = !before.at(move.to).empty();
    const bool check = shogi::is_in_check(after, opponent);

    // 手番側の寄与の合計（駒取り・王手・成りの重み付き和）
    double contribution = 0.0;
    if (capture)
        contribution += params_.capture_weight;
    if (check)
        contribution += params_.check_weight;
    if (move.promote)
        contribution += params_.promotion_weight;

    // 直前の流れを減衰させ、手番側の符号で寄与を加える（先手視点）
    value = std::clamp(params_.alpha * value + side_sign(mover) * contribution, -1.0, 1.0);

    if (contribution > 0.0) {
        ++event_count;
        last_event_ply = ply;
    }
    ++ply;
}

} // namespace kadoka::specialty
