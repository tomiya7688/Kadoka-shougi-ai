#pragma once

/* {"責務": "誰かのメモ帳（#441）の完全な履歴鍵を、既存の経路履歴（PathHistory）から作る接続部を提供する。archive の本体（memo_archive）は経路履歴に依存させない", "依存": ["kadoka_shogi_ai_package（PathHistory::identity）", "memo_archive（ExactHistoryKey）"]} */

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/memo/memo_archive.hpp"

#include <string_view>

namespace kadoka::memo {

/* {"責務": "exactHistoryKeyOf: 初期局面と経路履歴の identity から完全な履歴鍵を作る。経路履歴の identity は初期局面を含まない（現在局面と着手列だけを符号化する）ため、初期局面を長さ付きで前置して、初期局面が違う履歴を別の鍵にする（#441）", "引数": {"initial_position_sfen": "履歴の開始局面（空は不正）", "history": "識別する経路履歴（FullMovePathHistory など）"}, "戻り値": "初期局面と履歴の identity を長さ付きで連結した完全な履歴鍵", "エラー": "初期局面が空、または identity が空の時は std::invalid_argument を投げる（archive が拒否する不正な鍵を先に検出する）", "副作用": "なし"} */
ExactHistoryKey exactHistoryKeyOf(std::string_view initial_position_sfen,
                                  const kadoka::shogi::ai_package::PathHistory& history);

} // namespace kadoka::memo
