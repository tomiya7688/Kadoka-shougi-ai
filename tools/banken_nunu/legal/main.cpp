#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/*
{
  "責務": { "apply_position_tokens": "USI の position コマンドの語（startpos か sfen と、続く moves）から局面を作る" },
  "処理": [
    "先頭語が startpos なら平手の初期局面を作る",
    "先頭語が sfen なら moves の前までを SFEN として読む",
    "moves の各手を move_from_usi で合法手に変換して順に適用する",
    "途中で不正な手があれば例外を投げ、局面は返さない"
  ],
  "引数": { "tokens": "position コマンドの後ろの語の列（startpos・sfen で始まる）" },
  "戻り値": { "position": "指し手を適用した後の局面" },
  "エラー": {
    "不正な形式": "startpos・sfen の指定が無い、または sfen が読めない（std::invalid_argument）",
    "不正な手": "moves の中に合法手でない手がある（std::invalid_argument）"
  }
}
*/
kadoka::shogi::Position apply_position_tokens(const std::vector<std::string>& tokens) {
    using kadoka::shogi::Position;

    if (tokens.empty()) {
        throw std::invalid_argument("startpos か sfen を指定してください");
    }

    // 初期局面の指定を読み、moves の前までを集める。
    std::size_t index = 1;
    Position current = Position::startpos();
    if (tokens[0] == "sfen") {
        std::string sfen;
        while (index < tokens.size() && tokens[index] != "moves") {
            if (!sfen.empty()) {
                sfen += ' ';
            }
            sfen += tokens[index];
            ++index;
        }
        current = Position::from_sfen(sfen);
    } else if (tokens[0] != "startpos") {
        throw std::invalid_argument("startpos か sfen で始めてください");
    }

    // moves の列を順に適用する。不正な手は例外にして、部分的な結果を返さない。
    if (index < tokens.size()) {
        if (tokens[index] != "moves") {
            throw std::invalid_argument("moves の前に余分な語があります: " + tokens[index]);
        }
        for (std::size_t i = index + 1; i < tokens.size(); ++i) {
            const auto move = kadoka::shogi::move_from_usi(current, tokens[i]);
            if (!move) {
                throw std::invalid_argument("合法でない手です: " + tokens[i]);
            }
            current = current.after_move(*move);
        }
    }
    return current;
}

} // namespace

/*
{
  "責務": { "main": "USI の position 語を引数で受け、局面の SFEN と合法手の一覧を 1 行で出す" },
  "処理": [
    "引数が無ければ使い方を標準エラーへ出して 2 を返す",
    "引数の語から局面を作る（apply_position_tokens）",
    "SFEN・タブ・合法手を空白区切りで 1 行に並べて標準出力へ出す",
    "局面が不正なら標準エラーへ 1 行出して 1 を返す"
  ],
  "引数": { "argc・argv": "argv[1] 以降が position の後ろの語（例: startpos moves 7g7f）" },
  "戻り値": { "exit_code": "正常終了は 0、使い方の誤りは 2、局面の誤りは 1" },
  "副作用": { "標準出力": "成功時だけ 1 行を出す（形式: SFEN TAB 合法手を空白区切り。合法手が無い時は TAB の後が空）" },
  "エラー": { "局面の誤り": "不正な形式・不正な手は標準エラーへ報告し、標準出力は空のまま終了コード 1" }
}
*/
int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "使い方: kadoka_banken_nunu_legal startpos|sfen ... [moves ...]\n";
        return 2;
    }
    const std::vector<std::string> tokens(argv + 1, argv + argc);
    try {
        const kadoka::shogi::Position position = apply_position_tokens(tokens);
        std::string line = position.to_sfen();
        line += '\t';
        bool first = true;
        for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(position)) {
            if (!first) {
                line += ' ';
            }
            line += kadoka::shogi::move_to_usi(move);
            first = false;
        }
        std::cout << line << '\n';
    } catch (const std::exception& error) {
        std::cerr << "局面が不正です: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
