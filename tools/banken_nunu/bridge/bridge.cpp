// {
//   責務: [kadoka_banken_nunu_bridge: 番犬ヌーヌーの定跡候補（OpeningProvider）と合法手の適用をTSVで受け渡す外部コマンド（#509）],
//   依存: [kadoka_shogi_core（Position・USI）] [kadoka_shogi_opening_provider（InMemoryOpeningProvider）]
// }

#include "kadoka/opening/opening_provider.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <charconv>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

using kadoka::opening::InMemoryOpeningProvider;
using kadoka::opening::OpeningCandidate;
using kadoka::opening::OpeningProvider;
using kadoka::shogi::Position;

// 定跡の行の項目数（局面の識別子・SFEN・USI・信頼度・重み）。
constexpr std::size_t kBookFieldCount = 5;

// 行の項目を TAB で分ける。空の項目も残す。
// {
//   責務: [split_tab: 1行をTABで分け、空の項目も含めた列にする],
//   処理: [1: 先頭から TAB の位置で切る] [2: 末尾の項目も加える],
//   引数: [line: 分ける行],
//   戻り値: [fields: 項目の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split_tab(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        const auto pos = line.find('\t', start);
        if (pos == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return fields;
}

// 信頼度・重みの文字列を有限の実数にする。範囲の検査は登録時に行う。
// {
//   責務: [parse_finite_double: 項目の文字列を全体を使い切る実数にする],
//   処理: [1: 文字列全体を実数として読む] [2: 途中で止まる・余りがあれば失敗する] [3: 非有限値は後段の検査へ渡す],
//   引数: [text: 項目の文字列] [field: 失敗時に示す項目名],
//   戻り値: [value: 読んだ実数],
//   副作用: [なし],
//   エラー: [実数として読めなければinvalid_argument]
// }
double parse_finite_double(const std::string& text, const std::string& field) {
    double value = 0.0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc{} || result.ptr != last || text.empty())
        throw std::invalid_argument(field + "は実数である必要があります: " + text);
    return value;
}

// 実数を、読み直すと同じ値になる最短の文字列にする。
// {
//   責務: [format_double: 実数を往復して同じ値に戻る文字列にする],
//   処理: [1: 最短の往復表現で文字列にする],
//   引数: [value: 変換する実数],
//   戻り値: [text: 変換した文字列],
//   副作用: [なし],
//   エラー: [変換用の領域が足りなければ例外を送出する]
// }
std::string format_double(double value) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc{})
        throw std::runtime_error("実数の文字列化に失敗しました");
    return std::string(buffer, result.ptr);
}

// 定跡TSVの1行を検査した結果（局面の識別子・SFEN・候補）。
// {
//   責務: [BookLine: 定跡の1行を検査した結果を組にする],
//   フィールド: [key: 局面の識別子] [sfen: 局面のSFEN] [candidate: 候補手・信頼度・重み]
// }
struct BookLine {
    std::string key;
    std::string sfen;
    OpeningCandidate candidate;
};

// 定跡TSVの1行を検査し、候補手と局面の SFEN にする。
// {
//   責務: [parse_book_line: 定跡の1行を検査して局面の識別子・SFEN・候補にする],
//   処理: [1: 項目数を確かめる] [2: 局面の識別子が空でないか確かめる] [3: SFEN で局面を作る] [4: USI が合法手か確かめる] [5: 信頼度と重みを実数にする],
//   引数: [line: TSVの1行] [line_no: 行番号（エラー表示用）],
//   戻り値: [parsed: 検査済みの1行],
//   副作用: [なし],
//   エラー: [形式・SFEN・合法性の不備は runtime_error か invalid_argument を送出する]
// }
BookLine parse_book_line(const std::string& line, std::size_t line_no) {
    const auto fields = split_tab(line);
    if (fields.size() != kBookFieldCount)
        throw std::runtime_error("定跡の" + std::to_string(line_no) +
                                 "行目: 項目は5個（局面の識別子・SFEN・USI・信頼度・重み）である必要があります");
    const auto& key = fields[0];
    const auto& sfen = fields[1];
    const auto& usi = fields[2];
    if (key.empty())
        throw std::runtime_error("定跡の" + std::to_string(line_no) + "行目: 局面の識別子が空です");

    const Position position = Position::from_sfen(sfen);
    const auto move = kadoka::shogi::move_from_usi(position, usi);
    if (!move)
        throw std::runtime_error("定跡の" + std::to_string(line_no) +
                                 "行目: USI が SFEN の局面の合法手ではありません: " + usi);

    OpeningCandidate candidate;
    candidate.move = *move;
    candidate.confidence = parse_finite_double(fields[3], "信頼度");
    candidate.weight = parse_finite_double(fields[4], "重み");
    if (!std::isfinite(candidate.confidence) || candidate.confidence < 0.0 || candidate.confidence > 1.0)
        throw std::runtime_error("定跡の" + std::to_string(line_no) +
                                 "行目: 信頼度は0以上1以下の有限値である必要があります");
    if (!std::isfinite(candidate.weight) || candidate.weight < 0.0)
        throw std::runtime_error("定跡の" + std::to_string(line_no) + "行目: 重みは0以上の有限値である必要があります");
    return BookLine{key, sfen, candidate};
}

// 定跡TSVを読み、局面ごとの候補を持つ OpeningProvider を作る。
// {
//   責務: [build_opening_provider: 定跡TSVから OpeningProvider を作る],
//   処理: [1: 行ごとに検査して局面ごとにまとめる] [2: 同じ局面は SFEN が一致することを確かめる] [3: 同じ手の重複を拒否する] [4: 局面ごとに provider へ登録する],
//   引数: [book: 定跡TSVの入力ストリーム],
//   戻り値: [provider: 局面の識別子から候補を返す供給源],
//   副作用: [なし],
//   エラー: [1行でも不備があれば例外を送出する（部分的な供給源は返さない）]
// }
InMemoryOpeningProvider build_opening_provider(std::istream& book) {
    struct PositionEntry {
        std::string sfen;
        std::vector<OpeningCandidate> candidates;
    };
    std::map<std::string, PositionEntry> table;

    std::string line;
    std::size_t line_no = 0;
    while (std::getline(book, line)) {
        ++line_no;
        const BookLine parsed = parse_book_line(line, line_no);
        auto& entry = table[parsed.key];
        if (entry.candidates.empty()) {
            entry.sfen = parsed.sfen;
        } else if (entry.sfen != parsed.sfen) {
            throw std::runtime_error("定跡の" + std::to_string(line_no) +
                                     "行目: 同じ局面の識別子に別の SFEN があります");
        }
        for (const auto& existing : entry.candidates) {
            if (kadoka::shogi::move_to_usi(existing.move) == kadoka::shogi::move_to_usi(parsed.candidate.move))
                throw std::runtime_error("定跡の" + std::to_string(line_no) + "行目: 同じ局面に同じ手が重複しています");
        }
        entry.candidates.push_back(parsed.candidate);
    }

    InMemoryOpeningProvider provider;
    for (auto& [key, entry] : table)
        provider.add(key, std::move(entry.candidates));
    return provider;
}

// 標準入力の局面の識別子ごとに候補を返す。
// {
//   責務: [answer_opening_queries: 局面の識別子の行ごとに候補の行を返し、END で区切る],
//   処理: [1: 入力の各行を局面の識別子として定跡を探す] [2: 候補を「USI TAB 信頼度 TAB 重み」で出す] [3: 候補の後に END を出して流す],
//   引数: [in: 局面の識別子の入力] [out: 候補の出力] [provider: 定跡の供給源],
//   戻り値: [],
//   副作用: [outへ出力し、1問い合わせごとに流す],
//   エラー: [空の識別子は runtime_error を送出する]
// }
void answer_opening_queries(std::istream& in, std::ostream& out, const OpeningProvider& provider) {
    std::string key;
    while (std::getline(in, key)) {
        if (key.empty())
            throw std::runtime_error("局面の識別子が空です");
        for (const auto& candidate : provider.candidates(key)) {
            out << kadoka::shogi::move_to_usi(candidate.move) << '\t' << format_double(candidate.confidence) << '\t'
                << format_double(candidate.weight) << '\n';
        }
        out << "END\n" << std::flush;
    }
}

// 標準入力の「SFEN TAB USI」の行ごとに、合法手を適用した後の SFEN を返す。
// {
//   責務: [answer_apply_requests: 局面と着手の行ごとに、合法手を適用した後の SFEN を1行で返す],
//   処理: [1: 行を TAB で SFEN と USI に分ける] [2: SFEN で局面を作る] [3: USI が合法手か確かめる] [4: 適用後の SFEN を出して流す],
//   引数: [in: 「SFEN TAB USI」の行の入力] [out: 適用後の SFEN の出力],
//   戻り値: [],
//   副作用: [outへ出力し、1行ごとに流す],
//   エラー: [項目数の誤り・不正な SFEN・合法でない手は例外を送出する]
// }
void answer_apply_requests(std::istream& in, std::ostream& out) {
    std::string line;
    while (std::getline(in, line)) {
        const auto fields = split_tab(line);
        if (fields.size() != 2)
            throw std::runtime_error("適用の行は2項目（SFEN・USI）である必要があります");
        const Position position = Position::from_sfen(fields[0]);
        const auto move = kadoka::shogi::move_from_usi(position, fields[1]);
        if (!move)
            throw std::runtime_error("USI が SFEN の局面の合法手ではありません: " + fields[1]);
        out << position.after_move(*move).to_sfen() << '\n' << std::flush;
    }
}

} // namespace

// {
//   責務: [main: 引数を解釈し、opening または apply の動作で標準入力の問い合わせに答える],
//   処理: [1: apply なら局面と着手の行に答える] [2: opening なら定跡TSVから供給源を作る] [3: 標準入力の問い合わせに答える],
//   引数: [argc: 引数の数] [argv: 引数（apply、または opening と定跡TSVのパス）],
//   戻り値: [終了コード: 成功なら0、失敗なら1],
//   副作用: [標準入力を読み、標準出力へ書き、失敗は標準エラーへ書く],
//   エラー: [失敗は標準エラーに理由を出し、終了コード1で返す]
// }
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "apply") {
            answer_apply_requests(std::cin, std::cout);
            return 0;
        }
        if (argc != 3 || std::string_view(argv[1]) != "opening") {
            std::cerr << "使い方: kadoka_banken_nunu_bridge opening <book.tsv> | apply\n";
            return 1;
        }
        std::ifstream book(argv[2]);
        if (!book) {
            std::cerr << "定跡ファイルを開けません: " << argv[2] << '\n';
            return 1;
        }
        const InMemoryOpeningProvider provider = build_opening_provider(book);
        answer_opening_queries(std::cin, std::cout, provider);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "kadoka_banken_nunu_bridge: " << error.what() << '\n';
        return 1;
    }
}
