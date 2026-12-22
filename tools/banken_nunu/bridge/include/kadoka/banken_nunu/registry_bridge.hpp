#pragma once

// {
//   責務: [番犬ヌーヌーの登録 bridge（dataset-add・model-add）の本体を提供する。標準入力の 1 行（タブ区切りの 13 項目）を登録用の構造体へ変換して登録する],
//   依存: [kadoka_shogi_dataset_registry（DatasetRegistry）] [kadoka_shogi_model_registry（LocalModelRegistry）]
// }

#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/model_registry/model_registry.hpp"

#include <iosfwd>
#include <string>

namespace kadoka::banken_nunu {

// {
//   責務: [parse_dataset_row: タブ区切り 13 項目の行（DatasetMetadata のフィールド順）を DatasetMetadata にする],
//   処理: [1: タブで 13 項目に分ける] [2: generation を 0 以上の 32 ビット整数として読む] [3: role を DatasetRole の名前から読む] [4: 残りの項目は文字列として取る],
//   引数: [line: タブ区切りの 1 行（末尾の改行は含まない）],
//   戻り値: [metadata: 読んだ DatasetMetadata（検証は登録時に行う）],
//   副作用: [なし],
//   エラー: [項目数の誤り・数値の形式誤り・未知の role は std::invalid_argument]
// }
dataset::DatasetMetadata parse_dataset_row(const std::string& line);

// {
//   責務: [parse_model_row: タブ区切り 13 項目の行（ModelManifest のフィールド順）を ModelManifest にする],
//   処理: [1: タブで 13 項目に分ける] [2: artifact_format_version・api_version・min_threads を 32 ビット、min_memory_mb を 64 ビットの整数として読む] [3: 残りの項目は文字列として取る],
//   引数: [line: タブ区切りの 1 行（末尾の改行は含まない）],
//   戻り値: [manifest: 読んだ ModelManifest（検証は登録時に行う）],
//   副作用: [なし],
//   エラー: [項目数の誤り・数値の形式誤りは std::invalid_argument]
// }
model_registry::ModelManifest parse_model_row(const std::string& line);

// {
//   責務: [add_dataset_row: Dataset の行を登録し、新規なら added、同じ内容が既にあれば exists を返す],
//   処理: [1: 行を DatasetMetadata にする] [2: 同じ dataset_id が無ければ登録して added を返す] [3: 同じ内容が既にあれば exists を返す] [4: 同じ ID で内容が違えば失敗する],
//   引数: [registry: Dataset の保存先] [line: タブ区切りの 1 行],
//   戻り値: [result: 「added」または「exists」],
//   副作用: [registry へ書き込む],
//   エラー: [行の誤り・検証違反・同じ ID で内容が違う時は std::invalid_argument]
// }
std::string add_dataset_row(dataset::DatasetRegistry& registry, const std::string& line);

// {
//   責務: [add_model_row: Model の行を登録し、新規なら added、同じ内容が既にあれば exists を返す],
//   処理: [1: 行を ModelManifest にする] [2: 同じ ID と版が無ければ登録して added を返す] [3: 同じ内容が既にあれば exists を返す] [4: 同じ ID と版で内容が違えば失敗する],
//   引数: [registry: Model の保存先] [line: タブ区切りの 1 行],
//   戻り値: [result: 「added」または「exists」],
//   副作用: [registry へ書き込む],
//   エラー: [行の誤り・検証違反・同じ ID と版で内容が違う時は std::invalid_argument]
// }
std::string add_model_row(model_registry::LocalModelRegistry& registry, const std::string& line);

// {
//   責務: [run_registry_add: 標準入力から 1 行を読み、登録結果を標準出力へ 1 行で書く],
//   処理: [1: 空でない行を 1 つだけ読む（2 行以上や空なら失敗）] [2: add_dataset_row で登録する] [3: 結果を 1 行で書く],
//   引数: [registry: Dataset の保存先] [in: 標準入力] [out: 結果を書く出力],
//   戻り値: [なし],
//   副作用: [registry へ書き込み、out へ書く],
//   エラー: [行数の誤り・登録の失敗は std::invalid_argument]
// }
void run_dataset_add(dataset::DatasetRegistry& registry, std::istream& in, std::ostream& out);

// {
//   責務: [run_model_add: 標準入力から 1 行を読み、Model の登録結果を標準出力へ 1 行で書く],
//   処理: [1: 空でない行を 1 つだけ読む（2 行以上や空なら失敗）] [2: add_model_row で登録する] [3: 結果を 1 行で書く],
//   引数: [registry: Model の保存先] [in: 標準入力] [out: 結果を書く出力],
//   戻り値: [なし],
//   副作用: [registry へ書き込み、out へ書く],
//   エラー: [行数の誤り・登録の失敗は std::invalid_argument]
// }
void run_model_add(model_registry::LocalModelRegistry& registry, std::istream& in, std::ostream& out);

} // namespace kadoka::banken_nunu
