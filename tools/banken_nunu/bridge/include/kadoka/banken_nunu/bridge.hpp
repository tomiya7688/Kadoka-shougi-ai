#ifndef KADOKA_BANKEN_NUNU_BRIDGE_HPP
#define KADOKA_BANKEN_NUNU_BRIDGE_HPP

// {
//   責務: [番犬ヌーヌー（#202）の未接続部分を、C++ の既存部品へ行形式で接続する。定跡候補の問い合わせ（OpeningProvider）、Dataset Registry への登録、Model Registry への登録を提供する],
//   処理: [1: タブ区切りの行を読み、型へ変換する] [2: 既存部品の API を呼ぶ] [3: 結果を行で返す],
//   依存: [kadoka_shogi_opening_provider] [kadoka_shogi_dataset_registry] [kadoka_shogi_model_registry] [kadoka_shogi_core],
//   補足: [Python 側は tools/banken_nunu/registry_bridge.py からこの実行ファイルを呼ぶ。行形式の詳細は doc/ai/banken_nunu/BANKEN_NUNU_TERRITORY_V1.md]
// }

#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/opening/opening_provider.hpp"

#include <cstddef>
#include <filesystem>
#include <istream>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::banken_nunu {

// {
//   責務: [BookRow: 定跡の 1 候補を表す 1 行（局面の識別子・SFEN・USI・信頼度・重み）],
//   フィールド: [position_key: 局面の識別子] [sfen: 候補の手を解釈する局面の SFEN] [usi: 候補の USI 指し手] [confidence: 信頼度（0 以上 1 以下）] [weight: 重み（0 以上）]
// }
struct BookRow {
    std::string position_key;
    std::string sfen;
    std::string usi;
    double confidence = 0.0;
    double weight = 0.0;
};

// {
//   責務: [split_tabs: タブ区切りの 1 行を項目の列にする],
//   処理: [1: タブごとに区切る] [2: 空の項目も残す],
//   引数: [line: 改行を除いた 1 行],
//   戻り値: [fields: 項目の列]
// }
[[nodiscard]] std::vector<std::string> split_tabs(std::string_view line);

// {
//   責務: [parse_book_row: 定跡の 1 行（position_key TAB sfen TAB usi TAB confidence TAB weight）を読む],
//   処理: [1: 項目数 5 を確かめる] [2: 信頼度と重みを有限の実数として読む] [3: 範囲を確かめる],
//   引数: [line: 1 行],
//   戻り値: [row: 読んだ候補],
//   エラー: [形式・範囲が不正なら std::invalid_argument]
// }
[[nodiscard]] BookRow parse_book_row(std::string_view line);

// {
//   責務: [build_opening_provider: 定跡の行から OpeningProvider（InMemoryOpeningProvider）を作る],
//   処理: [1: 行ごとに SFEN と USI から指し手を解釈する] [2: 同じ局面識別子の候補を集める] [3: 局面ごとに provider へ登録する],
//   引数: [rows: 定跡の行の列],
//   戻り値: [provider: 登録済みの供給源],
//   エラー: [USI が局面の合法手に無い・SFEN が不正なら std::invalid_argument]
// }
[[nodiscard]] kadoka::opening::InMemoryOpeningProvider build_opening_provider(const std::vector<BookRow>& rows);

// {
//   責務: [answer_opening_queries: 標準入力の局面識別子ごとに、OpeningProvider の候補を行で書く],
//   処理: [1: 空でない行を局面識別子として読む] [2: provider の candidates を呼ぶ] [3: 候補を usi TAB confidence TAB weight で書く] [4: END の行で 1 件を終える],
//   引数: [provider: 定跡の供給源] [in: 局面識別子の入力] [out: 結果の出力],
//   戻り値: [count: 処理した問い合わせの件数],
//   副作用: [out へ書く]
// }
std::size_t answer_opening_queries(const kadoka::opening::OpeningProvider& provider, std::istream& in,
                                   std::ostream& out);

// {
//   責務: [parse_dataset_metadata: 行（13 項目）を DatasetMetadata にする],
//   処理: [1: 項目数を確かめる] [2: 用途と世代を型へ変換する] [3: 残りの項目をそのまま入れる],
//   引数: [line: 1 行],
//   戻り値: [metadata: 読んだ内容（検証は登録時に行う）],
//   エラー: [項目数・用途・世代が不正なら std::invalid_argument]
// }
[[nodiscard]] kadoka::dataset::DatasetMetadata parse_dataset_metadata(std::string_view line);

// {
//   責務: [add_dataset: Dataset Registry へ登録する（同じ ID が既にあれば登録しない）],
//   処理: [1: 行を読む] [2: registry へ add する] [3: 結果を書く],
//   引数: [registry_dir: registry の保存先] [line: 1 行] [out: 結果の出力],
//   戻り値: [added: 新規に登録した場合 true],
//   副作用: [registry_dir にレコードを書く]
// }
bool add_dataset(const std::filesystem::path& registry_dir, std::string_view line, std::ostream& out);

// {
//   責務: [parse_model_manifest: 行（13 項目）を ModelManifest にする],
//   処理: [1: 項目数を確かめる] [2: 数値項目を型へ変換する] [3: 文字列項目をそのまま入れる],
//   引数: [line: 1 行],
//   戻り値: [manifest: 読んだ内容（検証は登録時に行う）],
//   エラー: [項目数・数値が不正なら std::invalid_argument]
// }
[[nodiscard]] kadoka::model_registry::ModelManifest parse_model_manifest(std::string_view line);

// {
//   責務: [add_model: Model Registry へ登録する。同じ ID と版が同内容なら登録せず、内容が違えば拒否する],
//   処理: [1: 行を読む] [2: 既存の版を読む] [3: 同内容なら false、無ければ add する],
//   引数: [registry_dir: registry の保存先] [line: 1 行] [out: 結果の出力],
//   戻り値: [added: 新規に登録した場合 true],
//   副作用: [registry_dir にマニフェストを書く],
//   エラー: [同じ ID と版で内容が違う時は std::runtime_error]
// }
bool add_model(const std::filesystem::path& registry_dir, std::string_view line, std::ostream& out);

} // namespace kadoka::banken_nunu

#endif // KADOKA_BANKEN_NUNU_BRIDGE_HPP
