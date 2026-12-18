#pragma once

#include "kadoka/namida_golem/extensive_game.hpp"

#include <memory>

namespace kadoka::namida_golem {

// {
//   責務: [make_kuhn_n_rules: 札の階級を n 枚に増やした Kuhn poker（2人・1ベット）を作る],
//   引数: [ranks: 札の階級数（3 以上 9 以下）]
//   戻り値: [GameRules。名前は kuhn_poker_<ranks>。配札は異なる2枚の順列で一様。範囲外の引数は nullptr],
//   補足: [DCFR の割引指数を Kuhn / Leduc 以外のゲームでも検証するために追加した（#309）]
// }
std::unique_ptr<GameRules> make_kuhn_n_rules(int ranks);

// {
//   責務: [make_goofspiel_rules: 同時入札の Goofspiel（賞札の順は固定）を、P0 が先に入札し P1 は見ない逐次形で作る],
//   引数: [cards: 札の枚数（2 以上 6 以下）]
//   戻り値: [GameRules。名前は goofspiel_<cards>。賞札は n, n-1, ..., 1 の順。利得は得点差を総得点で割った値。範囲外は nullptr],
//   補足: [各ラウンド後に双方の入札が公開される。P1 の情報集合に P0 の未公開の入札は含めない]
// }
std::unique_ptr<GameRules> make_goofspiel_rules(int cards);

// {
//   責務: [make_liars_dice_rules: 各1個のサイコロを使う Liar's dice を作る],
//   引数: [faces: サイコロの目の数（2 以上 6 以下）]
//   戻り値: [GameRules。名前は liars_dice_<faces>。入札は (個数 1〜2, 目) の昇順で、直前の入札より大きいものだけ。勝者 +1、敗者 -1。範囲外は nullptr],
//   補足: [目の一致だけを数え、ワイルドは無い。P0 が先に入札する]
// }
std::unique_ptr<GameRules> make_liars_dice_rules(int faces);

} // namespace kadoka::namida_golem
