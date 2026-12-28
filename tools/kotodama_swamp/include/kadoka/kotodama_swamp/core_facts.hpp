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
  "フィールド": { "node_limit": "抽出で数える節点の上限(候補1つにつき 1+相手合法手数)", "time_limit": "時間上限", "reply_facts": "相手の応手ごとの事実も抽出するか(事実数が増えるため、規則束が参照する時だけ true にする。Issue #445)" }
}
*/
struct ExtractionLimits {
    std::optional<std::uint64_t> node_limit{};
    std::optional<std::chrono::milliseconds> time_limit{};
    bool reply_facts{false};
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
  "責務": "reply_predicate_names: 相手の応手ごとの述語名の一覧を返す(Issue #445)",
  "戻り値": "opp_reply / reply_gives_check / reply_captures / reply_recaptures。いずれも引数は(着手, 応手)で、抽出した時だけ閉世界"
}
*/
[[nodiscard]] const std::vector<std::string>& reply_predicate_names();

/*
{
  "責務": "uses_reply_predicates: 規則束の有効な規則が応手の述語を参照するか調べる(Issue #445)",
  "引数": { "bundle": "規則束" },
  "戻り値": "本体か例外で参照していれば true"
}
*/
[[nodiscard]] bool uses_reply_predicates(const RuleBundle& bundle);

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
  "処理": "合法手・利き・王手・終局・千日手を Core の関数だけで調べる。limits.reply_facts なら応手ごとの王手・駒取り・取り返しも事実にする。上限を超えた候補は unexamined にして、不在を偽にしない",
  "引数": { "position": "対象局面", "history": "初期局面から対象局面までの履歴(末尾は対象局面と一致)", "limits": "資源上限", "cancel": "中断旗(無ければ nullptr)" },
  "戻り値": "抽出結果",
  "エラー": "履歴が空か末尾が不一致なら std::invalid_argument"
}
*/
[[nodiscard]] ExtractionResult extract_core_facts(const Position& position, std::span<const Position> history,
                                                  const ExtractionLimits& limits,
                                                  const std::atomic<bool>* cancel = nullptr);

} // namespace kadoka::shogi::kotodama
