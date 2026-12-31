#pragma once

// {
//   責務: [局面と履歴から、逃走graph・箱への圧力・守備駒の固定・攻撃資源・箱を出る判断の項・履歴依存の箱状態を求める],
//   依存: [kadoka_shogi_core（局面・合法手・攻撃判定）] [box_features] [escape_graph] [decision_terms],
//   補足: [重みと定義はすべて仮の値 #340]
// }

#include "kadoka/akizawa/box_features.hpp"
#include "kadoka/akizawa/decision_terms.hpp"
#include "kadoka/akizawa/escape_graph.hpp"

#include <span>

namespace kadoka::akizawa {

// {
//   責務: [with_side_to_move: 盤面と持ち駒を保ち、手番だけを指定の色にした局面を作る],
//   引数: [position: 元の局面] [color: 手番にする色],
//   戻り値: [手番を置き換えた局面],
//   副作用: [なし],
//   補足: [相手番の局面で自分の合法手を数えるために使う]
// }
[[nodiscard]] shogi::Position with_side_to_move(const shogi::Position& position, shogi::Color color);

// {
//   責務: [legal_moves_for: 手番に関係なく指定の色の合法手（玉を取る手を除く）を求める],
//   引数: [position: 局面] [color: 対象の色],
//   戻り値: [指した後に自玉が王手でない手],
//   補足: [相手の玉が王手の局面で手番を置き換えると玉を取る手が出て Core が例外にするため、疑似合法手から除く。打ち歩詰めは区別しない #340]
// }
[[nodiscard]] std::vector<shogi::Move> legal_moves_for(const shogi::Position& position, shogi::Color color);

// {
//   責務: [features_for: 手番に関係なく指定の色の箱の特徴量を求める],
//   引数: [position: 局面] [color: 対象の色],
//   戻り値: [対象の色の視点の特徴量]
// }
[[nodiscard]] BoxFeatures features_for(const shogi::Position& position, shogi::Color color);

// {
//   責務: [build_escape_graph: 指定の色の玉の逃走graph（81升、8近傍の辺）を局面から作る],
//   処理: [1: 相手の利きが無く自駒の無い升を Safe] [2: 利きが無く、合法手でどける自駒の升を Blocked] [3: 他を Closed],
//   引数: [position: 局面] [color: 玉の色],
//   戻り値: [graph。玉が無い時は空],
//   副作用: [なし],
//   補足: [玉を盤に残したまま利きを調べるため、飛び駒の王手の背後の升は Safe になる近似 #340]
// }
[[nodiscard]] EscapeGraph build_escape_graph(const shogi::Position& position, shogi::Color color);

// {
//   責務: [dead_end_probability: 玉の隣の安全升のうち、その先に新しい安全升が無い割合を返す（仮の定義 #340）],
//   引数: [graph: 逃走graph],
//   戻り値: [0..1。隣に安全升が無ければ 1]
// }
[[nodiscard]] double dead_end_probability(const EscapeGraph& graph) noexcept;

// {
//   責務: [BoxPressure: 箱へ集中する攻撃の方向・量と詰みの危険を保持する],
//   フィールド: [front/side/back: 玉の8近傍を利かせる相手の手の方向別の数（玉の前・横・後ろ）] [attacker_count: 近傍へ動ける相手の盤上の駒の数]
//   [sacrifice_potential: 守備駒を取れる相手の手と相手の持ち駒の数] [escape_bottleneck: 逃走の最も狭い層の幅]
//   [defender_overload: 利きを受けている升の数が守備駒の数を超える分] [mating_net_risk: 詰み網の危険の目安 0..100（確率ではない）]
// }
struct BoxPressure {
    int front{0};
    int side{0};
    int back{0};
    int attacker_count{0};
    int sacrifice_potential{0};
    int escape_bottleneck{0};
    int defender_overload{0};
    int mating_net_risk{0};
};

// {
//   責務: [analyze_box_pressure: 指定の色の箱への圧力を推定する],
//   引数: [position: 局面] [color: 守る側の色],
//   戻り値: [圧力。玉が無ければ全て0]
// }
[[nodiscard]] BoxPressure analyze_box_pressure(const shogi::Position& position, shogi::Color color);

// {
//   責務: [defender_lock_terms: 玉の隣の金銀が守備しながら動けるかから DefenderLockCost の4項を求める],
//   処理: [1: 前へ動く合法手が無い数を lost_attack_options] [2: 合法手が1以下の数を lost_redeployment]
//   [3: 玉の隣の自駒が3枚以上の超過分を congestion] [4: 玉の隣で金銀が塞ぐ利きの無い升を future_escape_obstruction],
//   引数: [position: 局面] [color: 守る側の色],
//   戻り値: [4つの項]
// }
[[nodiscard]] DefenderLockTerms defender_lock_terms(const shogi::Position& position, shogi::Color color);

// {
//   責務: [AttackProfile: 少ない囲い手数で攻撃側へ残した資源を保持する],
//   フィールド: [active_silvers: 自陣の奥2段より前の銀] [rook_ready: 飛・竜の合法手が3以上、または持ち飛車] [bishop_ready: 角・馬の合法手が3以上、または持ち角]
//   [initiative: 敵陣側3段へ届く合法手の数（上限6）] [tempo: 序盤（40手未満）で玉が箱にある場合の先行分]
// }
struct AttackProfile {
    int active_silvers{0};
    bool rook_ready{false};
    bool bishop_ready{false};
    int initiative{0};
    int tempo{0};
};

// {
//   責務: [attack_profile: 指定の色の攻撃資源を数える],
//   引数: [position: 局面] [color: 対象の色],
//   戻り値: [攻撃資源]
// }
[[nodiscard]] AttackProfile attack_profile(const shogi::Position& position, shogi::Color color);

// {
//   責務: [attack_compatibility: 攻撃資源を BoxUtility へ足す点にする],
//   引数: [profile: 攻撃資源],
//   戻り値: [0 以上 80 以下の点（仮の値 #340）]
// }
[[nodiscard]] int attack_compatibility(const AttackProfile& profile) noexcept;

// {
//   責務: [unbox_terms: 手番側の指し手の前後を比べて UnboxValue の6項を求める],
//   処理: [1: 指す前後の自分の特徴量・圧力を求める] [2: 改善を正の項、悪化と1手分を損失の項にする],
//   引数: [position: 指す前の局面] [move: 手番側の合法手],
//   戻り値: [6つの項]
// }
[[nodiscard]] UnboxTerms unbox_terms(const shogi::Position& position, const shogi::Move& move);

// {
//   責務: [BoxPhase: 履歴が要る箱の状態を表す],
//   フィールド: [Current: 1局面の状態のまま] [Unboxing: 箱を出て箱の位置の隣にいる] [Escaped: 箱から2升以上離れた]
//   [Reboxing: 一度出て箱の位置へ戻った] [Descendant: 守備駒2枚の箱を作った後、位置は箱のまま守備が崩れた]
// }
enum class BoxPhase : std::uint8_t { Current, Unboxing, Escaped, Reboxing, Descendant };

// {
//   責務: [box_phase_name: BoxPhase を表示名にする],
//   引数: [phase: 状態],
//   戻り値: [英小文字の名前]
// }
[[nodiscard]] const char* box_phase_name(BoxPhase phase) noexcept;

// {
//   責務: [classify_box_phase: 対局の局面列から指定の色の履歴依存の箱状態を決める],
//   引数: [history: 古い順の局面列（末尾が現在）] [color: 対象の色],
//   戻り値: [状態。履歴が空なら Current]
// }
[[nodiscard]] BoxPhase classify_box_phase(std::span<const shogi::Position> history, shogi::Color color);

} // namespace kadoka::akizawa
