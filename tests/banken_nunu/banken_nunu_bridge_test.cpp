#include "kadoka/banken_nunu/opening_bridge.hpp"

#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::banken_nunu::build_opening_provider;
using kadoka::banken_nunu::OpeningBookRow;
using kadoka::banken_nunu::read_book_rows;
using kadoka::banken_nunu::run_opening_queries;

// 平手の初期局面（先手番）。7g7f・2g2f が合法で、7g7e は合法でない。
const std::string kStartposSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_throw: 処理が指定の例外を送出することを確かめる],
//   処理: [1: 処理を実行する] [2: 例外が出なければ失敗にする],
//   引数: [action: 検査する処理] [message: 失敗理由],
//   戻り値: [],
//   副作用: [action を 1 回実行する],
//   エラー: [例外が出なければruntime_error]
// }
void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [parse_book: 文字列の定跡 TSV を行の列へ読む],
//   処理: [1: 文字列を入力ストリームにする] [2: read_book_rows で読む],
//   引数: [text: 定跡 TSV の本文],
//   戻り値: [rows: 読んだ定跡の行の列],
//   副作用: [なし],
//   エラー: [不正な本文は std::invalid_argument]
// }
std::vector<OpeningBookRow> parse_book(const std::string& text) {
    std::istringstream input(text);
    return read_book_rows(input);
}

// {
//   責務: [run_queries: 定跡 TSV と問い合わせの文字列から、bridge の出力を得る],
//   処理: [1: 定跡を読み、供給源を作る] [2: 問い合わせを処理して出力を文字列で返す],
//   引数: [book_text: 定跡 TSV の本文] [queries: 局面の識別子を改行で区切った文字列],
//   戻り値: [output: bridge の標準出力の全文],
//   副作用: [なし],
//   エラー: [定跡や問い合わせが不正なら例外を送出する]
// }
std::string run_queries(const std::string& book_text, const std::string& queries) {
    const auto provider = build_opening_provider(parse_book(book_text));
    std::istringstream query_input(queries);
    std::ostringstream output;
    run_opening_queries(provider, query_input, output);
    return output.str();
}

// {
//   責務: [book_line: 定跡 TSV の 1 行を作る],
//   処理: [1: 項目を TAB で連結し、改行で終える],
//   引数: [position_id: 局面の識別子] [sfen: SFEN] [usi: USI] [confidence: 信頼度の文字列] [weight: 重みの文字列],
//   戻り値: [line: TSV の 1 行],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string book_line(const std::string& position_id, const std::string& sfen, const std::string& usi,
                      const std::string& confidence, const std::string& weight) {
    return position_id + "\t" + sfen + "\t" + usi + "\t" + confidence + "\t" + weight + "\n";
}

// {
//   責務: [test_valid_book_answers_candidates: 合法な定跡が局面ごとの候補と END で返ることを検査する],
//   処理: [1: 2 つの候補を含む定跡を読む] [2: 登録した局面と未登録の局面を問い合わせる] [3: 出力の行を検査する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_valid_book_answers_candidates() {
    const std::string book = book_line("startpos", kStartposSfen, "7g7f", "0.800000", "3.000000") +
                             book_line("startpos", kStartposSfen, "2g2f", "0.200000", "1.500000");
    const std::string output = run_queries(book, "startpos\nunknown\n");
    const std::string expected = "7g7f\t0.800000\t3.000000\n2g2f\t0.200000\t1.500000\nEND\nEND\n";
    require(output == expected, "正しい定跡の候補と END が返りません: " + output);
}

// {
//   責務: [test_empty_book_answers_end_only: 空の定跡では全ての問い合わせが空の候補と END になることを検査する],
//   処理: [1: 空の定跡で 2 つの局面を問い合わせる] [2: END だけが 2 回出ることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_empty_book_answers_end_only() {
    const std::string output = run_queries("", "a\nb\n");
    require(output == "END\nEND\n", "空の定跡で END だけが返りません: " + output);
}

// {
//   責務: [test_illegal_usi_is_rejected: SFEN の局面で合法でない USI を拒否することを検査する],
//   処理: [1: 7g7e（歩の 2 マス移動）を含む定跡を読む] [2: 供給源の作成が失敗することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_illegal_usi_is_rejected() {
    const std::string book = book_line("startpos", kStartposSfen, "7g7e", "0.500000", "1.000000");
    expect_throw([&] { build_opening_provider(parse_book(book)); }, "合法でない USI を拒否していません");
}

// {
//   責務: [test_invalid_sfen_is_rejected: 解釈できない SFEN を拒否することを検査する],
//   処理: [1: 壊れた SFEN の定跡を読む] [2: 供給源の作成が失敗することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_invalid_sfen_is_rejected() {
    const std::string book = book_line("bad", "not a sfen", "7g7f", "0.500000", "1.000000");
    expect_throw([&] { build_opening_provider(parse_book(book)); }, "壊れた SFEN を拒否していません");
}

// {
//   責務: [test_duplicate_key_is_rejected: 同じ（局面の識別子, USI）の組の重複を拒否することを検査する],
//   処理: [1: 同じ組を 2 行含む定跡を読む] [2: 供給源の作成が失敗することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_duplicate_key_is_rejected() {
    const std::string book = book_line("startpos", kStartposSfen, "7g7f", "0.500000", "1.000000") +
                             book_line("startpos", kStartposSfen, "7g7f", "0.600000", "2.000000");
    expect_throw([&] { build_opening_provider(parse_book(book)); }, "重複した組を拒否していません");
}

// {
//   責務: [test_conflicting_sfen_is_rejected: 同じ局面の識別子に別の SFEN があることを拒否することを検査する],
//   処理: [1: 同じ識別子で SFEN が違う 2 行を読む] [2: 供給源の作成が失敗することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_conflicting_sfen_is_rejected() {
    const std::string other_sfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";
    const std::string book = book_line("same", kStartposSfen, "7g7f", "0.500000", "1.000000") +
                             book_line("same", other_sfen, "3c3d", "0.500000", "1.000000");
    expect_throw([&] { build_opening_provider(parse_book(book)); }, "同じ識別子の SFEN の食い違いを拒否していません");
}

// {
//   責務: [test_invalid_rows_are_rejected: 項目数・空の項目・数値の誤り・範囲外の値を拒否することを検査する],
//   処理: [1: 誤った行の一覧を順に読む] [2: 読み込みの段階で失敗することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_invalid_rows_are_rejected() {
    const std::vector<std::string> bad_books = {
        "startpos\t" + kStartposSfen + "\t7g7f\t0.5\n",              // 項目数が 4
        "\t" + kStartposSfen + "\t7g7f\t0.5\t1.0\n",                 // 空の識別子
        "startpos\t" + kStartposSfen + "\t7g7f\t0.5\t1.0\textra\n",  // 項目数が 6
        book_line("startpos", kStartposSfen, "7g7f", "1.5", "1.0"),  // 信頼度が 1 を超える
        book_line("startpos", kStartposSfen, "7g7f", "-0.1", "1.0"), // 信頼度が負
        book_line("startpos", kStartposSfen, "7g7f", "nan", "1.0"),  // 非有限の信頼度
        book_line("startpos", kStartposSfen, "7g7f", "0.5", "-1.0"), // 重みが負
        book_line("startpos", kStartposSfen, "7g7f", "abc", "1.0"),  // 数値でない信頼度
    };
    for (const auto& book : bad_books) {
        expect_throw([&] { parse_book(book); }, "不正な定跡の行を拒否していません: " + book);
    }
}

// {
//   責務: [test_invalid_query_is_rejected: 空の局面の識別子を拒否することを検査する],
//   処理: [1: 空の行を含む問い合わせを処理する] [2: 失敗することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_invalid_query_is_rejected() {
    const std::string book = book_line("startpos", kStartposSfen, "7g7f", "0.500000", "1.000000");
    expect_throw([&] { run_queries(book, "\n"); }, "空の局面の識別子を拒否していません");
}

} // namespace

// {
//   責務: [main: banken_nunu_bridge の定跡の検査（読込・合法性・問い合わせ）を順に実行する],
//   処理: [1: 各検査を実行する] [2: 失敗した検査の理由を標準エラーへ書く],
//   引数: [],
//   戻り値: [exit_code: 全て成功なら 0、失敗なら 1],
//   副作用: [標準出力と標準エラーへ書く],
//   エラー: [検査の失敗は 1 を返す]
// }
int main() {
    try {
        test_valid_book_answers_candidates();
        test_empty_book_answers_end_only();
        test_illegal_usi_is_rejected();
        test_invalid_sfen_is_rejected();
        test_duplicate_key_is_rejected();
        test_conflicting_sfen_is_rejected();
        test_invalid_rows_are_rejected();
        test_invalid_query_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << "banken_nunu_bridge_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "banken_nunu_bridge_test: OK\n";
    return 0;
}
