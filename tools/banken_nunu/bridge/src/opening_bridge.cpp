#include "kadoka/banken_nunu/opening_bridge.hpp"

#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace kadoka::banken_nunu {
namespace {

// 定跡 TSV の区切りの文字と、項目に入れてはいけない文字（TAB・CR・LF）。
constexpr char kSeparator = '\t';
constexpr std::string_view kForbiddenChars = "\t\r\n";
constexpr std::size_t kBookFieldCount = 5;

// {
//   責務: [check_text_field: TSV の 1 項目として安全な文字列か確かめる],
//   処理: [1: 空でないことを確かめる] [2: TAB・CR・LF を含まないことを確かめる],
//   引数: [name: 項目名（エラー文に使う）] [value: 確かめる文字列],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [空、または禁止文字を含むと std::invalid_argument]
// }
void check_text_field(std::string_view name, std::string_view value) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + " が空です");
    if (value.find_first_of(kForbiddenChars) != std::string_view::npos)
        throw std::invalid_argument(std::string(name) + " にタブまたは改行は使えません");
}

// {
//   責務: [parse_finite_number: 項目を有限の小数として読む],
//   処理: [1: 項目の全体を小数として読む] [2: 読み残しと非有限の値を拒否する],
//   引数: [name: 項目名（エラー文に使う）] [text: 読む文字列],
//   戻り値: [value: 読んだ有限の小数],
//   副作用: [なし],
//   エラー: [読めない・読み残しがある・非有限の値は std::invalid_argument]
// }
double parse_finite_number(std::string_view name, std::string_view text) {
    double value = 0.0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(first, last, value);
    if (ec != std::errc{} || ptr != last || !std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " は有限の数値が必要です: " + std::string(text));
    return value;
}

// {
//   責務: [split_fields: 1 行を TAB で区切る],
//   処理: [1: TAB の位置で左から切り分ける] [2: 空の項目も数える],
//   引数: [line: 区切る行],
//   戻り値: [fields: 切り分けた項目の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string_view> split_fields(std::string_view line) {
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = line.find(kSeparator, start);
        if (pos == std::string_view::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return fields;
}

// {
//   責務: [format_fixed6: 小数を小数点以下 6 桁の文字列にする（TSV の既定の書式）],
//   処理: [1: %.6f で書式化する],
//   引数: [value: 書式化する値],
//   戻り値: [text: 小数点以下 6 桁の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_fixed6(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6f", value);
    return buffer;
}

} // namespace

// {
//   責務: [read_book_rows: 定跡 TSV を読み、行ごとの項目と数値の範囲を検査する],
//   処理: [1: 行ごとに TAB 区切りの 5 項目か確かめる] [2: 空の項目と数値の形式・範囲を検査する] [3: 行の順序は変えずに返す],
//   引数: [book: 定跡 TSV の入力ストリーム（1 行に 1 つの定跡の行）],
//   戻り値: [rows: 読んだ定跡の行の列（空の入力なら空）],
//   副作用: [入力ストリームを読み進める],
//   エラー: [項目数の誤り・空の項目・数値の不正・範囲外の値は std::invalid_argument]
// }
std::vector<OpeningBookRow> read_book_rows(std::istream& book) {
    std::vector<OpeningBookRow> rows;
    std::string line;
    while (std::getline(book, line)) {
        const auto fields = split_fields(line);
        if (fields.size() != kBookFieldCount)
            throw std::invalid_argument("定跡の行の項目数が 5 ではありません");
        OpeningBookRow row;
        row.position_id = std::string(fields[0]);
        row.sfen = std::string(fields[1]);
        row.usi = std::string(fields[2]);
        check_text_field("position_id", row.position_id);
        check_text_field("sfen", row.sfen);
        check_text_field("usi", row.usi);
        row.confidence = parse_finite_number("confidence", fields[3]);
        row.weight = parse_finite_number("weight", fields[4]);
        if (row.confidence < 0.0 || row.confidence > 1.0)
            throw std::invalid_argument("confidence は 0 以上 1 以下が必要です");
        if (row.weight < 0.0)
            throw std::invalid_argument("weight は 0 以上が必要です");
        rows.push_back(std::move(row));
    }
    return rows;
}

// {
//   責務: [build_opening_provider: 定跡の行から、USI が SFEN の局面で合法な InMemoryOpeningProvider を作る],
//   処理: [1: 同じ（局面の識別子, USI）の組が無いか確かめる] [2: 同じ局面の識別子は同じ SFEN か確かめる] [3: SFEN から局面を作り USI を合法手の中から探す] [4: 局面の識別子ごとに候補を登録する],
//   引数: [rows: 定跡の行の列],
//   戻り値: [provider: 登録済みの定跡の供給源],
//   副作用: [なし],
//   エラー: [重複・SFEN の食い違い・不正な SFEN・合法でない USI は std::invalid_argument]
// }
opening::InMemoryOpeningProvider build_opening_provider(const std::vector<OpeningBookRow>& rows) {
    std::set<std::pair<std::string, std::string>> seen_keys;
    std::map<std::string, std::string> sfen_by_position;
    std::map<std::string, std::vector<opening::OpeningCandidate>> grouped;
    for (const auto& row : rows) {
        if (!seen_keys.insert({row.position_id, row.usi}).second)
            throw std::invalid_argument("同じ（局面の識別子, USI）の組が重複しています: " + row.position_id + " " +
                                        row.usi);
        const auto known = sfen_by_position.find(row.position_id);
        if (known == sfen_by_position.end()) {
            sfen_by_position.emplace(row.position_id, row.sfen);
        } else if (known->second != row.sfen) {
            throw std::invalid_argument("同じ局面の識別子に別の SFEN があります: " + row.position_id);
        }
        // SFEN から作った局面で、USI が合法手に一致するかを検査する（合法性は C++ 側の仕事）
        const shogi::Position position = shogi::Position::from_sfen(row.sfen);
        const auto move = shogi::move_from_usi(position, row.usi);
        if (!move)
            throw std::invalid_argument("USI が SFEN の局面で合法ではありません: " + row.position_id + " " + row.usi);
        grouped[row.position_id].push_back(opening::OpeningCandidate{*move, row.confidence, row.weight});
    }
    opening::InMemoryOpeningProvider provider;
    for (auto& [position_id, candidates] : grouped)
        provider.add(position_id, std::move(candidates));
    return provider;
}

// {
//   責務: [run_opening_queries: 標準入力の局面の識別子ごとに定跡候補を書き出す（bridge の opening 動作の本体）],
//   処理: [1: 問い合わせの行を 1 行ずつ読む] [2: 空・禁止文字の行は拒否する] [3: 候補を「USI TAB 信頼度 TAB 重み」の行で書く] [4: 局面ごとに END の行で閉じる],
//   引数: [provider: 定跡の供給源] [queries: 局面の識別子を 1 行ずつ渡す入力] [out: 候補と END を書く出力],
//   戻り値: [なし],
//   副作用: [out へ書く],
//   エラー: [空・タブや CR を含む識別子、出力の書込み失敗は std::runtime_error または std::invalid_argument]
// }
void run_opening_queries(const opening::OpeningProvider& provider, std::istream& queries, std::ostream& out) {
    std::string line;
    while (std::getline(queries, line)) {
        check_text_field("position_id", line);
        for (const auto& candidate : provider.candidates(line)) {
            out << shogi::move_to_usi(candidate.move) << kSeparator << format_fixed6(candidate.confidence) << kSeparator
                << format_fixed6(candidate.weight) << '\n';
        }
        out << "END\n";
        if (!out)
            throw std::runtime_error("標準出力への書込みに失敗しました");
    }
}

} // namespace kadoka::banken_nunu
