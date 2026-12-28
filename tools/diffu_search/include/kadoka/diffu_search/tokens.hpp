#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::diffu_search {

// 語彙の並び。全ての位置が1つの埋め込み表を共有し、位置ごとに使える範囲だけを softmax する（Issue #444）。
inline constexpr int kPad = 0;
inline constexpr int kMask = 1;
inline constexpr int kEnd = 2;
inline constexpr int kSquareBase = 3; // 空 + 14駒種 x 2色
inline constexpr int kSquareCount = 29;
inline constexpr int kHandBase = kSquareBase + kSquareCount; // 持駒の枚数 0..18
inline constexpr int kHandCount = 19;
inline constexpr int kSideBase = kHandBase + kHandCount; // 先手・後手
inline constexpr int kFromBase = kSideBase + 2;          // 81升 + 打ち駒7種
inline constexpr int kFromCount = 88;
inline constexpr int kToBase = kFromBase + kFromCount;
inline constexpr int kPromoteBase = kToBase + 81;
inline constexpr int kValueBase = kPromoteBase + 2;    // 負け・引分・勝ち
inline constexpr int kRepetitionBase = kValueBase + 3; // 同一局面の出現回数 1..4
inline constexpr int kVocabSize = kRepetitionBase + 4;

inline constexpr std::size_t kStateTokens = 96; // 81升 + 持駒14 + 手番
inline constexpr std::size_t kActionTokens = 3; // from, to, promote

// 位置の種類ID。升0..80、持駒81..94、手番95、以降は着手・価値・反復回数。
inline constexpr int kSlotSide = 95;
inline constexpr int kSlotFrom = 96;
inline constexpr int kSlotTo = 97;
inline constexpr int kSlotPromote = 98;
inline constexpr int kSlotValue = 99;
inline constexpr int kSlotRepetition = 100;
inline constexpr int kSlotKinds = 101;

inline constexpr int kMaxHorizon = 16;
inline constexpr int kMaxHistory = 8;
inline constexpr int kPlyKinds = kMaxHorizon + kMaxHistory;

/*
{ "責務": { "Layout": "拡散で復元する未来系列の構成。s-aaa（着手のみ）、s-asa（状態と着手）、s-asv（価値を含む）" } }
*/
enum class Layout { action_only, state_action, state_action_value };

/*
{ "責務": { "Slot": "系列の1位置の意味を表す" },
  "フィールド": { "kind": "位置の種類ID", "ply": "何手先か（履歴は kMaxHorizon 以降）" } }
*/
struct Slot {
    int kind{0};
    int ply{0};
};

/*
{ "責務": { "SequenceSpec": "条件（現局面・反復回数・履歴）と未来系列の並びを定める" },
  "フィールド": { "layout": "未来系列の構成", "horizon": "先読み手数 H（1..16）", "history": "条件に入れる直前の手数（0..8）" } }
*/
struct SequenceSpec {
    Layout layout{Layout::state_action};
    int horizon{2};
    int history{2};
};

/*
{ "責務": { "validate_spec": "系列の設定値の範囲を検査する" }, "処理": ["horizon と history の範囲を確かめる"],
  "引数": { "spec": "検査する設定" }, "戻り値": [], "エラー": { "std::invalid_argument": "範囲外" } }
*/
void validate_spec(const SequenceSpec& spec);

/*
{ "責務": { "condition_slots": "条件部分（破損させない位置）の並びを返す" }, "処理": ["s0、反復回数、履歴の着手の順に並べる"],
  "引数": { "spec": "系列の設定" }, "戻り値": { "slots": "条件の位置の列" } }
*/
[[nodiscard]] std::vector<Slot> condition_slots(const SequenceSpec& spec);

/*
{ "責務": { "sequence_slots": "条件と未来を連結した全位置を返す" },
  "処理": ["条件の後ろに a0、(v0)、s1、a1 ... の順に並べる"],
  "引数": { "spec": "系列の設定" }, "戻り値": { "slots": "全位置の列" } }
*/
[[nodiscard]] std::vector<Slot> sequence_slots(const SequenceSpec& spec);

/*
{ "責務": { "slot_range": "位置の種類で使える語彙の範囲を返す（END は別扱い）" }, "処理": ["種類ごとの先頭と個数を返す"],
  "引数": { "kind": "位置の種類ID" }, "戻り値": { "range": "先頭の語彙IDと個数" } }
*/
[[nodiscard]] std::array<int, 2> slot_range(int kind);

/*
{ "責務": { "encode_state": "局面を96個のtokenへ可逆に変換する" },
  "処理": ["升（筋1の段1から）、持駒（先手7種・後手7種）、手番の順に並べる"],
  "引数": { "position": "変換する局面" }, "戻り値": { "tokens": "長さ96のtoken列。手数は含めない" } }
*/
[[nodiscard]] std::vector<int> encode_state(const shogi::Position& position);

/*
{ "責務": { "decode_state_sfen": "96個の状態tokenを SFEN 文字列へ戻す" },
  "処理": ["範囲外・END・MASK を含む場合は失敗とする", "盤・手番・持駒を SFEN にする。手数は1"],
  "引数": { "tokens": "状態token列" }, "戻り値": { "sfen": "復元した SFEN。不正な列は nullopt" } }
*/
[[nodiscard]] std::optional<std::string> decode_state_sfen(const std::vector<int>& tokens);

/*
{ "責務": { "encode_action": "指し手を from・to・promote の3 tokenにする" },
  "処理": ["打ちは from に打ち駒の語彙を使う"],
  "引数": { "move": "指し手" }, "戻り値": { "tokens": "3 token" } }
*/
[[nodiscard]] std::array<int, 3> encode_action(const shogi::Move& move);

/*
{ "責務": { "decode_action": "3 tokenを指し手へ戻す" }, "処理": ["範囲外の語彙は失敗とする"],
  "引数": { "from": "from の語彙ID", "to": "to の語彙ID", "promote": "promote の語彙ID" },
  "戻り値": { "move": "指し手（合法性は見ない）。不正な語彙は nullopt" } }
*/
[[nodiscard]] std::optional<shogi::Move> decode_action(int from, int to, int promote);

} // namespace kadoka::diffu_search
