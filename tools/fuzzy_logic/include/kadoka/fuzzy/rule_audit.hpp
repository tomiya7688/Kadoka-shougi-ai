#pragma once

// {
//   責務: [規則監査: 複数の推論結果（局面ごとの trace）から、未被覆局面の割合、fallback の割合、規則ごとの発火・欠損・非発火の件数、低支持の規則を集計する純粋関数を提供する。長老ピヨルの経験知識の監査（#440）に用いる],
//   依存: [kadoka/fuzzy/fuzzy_logic.hpp, 標準ライブラリ]
// }

#include "kadoka/fuzzy/fuzzy_logic.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::fuzzy {

/*
{
  "責務": { "RuleAuditCount": "1つの規則について、監査対象の局面での発火・欠損・非発火の件数と低支持の判定を保持する" },
  "フィールド": {
    "id": "規則ID（最初に現れた順序で並ぶ）",
    "fired": "Fired となった局面数",
    "missing_input": "MissingInput となった局面数",
    "not_fired": "NotFired となった局面数",
    "low_support": "fired が min_support 未満なら真"
  },
  "副作用": "なし"
}
*/
struct RuleAuditCount {
    std::string id;
    std::size_t fired = 0;
    std::size_t missing_input = 0;
    std::size_t not_fired = 0;
    bool low_support = false;
};

/*
{
  "責務": { "RuleAudit": "複数局面の推論結果を集計した監査結果を保持する" },
  "フィールド": {
    "total_cases": "監査した局面（推論結果）の数",
    "uncovered_cases": "どの規則も発火しなかった局面数（trace に Fired が1つもない）",
    "fallback_cases": "fallback 理由が None 以外の局面数",
    "rules": "規則ごとの集計。規則IDは最初に現れた順序で並ぶ"
  },
  "副作用": "なし"
}
*/
struct RuleAudit {
    std::size_t total_cases = 0;
    std::size_t uncovered_cases = 0;
    std::size_t fallback_cases = 0;
    std::vector<RuleAuditCount> rules;
};

// {
//   責務: [audit_rules: 推論結果の列を集計し、未被覆・fallback・規則ごとの件数と低支持を求める],
//   引数: [results: 監査対象の推論結果の列] [min_support: 低支持とみなす発火局面数の下限（呼び出し側が指定し、既定値は持たない）],
//   戻り値: [集計結果。結果が空なら total_cases が 0 で rules も空],
//   処理: [1: 各結果の trace を先頭から見て規則IDごとに件数を数える] [2: Fired が1つもなければ未被覆と数える] [3: fallback が None 以外なら fallback と数える] [4: fired が min_support 未満の規則を low_support とする],
//   副作用: [なし],
//   エラー: [なし。min_support が 0 なら低支持の規則は無い]
// }
RuleAudit audit_rules(const std::vector<InferenceResult>& results, std::size_t min_support);

// {
//   責務: [uncovered_ratio: 未被覆局面の割合を求める],
//   引数: [audit: 監査結果],
//   戻り値: [uncovered_cases / total_cases。total_cases が 0 の時は未定義として std::nullopt],
//   処理: [1: total_cases が 0 なら nullopt を返す] [2: 割合を返す],
//   副作用: [なし],
//   エラー: [なし。0除算を行わない]
// }
std::optional<double> uncovered_ratio(const RuleAudit& audit);

// {
//   責務: [fallback_ratio: fallback した局面の割合を求める],
//   引数: [audit: 監査結果],
//   戻り値: [fallback_cases / total_cases。total_cases が 0 の時は未定義として std::nullopt],
//   処理: [1: total_cases が 0 なら nullopt を返す] [2: 割合を返す],
//   副作用: [なし],
//   エラー: [なし。0除算を行わない]
// }
std::optional<double> fallback_ratio(const RuleAudit& audit);

} // namespace kadoka::fuzzy
