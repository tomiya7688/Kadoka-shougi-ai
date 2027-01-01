#pragma once

// {
//   責務: [推論結果（InferenceResult）の規則traceから、実際に発火した規則と欠損・fallback理由を取り出し、決定的な1行の発火ログとして整形する。説明は後付けせず発火ログから生成するための純粋関数を提供する],
//   依存: [kadoka/fuzzy/fuzzy_logic.hpp, 標準ライブラリ]
// }

#include "kadoka/fuzzy/fuzzy_logic.hpp"

#include <string>
#include <vector>

namespace kadoka::fuzzy {

// {
//   責務: [fallback_name: FallbackReason を発火ログ用の固定名へ変換する],
//   引数: [reason: fallback理由],
//   戻り値: [None, NoRuleFired, ZeroArea, InvalidRule, InvalidInput のいずれかの文字列。未知の値は "Unknown"],
//   処理: [1: 列挙値ごとの固定名を返す],
//   副作用: [なし],
//   エラー: [未知の値は "Unknown" を返し、例外は送出しない]
// }
std::string fallback_name(FallbackReason reason);

// {
//   責務: [fired_rules: traceのうち status が Fired の規則を、trace の順序を保って取り出す],
//   引数: [result: 推論結果],
//   戻り値: [発火した RuleTrace の列。発火がなければ空],
//   処理: [1: trace を先頭から見る] [2: Fired の要素だけ集める],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<RuleTrace> fired_rules(const InferenceResult& result);

// {
//   責務: [format_firing_log: 推論結果を1行の決定的な発火ログ（JSON風）へ整形する],
//   引数: [result: 推論結果],
//   戻り値: [値、fallback理由、発火した規則（id と発火度）、欠損入力の規則ID、非発火の規則IDを含む1行の文字列],
//   処理: [1: 値と fallback 名を書く] [2: Fired の規則を id と degree で書く] [3: MissingInput と NotFired の規則IDを書く] [4: ID は JSON の文字列として引用符とエスケープで囲む],
//   副作用: [なし],
//   エラー: [なし。空の trace でも有効なログを返す]
// }
std::string format_firing_log(const InferenceResult& result);

} // namespace kadoka::fuzzy
