// {
//   責務: [position_metrics: 標準入力の SFEN 1行から、駒損（material）または玉の周囲の利き数（king_safety）を整数1つで標準出力に返す],
//   引数: [--term material | --term king_safety（必須）],
//   戻り値: [終了コード 0（成功）・1（引数不正または局面が読めない）],
//   依存: [kadoka_shogi_alpha_beta（MaterialTerm を再利用）] [kadoka_shogi_core（is_square_attacked で利きを判定）],
//   補足: [king_safety は評価関数に依存しない固定の定義。手番側の玉の周囲8マスのうち相手の駒が利いているマス数（0〜8）。material は手番側の視点。指した側の視点への変換は呼び出し側で行う]
// }

#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/attack.hpp"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using kadoka::alpha_beta::MaterialTerm;
using kadoka::shogi::Color;
using kadoka::shogi::is_square_attacked;
using kadoka::shogi::opposite;
using kadoka::shogi::Piece;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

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
//   責務: [find_king: 指定した色の玉の位置を盤上から探す],
//   引数: [position: 対象の局面（変更しない）] [color: 探す玉の色],
//   戻り値: [square: 玉の位置。盤上に無ければ empty],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<Square> find_king(const Position& position, Color color) {
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square square{file, rank};
            const Piece piece = position.at(square);
            if (piece.type == PieceType::King && piece.color == color)
                return square;
        }
    }
    return std::nullopt;
}

// {
//   責務: [count_king_neighbors_attacked: 手番側の玉の周囲8マスのうち、相手の駒が利いているマス数を数える],
//   引数: [position: 対象の局面（変更しない）],
//   戻り値: [count: 0〜8 の整数。1マスに複数の利きがあっても1と数える],
//   副作用: [なし],
//   エラー: [手番側の玉が盤上に無い場合は std::runtime_error を送出する]
// }
int count_king_neighbors_attacked(const Position& position) {
    const Color own = position.side_to_move();
    const Color enemy = opposite(own);
    const std::optional<Square> king = find_king(position, own);
    if (!king)
        throw std::runtime_error("手番側の玉が盤上にありません");

    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0)
                continue;
            // 盤の外に出るマスは数えない。
            const int file = static_cast<int>(king->file) + df;
            const int rank = static_cast<int>(king->rank) + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9)
                continue;
            const Square neighbor{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            if (is_square_attacked(position, neighbor, enemy))
                ++count;
        }
    }
    return count;
}

// {
//   責務: [evaluate_term: 項目名に対応する値を局面から求める],
//   引数: [name: 項目名（material または king_safety）] [position: 対象の局面],
//   戻り値: [value: 項目の値],
//   副作用: [なし],
//   エラー: [未知の項目名は std::invalid_argument を送出する。玉が無い局面は std::runtime_error を送出する]
// }
int evaluate_term(std::string_view name, const Position& position) {
    if (name == "material")
        return MaterialTerm{}.evaluate(position);
    if (name == "king_safety")
        return count_king_neighbors_attacked(position);
    throw std::invalid_argument("未知の項目名です");
}

// {
//   責務: [run: 引数と標準入力を読み、評価値を標準出力に書く],
//   引数: [argc: 引数の個数] [argv: 引数の配列（--term の値を含む）],
//   戻り値: [exit_code: 成功なら0、失敗なら1],
//   副作用: [標準入力を1行読む。標準出力・標準エラーへ書く],
//   エラー: [引数不正・SFEN の解析失敗・玉が無い局面は標準エラーに理由を書き1を返す]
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

    if (term_name != "material" && term_name != "king_safety") {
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

    try {
        std::cout << evaluate_term(term_name, position) << "\n";
    } catch (const std::exception& error) {
        std::cerr << "局面を評価できません: " << error.what() << "\n";
        return 1;
    }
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
