#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::shogi::diffusearch {

// トークン番号の型。語彙は 242 個で、uint16 に収まる。
using Token = std::uint16_t;

// 特殊トークン。PAD は系列終端後の空き、MASK は破損（未復元）、TERM は終局を表し、互いに区別する。
inline constexpr Token kPadToken = 0;
inline constexpr Token kMaskToken = 1;
inline constexpr Token kTermToken = 2;
// 盤面 1 マスの駒トークン（空・先手14種・後手14種の 29 個）。
inline constexpr Token kPieceBase = 4;
inline constexpr std::size_t kPieceKinds = 29;
// 持駒の枚数トークン（0..18 枚の 19 個）。
inline constexpr Token kCountBase = 33;
inline constexpr std::size_t kCountKinds = 19;
// 手番トークン（先手・後手）。
inline constexpr Token kTurnBase = 52;
// 着手トークン。着手は [出発（盤上 from または打つ駒種）, 到達マス, 成りフラグ] の 3 トークンで表す。
inline constexpr Token kFromBase = 54;
inline constexpr Token kDropBase = 135;
inline constexpr Token kToBase = 142;
inline constexpr Token kPromoteBase = 223;
// 価値トークン（教師評価値を 17 段階に量子化）。
inline constexpr Token kValueBase = 225;
inline constexpr std::size_t kValueBins = 17;
// 語彙の総数。
inline constexpr std::size_t kVocabSize = 242;
// 1 局面を表すトークン数（81 マス + 双方の持駒 14 + 手番 1）。
inline constexpr std::size_t kStateTokens = 96;
// 1 着手を表すトークン数。
inline constexpr std::size_t kMoveTokens = 3;

/*
{
  "責務": { "TokenKind": "トークンが入るスロットの種類を表し、出力側で許す語彙の範囲を決める" },
  "フィールド": {
    "Piece": "盤面の駒", "Count": "持駒の枚数", "Turn": "手番",
    "Src": "着手の出発（盤上 from または打つ駒種）", "To": "着手の到達マス", "Promote": "成りフラグ", "Value": "価値の段階"
  }
}
*/
enum class TokenKind : std::uint8_t { Piece, Count, Turn, Src, To, Promote, Value };

/*
{
  "責務": { "SequenceVariant": "未来系列の構成（論文の s-aaa / s-asa / s-asv）を表す" },
  "フィールド": {
    "ActionOnly": "s-aaa。着手だけを並べる",
    "StateAction": "s-asa。a0, s1, a1, ... の順に着手と盤面を並べる（基準構成）",
    "StateActionValue": "s-asv。s-asa の末尾に教師の価値トークンを足す"
  }
}
*/
enum class SequenceVariant : std::uint8_t { ActionOnly, StateAction, StateActionValue };

/*
{
  "責務": { "FutureLayout": "未来系列のスロット配置（種類・位置・長さ）を決める" },
  "フィールド": { "variant": "系列の構成", "horizon": "先読みの手数 H（1 以上。候補は 2/4/8/16）" },
  "補足": ["配置は a0, s1, a1, ..., a(H-1) の順。s-asv は末尾に価値 1 スロットを足す", "現在局面 s0 は条件であり、未来系列には含めない"]
}
*/
struct FutureLayout {
    SequenceVariant variant{SequenceVariant::StateAction};
    std::uint32_t horizon{2};

    /*
    {
      "責務": { "slot_count": "未来系列のトークン数を返す" },
      "戻り値": { "count": "スロット数" },
      "エラー": { "std::invalid_argument": "horizon が 0" }
    }
    */
    [[nodiscard]] std::size_t slot_count() const;

    /*
    {
      "責務": { "action_offset": "h 手目の着手トークンの先頭位置を返す" },
      "引数": { "ply": "0 から horizon-1 の手数" },
      "戻り値": { "offset": "先頭スロット番号" }
    }
    */
    [[nodiscard]] std::size_t action_offset(std::size_t ply) const;

    /*
    {
      "責務": { "state_offset": "h 手後の盤面トークンの先頭位置を返す（s-aaa には存在しない）" },
      "引数": { "ply": "1 から horizon-1 の手数" },
      "戻り値": { "offset": "先頭スロット番号" },
      "エラー": { "std::invalid_argument": "s-aaa、または ply が範囲外" }
    }
    */
    [[nodiscard]] std::size_t state_offset(std::size_t ply) const;

    /*
    {
      "責務": { "has_value_slot": "価値スロットを持つかを返す" },
      "戻り値": { "has": "s-asv なら true" }
    }
    */
    [[nodiscard]] bool has_value_slot() const noexcept;

    /*
    {
      "責務": { "slot_kind": "スロット番号のトークン種別を返す" },
      "引数": { "slot": "0 から slot_count-1" },
      "戻り値": { "kind": "そのスロットに入りうるトークンの種類" }
    }
    */
    [[nodiscard]] TokenKind slot_kind(std::size_t slot) const;
};

/*
{
  "責務": { "allowed_tokens": "種類ごとに出力で許すトークンの一覧を返す（PAD と TERM を含み、MASK は含まない）" },
  "引数": { "kind": "トークンの種類" },
  "戻り値": { "tokens": "許すトークン。静的に保持され、寿命は無期限" }
}
*/
[[nodiscard]] std::span<const Token> allowed_tokens(TokenKind kind);

/*
{
  "責務": { "square_index": "マスを 0..80 の通し番号にする（(段-1)*9 + (筋-1)）" },
  "引数": { "square": "盤上のマス（筋と段は 1..9）" },
  "戻り値": { "index": "通し番号" },
  "エラー": { "std::invalid_argument": "マスが盤外" }
}
*/
[[nodiscard]] std::size_t square_index(Square square);

/*
{
  "責務": { "piece_token": "盤上の駒 1 個をトークンにする" },
  "引数": { "piece": "駒（空も可）" },
  "戻り値": { "token": "空は kPieceBase、先手は +種類、後手は +14+種類" }
}
*/
[[nodiscard]] Token piece_token(const Piece& piece);

/*
{
  "責務": { "piece_from_token": "駒トークンを駒へ戻す" },
  "引数": { "token": "駒トークン" },
  "戻り値": { "piece": "復元した駒。トークンが駒の範囲外なら空の optional" }
}
*/
[[nodiscard]] std::optional<Piece> piece_from_token(Token token);

/*
{
  "責務": { "encode_state": "局面を 96 トークンへ可逆に符号化する" },
  "処理": ["0..80 は盤面（段優先）、81..87 は先手の持駒枚数（歩香桂銀金角飛）、88..94 は後手の持駒枚数、95 は手番"],
  "引数": { "position": "符号化する局面（手数 ply は符号化しない）" },
  "戻り値": { "tokens": "96 トークン" }
}
*/
[[nodiscard]] std::array<Token, kStateTokens> encode_state(const Position& position);

/*
{
  "責務": { "decode_state": "96 トークンを局面へ戻す" },
  "処理": ["SFEN 文字列を組み立てて Core の from_sfen で局面を作る", "手数は 1 になる"],
  "引数": { "tokens": "kStateTokens 個のトークン" },
  "戻り値": { "position": "復元した局面。盤面・持駒・手番が元と一致する" },
  "エラー": { "std::invalid_argument": "個数が違う、または範囲外のトークンを含む（MASK・PAD・TERM を含む場合も）" }
}
*/
[[nodiscard]] Position decode_state(std::span<const Token> tokens);

/*
{
  "責務": { "encode_move": "着手を [出発, 到達, 成り] の 3 トークンへ可逆に符号化する" },
  "引数": { "move": "盤上の移動または打ち" },
  "戻り値": { "tokens": "3 トークン" },
  "エラー": { "std::invalid_argument": "打つ駒が持駒にならない種類、またはマスが盤外" }
}
*/
[[nodiscard]] std::array<Token, kMoveTokens> encode_move(const Move& move);

/*
{
  "責務": { "decode_move": "3 トークンを着手へ戻す" },
  "引数": { "tokens": "kMoveTokens 個のトークン" },
  "戻り値": { "move": "復元した着手。MASK・PAD・TERM や種類違いのトークンを含めば空の optional" }
}
*/
[[nodiscard]] std::optional<Move> decode_move(std::span<const Token> tokens);

/*
{
  "責務": { "quantize_value": "教師の評価値（cp）を価値トークンへ量子化する" },
  "引数": { "score_cp": "手番側から見た評価値" },
  "戻り値": { "token": "±1600 に丸め、200cp 刻みの 17 段階" }
}
*/
[[nodiscard]] Token quantize_value(std::int32_t score_cp);

/*
{
  "責務": { "dequantize_value": "価値トークンを評価値（cp）の代表値へ戻す" },
  "引数": { "token": "価値トークン" },
  "戻り値": { "score_cp": "段階の代表値。価値トークンでなければ空の optional" }
}
*/
[[nodiscard]] std::optional<std::int32_t> dequantize_value(Token token);

} // namespace kadoka::shogi::diffusearch
