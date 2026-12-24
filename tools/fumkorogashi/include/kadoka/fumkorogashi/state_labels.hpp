#pragma once

// フンコロガシ（Issue #342）の状態とデータ区分の名前を与える純粋部分。
// Core・探索・学習に依存せず、列挙値と表示・記録用の固定名だけを扱う。

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace kadoka::fumkorogashi {

/* {
  "責務": "フンコロガシの棒玉の状態（Dung Beetle State）を列挙する",
  "値": {
    "Nest": "初期位置・通常の玉",
    "Rolling": "玉を前進し始めた状態",
    "EscortedRoll": "駒に護衛されながら進軍している状態",
    "FrontKing": "玉が前線戦力になっている状態",
    "Contact": "相手駒・玉との近接戦",
    "CheckStorm": "王手の連続を受けている状態",
    "Trapped": "退路不足で玉が閉じ込められた状態",
    "Retreating": "戦略的に撤退している状態",
    "SecondAdvance": "再び進軍している状態",
    "Descendant": "後継の棒玉系統の状態",
    "Outside": "棒玉の枠の外へ出た状態"
  },
  "補足": "状態遷移の規則は仕様が無いため未定義（仕様不足）。ここでは名前だけを与える"
} */
enum class DungBeetleState : std::uint8_t {
    Nest,
    Rolling,
    EscortedRoll,
    FrontKing,
    Contact,
    CheckStorm,
    Trapped,
    Retreating,
    SecondAdvance,
    Descendant,
    Outside,
};

/* {
  "責務": "フンコロガシの学習データの区分（Dataset buckets）を列挙する",
  "値": {
    "Entry": "入玉に関する局面",
    "Rolling": "玉を前進させる局面",
    "Escorted": "護衛付きで前進する局面",
    "FrontKing": "玉が前線にいる局面",
    "Contact": "近接戦の局面",
    "CheckStorm": "王手の連続の局面",
    "Trapped": "玉が閉じ込められた局面",
    "Retreat": "退却の局面",
    "SecondAdvance": "再前進の局面",
    "MateEscape": "詰みからの逃げの局面",
    "Descendant": "後継系統の局面",
    "OutsideControl": "棒玉の枠の外の制御の局面"
  },
  "補足": "各局面をどの区分へ振るかの規則は仕様が無いため未定義（仕様不足）"
} */
enum class DatasetBucket : std::uint8_t {
    Entry,
    Rolling,
    Escorted,
    FrontKing,
    Contact,
    CheckStorm,
    Trapped,
    Retreat,
    SecondAdvance,
    MateEscape,
    Descendant,
    OutsideControl,
};

/* 列挙値の個数（DungBeetleState の全値数） */
inline constexpr std::size_t kDungBeetleStateCount = 11;

/* 列挙値の個数（DatasetBucket の全値数） */
inline constexpr std::size_t kDatasetBucketCount = 12;

/* {
  "責務": "棒玉の状態の固定名（記録・表示用）を返す",
  "処理": [
    "状態に対応する大文字の固定名を返す",
    "未知の値なら例外を送出する"
  ],
  "引数": { "state": "名前を求める棒玉の状態" },
  "戻り値": { "name": "例: NEST, ROLLING などの固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "表示言語に依らず固定名を返す。GUI 側の表示文言は #323 で別に定める"
} */
std::string_view dung_beetle_state_name(DungBeetleState state);

/* {
  "責務": "学習データの区分の固定名（記録用）を返す",
  "処理": [
    "区分に対応する大文字の固定名を返す",
    "未知の値なら例外を送出する"
  ],
  "引数": { "bucket": "名前を求める区分" },
  "戻り値": { "name": "例: ENTRY, ROLLING などの固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "データセットの保存形式で使う名前と一致させる"
} */
std::string_view dataset_bucket_name(DatasetBucket bucket);

} // namespace kadoka::fumkorogashi
