#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::attention {

/* {
  "責務": { "AttentionKind": "注意機構の種類を表す。標準注意と計算量の少ない候補を区別する" },
  "フィールド": {
    "full": "標準の全結合注意（O(n^2)）",
    "linear": "カーネル近似の線形注意（O(n)）",
    "chunked": "履歴を一定長の区間に分けて、区間内だけで注意する",
    "memory_compression": "履歴を圧縮して得た短い記憶へ注意する",
    "state_space": "再帰的な状態を1手ずつ更新する状態空間系"
  }
}
*/
enum class AttentionKind : std::uint8_t { full, linear, chunked, memory_compression, state_space };

/* {
  "責務": { "AttentionConfig": "履歴長と各候補の設定値を保持し、計算量の見積もりへ渡す" },
  "フィールド": {
    "history_length": "履歴長 n（action/observation の個数）",
    "model_dim": "注意の隠れ次元 d。既定値 64 は learning_core の width 初期値（#428）に合わせる",
    "feature_dim": "線形注意の特徴写像の次元 m。既定値は d と同じ 64（#248 で調整）",
    "chunk_size": "chunked の区間長 c。既定値 64 は d と同じ桁（#248 で調整）",
    "compression_ratio": "memory_compression の圧縮率 r。記憶長は ceil(n / r)。既定値 4（#248 で調整）",
    "state_dim": "state_space の状態次元 s。既定値 16 は d の 1/4 程度（#248 で調整）"
  },
  "補足": ["値は計算量の見積もりの入力であり、実機の速度・VRAM・精度の計測値ではありません（計測は #248 の学習・計測段階で行う）"]
}
*/
struct AttentionConfig {
    std::uint64_t history_length = 0;
    std::uint64_t model_dim = 64;
    std::uint64_t feature_dim = 64;
    std::uint64_t chunk_size = 64;
    std::uint64_t compression_ratio = 4;
    std::uint64_t state_dim = 16;
};

/* {
  "責務": { "AttentionCostRow": "比較表の1行。注意機構ごとの計算量と、標準注意に対する比を保持する" },
  "フィールド": {
    "kind": "注意機構の種類",
    "cost": "積和演算の回数の見積もり（1層・1系列あたり）",
    "ratio_to_full": "標準注意の見積もりを本候補の見積もりで割った値。大きいほど少ない計算量"
  }
}
*/
struct AttentionCostRow {
    AttentionKind kind = AttentionKind::full;
    std::uint64_t cost = 0;
    double ratio_to_full = 0.0;
};

/* {
  "責務": { "attention_cost": "注意機構の種類と設定から、積和演算の回数の見積もりを計算する" },
  "処理": [
    "full は 2・n・n・d",
    "linear は 2・n・m・d",
    "chunked は 2・n・min(c, n)・d",
    "memory_compression は n・d（圧縮）と 2・n・ceil(n / r)・d（記憶への注意）の和",
    "state_space は 2・n・s・d",
    "乗算がuint64_tを超える場合は例外にする"
  ],
  "引数": {
    "kind": "注意機構の種類",
    "config": "履歴長と設定値。history_length は 0 を許す"
  },
  "戻り値": { "cost": "積和演算の回数の見積もり" },
  "エラー": {
    "std::invalid_argument": "model_dim・feature_dim・chunk_size・compression_ratio・state_dim のいずれかが 0",
    "std::overflow_error": "見積もりの計算がuint64_tを超える"
  },
  "補足": ["定数倍（softmax・正規化・層数・ヘッド数）は含めず、増え方の比較を目的とする"]
}
*/
std::uint64_t attention_cost(AttentionKind kind, const AttentionConfig& config);

/* {
  "責務": { "build_comparison_table": "全注意機構の見積もりを1つの比較表にまとめる" },
  "処理": [
    "AttentionKind の定義順に全候補の見積もりを計算する",
    "標準注意の見積もりを各候補の見積もりで割り、比を求める"
  ],
  "引数": { "config": "履歴長と設定値。history_length は 1 以上であること" },
  "戻り値": { "rows": "AttentionKind の定義順に並んだ比較表の行" },
  "エラー": {
    "std::invalid_argument": "history_length が 0、または設定値が 0",
    "std::overflow_error": "見積もりの計算がuint64_tを超える"
  },
  "補足": ["比は見積もりの比であり、実際の速度やVRAMの比ではない"]
}
*/
std::vector<AttentionCostRow> build_comparison_table(const AttentionConfig& config);

/* {
  "責務": { "format_comparison_markdown": "比較表をMarkdownの表として文字列にする" },
  "処理": ["見出し行と区切り行を出す", "各行を候補名・見積もり・標準注意に対する比の順で並べる"],
  "引数": { "rows": "build_comparison_table の戻り値" },
  "戻り値": { "markdown": "Markdownの表の文字列（末尾は改行）" },
  "補足": ["候補名は英語の識別子で出す（full・linear・chunked・memory_compression・state_space）"]
}
*/
std::string format_comparison_markdown(const std::vector<AttentionCostRow>& rows);

/* {
  "責務": { "growth_exponent": "履歴長を変えたときの計算量の増え方の指数を求める" },
  "処理": [
    "低い履歴長と高い履歴長で見積もりを計算する",
    "log(高い見積もり / 低い見積もり) を log(高い履歴長 / 低い履歴長) で割る"
  ],
  "引数": {
    "kind": "注意機構の種類",
    "config": "設定値。history_length は使わず、低い・高い履歴長を別に渡す",
    "low_length": "低い履歴長（1 以上）",
    "high_length": "高い履歴長（low_length より大きいこと）"
  },
  "戻り値": { "exponent": "増え方の指数。2 なら二乗、1 なら線形" },
  "エラー": {
    "std::invalid_argument": "low_length が 0、high_length が low_length 以下、または設定値が 0",
    "std::overflow_error": "見積もりの計算がuint64_tを超える"
  },
  "補足": ["chunked は履歴長が chunk_size 以上のとき線形、memory_compression は圧縮率に関係なく二乗に近い増え方になる"]
}
*/
double growth_exponent(AttentionKind kind, const AttentionConfig& config, std::uint64_t low_length,
                       std::uint64_t high_length);

/* {
  "責務": { "kind_name": "注意機構の種類を比較表で使う英語の識別子にする" },
  "処理": ["種類ごとに固定の名前を返す"],
  "引数": { "kind": "注意機構の種類" },
  "戻り値": { "name": "full・linear・chunked・memory_compression・state_space のいずれか" }
}
*/
std::string kind_name(AttentionKind kind);

} // namespace kadoka::attention
