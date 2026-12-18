// {
//   責務: [position_metrics: 標準入力の SFEN 1行から、駒損（material）または玉の安全度（king_safety）を整数1つで標準出力に返す],
//   引数: [--term material | --term king_safety（必須）],
//   戻り値: [終了コード 0（成功）・1（引数不正または局面が読めない）],
//   依存: [kadoka_shogi_alpha_beta（MaterialTerm・KingSafetyTerm を再利用）],
//   補足: [値は局面の手番側の視点。指した側の視点への変換は呼び出し側で行う]
// }

#include "kadoka/alpha_beta/evaluation_terms.hpp"

#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

namespace {

using kadoka::alpha_beta::Evaluator;
using kadoka::alpha_beta::KingSafetyTerm;
using kadoka::alpha_beta::MaterialTerm;
using kadoka::shogi::Position;

// {
//   責務: [make_term: 項目名に対応する評価器を作る],
//   引数: [name: 項目名（material または king_safety）],
//   戻り値: [term: 評価器。未知の項目名なら null],
//   副作用: [なし],
//   エラー: [なし]
// }
std::unique_ptr<Evaluator> make_term(std::string_view name) {
    if (name == "material")
        return std::make_unique<MaterialTerm>();
    if (name == "king_safety")
        return std::make_unique<KingSafetyTerm>();
    return nullptr;
}

// {
//   責務: [trim: 行の前後の空白と改行を取り除く],
//   引数: [text: 対象の文字列],
//   戻り値: [trimmed: 前後の空白を除いた文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string trim(const std::string& text) {
    const char* spaces = " \t\r\n";
    const std::size_t first = text.find_first_not_of(spaces);
    if (first == std::string::npos)
        return "";
    const std::size_t last = text.find_last_not_of(spaces);
    return text.substr(first, last - first + 1);
}

// {
//   責務: [run: 引数と標準入力を読み、評価値を標準出力に書く],
//   引数: [argc: 引数の個数] [argv: 引数の配列（--term の値を含む）],
//   戻り値: [exit_code: 成功なら0、失敗なら1],
//   副作用: [標準入力を1行読む。標準出力・標準エラーへ書く],
//   エラー: [引数不正・SFEN の解析失敗は標準エラーに理由を書き1を返す]
// }
int run(int argc, char* argv[]) {
    std::string term_name;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--term" && i + 1 < argc) {
            term_name = argv[++i];
        } else {
            std::cerr << "不正な引数です: " << arg << "\n"
                      << "使い方: position_metrics --term material|king_safety < sfen\n";
            return 1;
        }
    }

    std::unique_ptr<Evaluator> term = make_term(term_name);
    if (!term) {
        std::cerr << "--term は material か king_safety を指定してください\n";
        return 1;
    }

    std::string line;
    if (!std::getline(std::cin, line)) {
        std::cerr << "標準入力に SFEN がありません\n";
        return 1;
    }

    Position position = Position::startpos();
    try {
        position = Position::from_sfen(trim(line));
    } catch (const std::exception& error) {
        std::cerr << "局面を読めません: " << error.what() << "\n";
        return 1;
    }

    std::cout << term->evaluate(position) << "\n";
    return 0;
}

} // namespace

// {
//   責務: [main: run へ引数を渡し、終了コードを返す],
//   引数: [argc: 引数の個数] [argv: 引数の配列],
//   戻り値: [exit_code: run の結果],
//   副作用: [標準入出力を使う],
//   エラー: [run の例外は標準エラーに書き1を返す]
// }
int main(int argc, char* argv[]) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "内部エラー: " << error.what() << "\n";
        return 1;
    }
}
