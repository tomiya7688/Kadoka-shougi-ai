#pragma once

#include "kadoka/episodic/episodic_memory.hpp"

#include <string>
#include <string_view>

namespace kadoka::episodic {

// {
//   責務: [serialize_memory: 経験の記憶を、正確に読み戻せるテキスト形式へ書き出す（チェックポイント）],
//   処理: [
//     1: 形式名と版・次元・件数の見出しを書く,
//     2: 各経験を1行にし、実数は16進浮動小数点（%a）で書く,
//     3: 近似索引は書かない（読み込み後に作り直す）
//   ],
//   引数: [store: 書き出す記憶],
//   戻り値: [テキスト形式の内容],
//   副作用: [なし],
//   エラー: [ゲーム名が空、または空白を含む場合は std::invalid_argument]
// }
[[nodiscard]] std::string serialize_memory(const EpisodicMemoryStore& store);

// {
//   責務: [deserialize_memory: serialize_memory の出力から経験の記憶を復元する],
//   処理: [
//     1: 形式名と版を確かめる,
//     2: 次元と件数を読み、件数分の行を解析する,
//     3: 経験を replace_entries で検証して記憶を作る（近似索引は無効）
//   ],
//   引数: [text: serialize_memory の出力],
//   戻り値: [復元した記憶],
//   副作用: [なし],
//   エラー: [形式違反・件数違い・数値の解析失敗は std::invalid_argument]
// }
[[nodiscard]] EpisodicMemoryStore deserialize_memory(std::string_view text);

} // namespace kadoka::episodic
