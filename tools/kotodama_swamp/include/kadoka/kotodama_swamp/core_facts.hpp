#pragma once

#include "kadoka/kotodama_swamp/logic.hpp"
#include "kadoka/kotodama_swamp/types.hpp"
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
  "責務": "core_type_env: Core 事実と既定規則の型宣言・型領域を作る",
  "処理": "領域 move は渡された合法手のUSI、piece は駒種名、square は 1a..9i、count は 0..593(合法手数の理論上限)とする。Core 述語の全引数と既定規則の導出述語(hangs_piece / supports / opposes)に型を宣言する",
  "引数": { "move_keys": "この局面の合法手のUSI文字列(空も可)" },
  "戻り値": "検証済みの型環境",
  "エラー": "型宣言の整合が崩れれば std::invalid_argument"
}
*/
[[nodiscard]] TypeEnv core_type_env(const std::vector<std::string>& move_keys);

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
