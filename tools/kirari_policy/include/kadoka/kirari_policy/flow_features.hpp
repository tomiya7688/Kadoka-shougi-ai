#pragma once

#include "kadoka/kirari_policy/kirari_policy.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::shogi::kirari {

// 利きを数える升数（盤 81 升）。利きの増減を正規化する分母に使う
inline constexpr std::size_t kFlowSquareCount = 81;

// 1 遷移スロットの特徴量の成分数（自分の利きの増加・減少、相手の利きの増加・減少、存在）。#498
inline constexpr std::size_t kFlowSlotDim = 5;

/*
{
  "責務": { "ControlMap": "両色の 81 升の利きの有無を保持する" },
  "補足": [
    "色の添字は Color の値（黒=0, 白=1）。升の添字は (筋-1)*9+(段-1)（盤の添字と同じ）",
    "利きの有無は Core の is_square_attacked（攻撃判定）による。玉の安全などの評価は含まない",
    "利きの変化は盤の占有の変化とは別に、駒が動いた後に生じる攻撃関係の変化を表す（#498）"
  ]
}
*/
using ControlMap = std::array<std::array<bool, kFlowSquareCount>, 2>;

/*
{
  "責務": { "FlowSlot": "連続する 2 局面の間で、利きがどれだけ増減したかを手番基準で保持する" },
  "フィールド": {
    "present": "前後 2 局面が履歴にそろっていれば true。足りない組は欠損として false",
    "gained_self": "現局面の手番側の利きが新たに付いた升数",
    "lost_self": "現局面の手番側の利きが消えた升数",
    "gained_enemy": "相手側の利きが新たに付いた升数",
    "lost_enemy": "相手側の利きが消えた升数"
  },
  "補足": [
    "手番は履歴の末尾（探索対象の局面）の手番を基準にする。先後反転した同形の局面で同じ値になる",
    "欠損の組は各数値を 0 にする"
  ]
}
*/
struct FlowSlot {
    bool present{false};
    int gained_self{0};
    int lost_self{0};
    int gained_enemy{0};
    int lost_enemy{0};
};

/*
{
  "責務": { "control_map": "局面の両色について、81 升ごとに利きの有無を求める" },
  "処理": [
    "全ての升について、黒と白それぞれの利きを is_square_attacked で判定する",
    "判定結果を色と升の添字に並べる"
  ],
  "引数": { "position": "利きを求める局面" },
  "戻り値": { "map": "色・升の添字ごとの利きの有無" },
  "補足": ["局面は読むだけで変更しない。未来の局面は参照しない"]
}
*/
[[nodiscard]] ControlMap control_map(const Position& position);

/*
{
  "責務": { "control_flow_slots": "履歴の直近 H 組について、隣り合う局面の利きの増減を新しい順に求める" },
  "処理": [
    "履歴の末尾の手番を現局面の手番（自分）とする",
    "k 番目のスロットは履歴の末尾から k+1 個前の局面と k 個前の局面の組を比べる",
    "組が履歴に無い場合（履歴不足）は present を false にして増減を 0 にする",
    "各升について、前の局面で無く後の局面で有れば gained、逆なら lost として数える"
  ],
  "引数": {
    "history": "初期局面から現局面までの局面列。末尾が現局面。窓より前の局面と未来の局面は参照しない",
    "history_length": "使う組の数 H。0 以上 kMaxHistoryLength 以下"
  },
  "戻り値": { "slots": "長さ H のスロット列。先頭が最も新しい組" },
  "エラー": {
    "std::invalid_argument": "履歴が空、または H が kMaxHistoryLength を超える"
  },
  "補足": ["盤の占有の差分は使わず、利きの差分だけを数える（占有の変化は build_position_input が扱う）"]
}
*/
[[nodiscard]] std::vector<FlowSlot> control_flow_slots(std::span<const Position> history, std::uint32_t history_length);

/*
{
  "責務": { "flow_slot_values": "利きの増減のスロット列を、学習や入力に使う実数の列にする" },
  "処理": [
    "各スロットについて、増減の 4 つの数を 81 で割って 0 から 1 の範囲にする",
    "存在の成分を 1（存在）か 0（欠損）にする",
    "スロットの順序は control_flow_slots と同じ（新しい順）"
  ],
  "引数": { "slots": "control_flow_slots が返したスロット列" },
  "戻り値": { "values": "スロット数 × kFlowSlotDim の実数列" },
  "補足": ["正規化は線形。飽和させないため、81 は升数の上限であり、実測後に見直す（#469）"]
}
*/
[[nodiscard]] std::vector<double> flow_slot_values(const std::vector<FlowSlot>& slots);

} // namespace kadoka::shogi::kirari
