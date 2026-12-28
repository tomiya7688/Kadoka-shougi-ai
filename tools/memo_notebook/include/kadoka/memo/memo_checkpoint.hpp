#pragma once

/* {"責務": "誰かのメモ帳（#441）の archive と探索台帳の checkpoint 保存・読込と世代管理を提供する。形式は長さ付きの文字列列（版1）", "依存": ["memo_archive", "memo_explorer"]} */

#include "kadoka/memo/memo_archive.hpp"
#include "kadoka/memo/memo_explorer.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace kadoka::memo {

/* {"責務": "serializeCheckpoint: archive の全代表と台帳を版1の形式にする", "引数": {"archive": "archive", "ledger": "台帳"}, "戻り値": "保存用バイト列", "副作用": "なし"} */
std::string serializeCheckpoint(const Archive& archive, const ExplorationLedger& ledger);

/* {"責務": "restoreCheckpoint: 版1の形式を空の archive と台帳へ戻す。途中で失敗した場合は出力を変更しない", "引数": {"data": "保存データ", "options": "容量の設定", "archive": "出力", "ledger": "出力"}, "戻り値": "なし", "エラー": "形式・版が不正、値が不正、または容量に収まらなければ std::invalid_argument", "副作用": "成功した時だけ archive と ledger を置き換える"} */
void restoreCheckpoint(const std::string& data, const ArchiveOptions& options, Archive& archive,
                       ExplorationLedger& ledger);

/* {"責務": "saveCheckpoint: 次の世代番号のファイルを一時ファイル経由で書き、古い世代を keep 件まで残して消す", "引数": {"directory": "保存先", "archive": "archive", "ledger": "台帳", "keep": "残す世代数（1以上）"}, "戻り値": "書いた世代番号", "エラー": "keep が 0 なら std::invalid_argument、書込みに失敗したら std::runtime_error", "副作用": "ファイルを作成・削除する"} */
std::uint64_t saveCheckpoint(const std::filesystem::path& directory, const Archive& archive,
                             const ExplorationLedger& ledger, std::size_t keep);

/* {"責務": "listGenerations: 保存済みの世代番号を昇順で返す", "引数": {"directory": "保存先"}, "戻り値": "世代番号", "副作用": "なし"} */
std::vector<std::uint64_t> listGenerations(const std::filesystem::path& directory);

/* {"責務": "loadCheckpoint: 指定した世代を読み込む（rollback は古い世代の指定）", "引数": {"directory": "保存先", "generation": "世代番号", "options": "容量", "archive": "出力", "ledger": "出力"}, "戻り値": "なし", "エラー": "読めなければ std::runtime_error、不正なら std::invalid_argument", "副作用": "成功した時だけ出力を置き換える"} */
void loadCheckpoint(const std::filesystem::path& directory, std::uint64_t generation, const ArchiveOptions& options,
                    Archive& archive, ExplorationLedger& ledger);

} // namespace kadoka::memo
