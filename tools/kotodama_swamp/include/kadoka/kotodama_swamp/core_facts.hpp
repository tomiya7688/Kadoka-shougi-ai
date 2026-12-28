#pragma once

#include "kadoka/kotodama_swamp/logic.hpp"
#include "kadoka/position.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "ExtractionLimits: Core事実抽出の資源上限",
  "フィールド": { "node_limit": "抽出で数える節点の上限(候補1つにつき 1+相手合法手数)", "time_limit": "時間上限" }
}
*/
struct ExtractionLimits {
    std::optional<std::uint64_t> node_limit{};
    std::optional<std::chrono::milliseconds> time_limit{};
};

/*
{
  "責務": "ExtractionResult: Core正本から抽出した型付き事実と候補の検討状況",
  "フィールド": {
    "base": "抽出した基礎事実(出典は core:...、確かさは Exact)",
    "moves": "合法手(Coreの列挙順)",
    "usi": "合法手のUSI文字列(述語の第1引数に使う)",
    "examined": "各候補を検討したか",
    "nodes": "数えた節点数",
    "stop": "打切り理由(node_limit/time_limit/cancel)。完走なら空"
  }
}
*/
struct ExtractionResult {
    FactBase base;
    std::vector<Move> moves;
    std::vector<std::string> usi;
    std::vector<bool> examined;
    std::uint64_t nodes{0};
    std::string stop;
};

/*
{
  "責務": "core_predicate_names: Core正本から抽出する述語名の一覧を返す",
  "戻り値": "述語名の列(閉世界として扱う)"
}
*/
[[nodiscard]] const std::vector<std::string>& core_predicate_names();

/*
{
  "責務": "core_predicate_decls: Core 由来の述語の引数の型を宣言する",
  "戻り値": "述語の型宣言の列。先頭引数はすべて対象の着手(move)で、core_predicate_names と同じ述語を過不足なく含む"
}
*/
[[nodiscard]] const std::vector<PredicateDecl>& core_predicate_decls();

/*
{
  "責務": "piece_name: 駒種を述語の定数名にする",
  "引数": { "type": "駒種" },
  "戻り値": "pawn / lance / ... / dragon"
}
*/
[[nodiscard]] const char* piece_name(PieceType type);

/*
{
  "責務": "extract_core_facts: 局面と履歴から、合法手ごとの型付き事実を抽出する",
  "処理": "合法手・利き・王手・終局・千日手を Core の関数だけで調べる。上限を超えた候補は unexamined にして、不在を偽にしない",
  "引数": { "position": "対象局面", "history": "初期局面から対象局面までの履歴(末尾は対象局面と一致)", "limits": "資源上限", "cancel": "中断旗(無ければ nullptr)" },
  "戻り値": "抽出結果",
  "エラー": "履歴が空か末尾が不一致なら std::invalid_argument"
}
*/
[[nodiscard]] ExtractionResult extract_core_facts(const Position& position, std::span<const Position> history,
                                                  const ExtractionLimits& limits,
                                                  const std::atomic<bool>* cancel = nullptr);

} // namespace kadoka::shogi::kotodama
