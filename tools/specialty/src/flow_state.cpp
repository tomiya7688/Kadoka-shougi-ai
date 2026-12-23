#include "kadoka/specialty/flow_state.hpp"

#include "kadoka/specialty/specialty_config.hpp"

#include <string>

namespace kadoka::specialty {
namespace {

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
//   責務: [on_game_start: 対局の開始局面で全フィールドを初期化する],
//   引数: [なし（開始局面の内容は使わない）],
//   戻り値: [なし],
//   副作用: [capture_streak・turning_ply・ply を 0 にする],
//   エラー: [なし]
// }
void FlowStateV0::on_game_start(const shogi::Position&) {
    capture_streak = 0;
    turning_ply = 0;
    ply = 0;
}

// {
//   責務: [digest: 状態の内容を表す64bitのダイジェストを返す（同じ履歴からは必ず同じ値になる）],
//   処理: [1: capture_streak・turning_ply・ply を固定の順序と区切りで文字列にする] [2: fnv1a64 でハッシュする],
//   引数: [なし],
//   戻り値: [digest: EpisodeStateDigest],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t FlowStateV0::digest() const {
    // 固定の順序と区切りにより、同じ状態は必ず同じ文字列になる
    const std::string text = "flow_v0;capture_streak=" + std::to_string(capture_streak) +
                             ";turning_ply=" + std::to_string(turning_ply) + ";ply=" + std::to_string(ply);
    return fnv1a64(text);
}

// {
//   責務: [on_transition: 採用された着手を連続駒取りと流れの切れた手数へ反映する],
//   処理: [1: 移動先の駒の有無で駒取りを判定する] [2: 駒取りなら手番の符号で連続を加算、符号が変わるなら1から数える] [3: 駒取りでなければ連続中だった時のみ turning_ply を記録し連続を0にする] [4: ply を1つ進める],
//   引数: [before: 指す前の局面（手番の判定に使う）] [move: 採用された指し手] [after: 指した後の局面（使わない）],
//   戻り値: [なし],
//   副作用: [capture_streak・turning_ply・ply を書き換える],
//   エラー: [移動先のマスが不正な場合は Position::at の例外に従う]
// }
void FlowStateV0::on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position&) {
    const int sign = side_sign(before.side_to_move());
    const bool capture = !before.at(move.to).empty();

    if (capture) {
        // 同じ符号が続く時だけ絶対値を増やし、符号が変わる時は1から数え直す
        const bool same_side = capture_streak != 0 && ((capture_streak > 0) == (sign > 0));
        capture_streak = same_side ? capture_streak + sign : sign;
    } else {
        // 連続が切れた時だけ、切れた手数を記録する
        if (capture_streak != 0)
            turning_ply = ply;
        capture_streak = 0;
    }
    ++ply;
}

} // namespace kadoka::specialty
