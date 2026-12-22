#pragma once

// {
//   責務: [番犬ヌーヌーの定跡 TSV を読み、局面の識別子ごとの定跡候補を返す bridge の本体を提供する],
//   依存: [kadoka_shogi_core（Position・move_from_usi）] [kadoka_shogi_opening_provider（InMemoryOpeningProvider）]
// }

#include "kadoka/opening/opening_provider.hpp"

#include <iosfwd>
#include <string>
#include <vector>

namespace kadoka::banken_nunu {

// {
//   責務: [OpeningBookRow: 定跡 TSV の 1 行（局面の識別子・SFEN・USI・信頼度・重み）を保持する],
//   フィールド: [position_id: 局面の識別子] [sfen: 局面の SFEN] [usi: 着手の USI] [confidence: 信頼度（0 以上 1 以下）] [weight: 重み（0 以上）]
// }
struct OpeningBookRow {
    std::string position_id;
    std::string sfen;
    std::string usi;
    double confidence = 0.0;
    double weight = 0.0;
};

// {
//   責務: [read_book_rows: 定跡 TSV を読み、行ごとの項目と数値の範囲を検査する],
//   処理: [1: 行ごとに TAB 区切りの 5 項目か確かめる] [2: 空の項目と数値の形式・範囲を検査する] [3: 行の順序は変えずに返す],
//   引数: [book: 定跡 TSV の入力ストリーム（1 行に 1 つの定跡の行）],
//   戻り値: [rows: 読んだ定跡の行の列（空の入力なら空）],
//   副作用: [入力ストリームを読み進める],
//   エラー: [項目数の誤り・空の項目・数値の不正・範囲外の値は std::invalid_argument]
// }
std::vector<OpeningBookRow> read_book_rows(std::istream& book);

// {
//   責務: [build_opening_provider: 定跡の行から、USI が SFEN の局面で合法な InMemoryOpeningProvider を作る],
//   処理: [1: 同じ（局面の識別子, USI）の組が無いか確かめる] [2: 同じ局面の識別子は同じ SFEN か確かめる] [3: SFEN から局面を作り USI を合法手の中から探す] [4: 局面の識別子ごとに候補を登録する],
//   引数: [rows: 定跡の行の列],
//   戻り値: [provider: 登録済みの定跡の供給源],
//   副作用: [なし],
//   エラー: [重複・SFEN の食い違い・不正な SFEN・合法でない USI は std::invalid_argument]
// }
opening::InMemoryOpeningProvider build_opening_provider(const std::vector<OpeningBookRow>& rows);

// {
//   責務: [run_opening_queries: 標準入力の局面の識別子ごとに定跡候補を書き出す（bridge の opening 動作の本体）],
//   処理: [1: 問い合わせの行を 1 行ずつ読む] [2: 空・禁止文字の行は拒否する] [3: 候補を「USI TAB 信頼度 TAB 重み」の行で書く] [4: 局面ごとに END の行で閉じる],
//   引数: [provider: 定跡の供給源] [queries: 局面の識別子を 1 行ずつ渡す入力] [out: 候補と END を書く出力],
//   戻り値: [なし],
//   副作用: [out へ書く],
//   エラー: [空・タブや CR を含む識別子、出力の書込み失敗は std::runtime_error または std::invalid_argument]
// }
void run_opening_queries(const opening::OpeningProvider& provider, std::istream& queries, std::ostream& out);

} // namespace kadoka::banken_nunu
