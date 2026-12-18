/*
{
  "責務": {"kadoka_tadashi_judge": "タダシサノウタの審判。標準入力の1行1要求を、Core の合法手判定で応答する"},
  "処理": ["1行を タブ区切りで読む", "JUDGE は指し手が合法なら 1、違法・解釈不能なら 0 を返す", "LIST は合法手の USI を空白区切りで返す（評価専用）", "PLAY は合法手を1手進めた SFEN を返す（局面生成用）", "例外や不正な SFEN は ERR を返して次の行へ進む"],
  "引数": {"なし": "入力は標準入力のみ。形式は JUDGE\\t<sfen>\\t<usi>、LIST\\t<sfen>、PLAY\\t<sfen>\\t<usi>"},
  "戻り値": {"終了コード": "0（入力が尽きた時）"},
  "依存": ["kadoka_shogi_core（movegen・usi・position）"],
  "補足": ["モデルの学習経路は JUDGE の 1/0 だけを受け取り、LIST の結果を学習へ渡さない（tools/tadashi/env.py の分離）", "審判は勝敗や評価値を返さない"]
}
*/

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <exception>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;

/*
{
  "責務": {"split_tab": "1行をタブで区切った欄の一覧にする"},
  "処理": ["タブ位置で切る", "空欄も欄として残す"],
  "引数": {"line": "読んだ1行"},
  "戻り値": {"fields": "欄の配列"}
}
*/
std::vector<std::string> split_tab(const std::string& line) {
    // 欄の区切りはタブのみ（SFEN の空白を壊さないため）
    std::vector<std::string> fields;
    std::string current;
    std::istringstream stream(line);
    while (std::getline(stream, current, '\t')) {
        fields.push_back(current);
    }
    return fields;
}

/*
{
  "責務": {"judge_move": "局面と USI 指し手から、その手が合法かを 1 か 0 で返す"},
  "処理": ["SFEN を読んで局面を作る", "move_from_usi で合法手の中から一致を探す", "見つかれば 1、見つからなければ 0 を返す"],
  "引数": {"sfen": "局面の SFEN", "usi": "判定する USI の指し手"},
  "戻り値": {"bit": "合法なら 1、違法または解釈不能なら 0"},
  "エラー": {"不正なSFEN": "例外を呼び出し側の ERR 応答へ渡す"}
}
*/
int judge_move(const std::string& sfen, const std::string& usi) {
    // 合法手の中から完全一致する手を探すため、違法な手は必ず見つからない
    const Position position = Position::from_sfen(sfen);
    return kadoka::shogi::move_from_usi(position, usi).has_value() ? 1 : 0;
}

/*
{
  "責務": {"list_legal": "局面の合法手を USI の列として返す（評価専用の審判応答）"},
  "処理": ["SFEN を読んで合法手を生成する", "各手を move_to_usi で文字列にする", "空白区切りで連結する"],
  "引数": {"sfen": "局面の SFEN"},
  "戻り値": {"text": "合法手の USI を空白区切りにした文字列。合法手が無ければ空文字"}
}
*/
std::string list_legal(const std::string& sfen) {
    // 生成結果は手の順序に依存しないよう呼び出し側で整列する
    const Position position = Position::from_sfen(sfen);
    std::string text;
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        if (!text.empty()) {
            text += ' ';
        }
        text += kadoka::shogi::move_to_usi(move);
    }
    return text;
}

/*
{
  "責務": {"play_move": "合法手を1手進めた局面の SFEN を返す（局面生成用）"},
  "処理": ["SFEN を読む", "move_from_usi で合法手を探す", "after_move で進めて SFEN にする"],
  "引数": {"sfen": "進める前の局面", "usi": "進める合法手の USI"},
  "戻り値": {"sfen": "進めた後の局面の SFEN。合法手でなければ空文字"},
  "エラー": {"不正なSFEN": "例外を呼び出し側の ERR 応答へ渡す"}
}
*/
std::string play_move(const std::string& sfen, const std::string& usi) {
    // 違法な手で局面を進めないよう、合法手の一致が無ければ空文字を返す
    const Position position = Position::from_sfen(sfen);
    const auto move = kadoka::shogi::move_from_usi(position, usi);
    if (!move.has_value()) {
        return "";
    }
    return position.after_move(*move).to_sfen();
}

} // namespace

/*
{
  "責務": {"main": "標準入力の要求を1行ずつ処理し、標準出力へ応答する"},
  "処理": ["1行を読む", "タブ区切りの欄から要求の種類を決める", "JUDGE・LIST・PLAY の応答を書く", "未知の要求や例外は ERR を書く"],
  "引数": {"なし": "標準入力を読む"},
  "戻り値": {"終了コード": "0（入力が尽きた時）"}
}
*/
int main() {
    // 1行ずつ応答を書き、呼び出し側が対話的に読めるように毎回 flush する
    std::string line;
    while (std::getline(std::cin, line)) {
        // 行末の CR を取り除く（Windows 由来の入力に備える）
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto fields = split_tab(line);
        try {
            if (fields.size() == 3 && fields[0] == "JUDGE") {
                std::cout << judge_move(fields[1], fields[2]) << '\n';
            } else if (fields.size() == 2 && fields[0] == "LIST") {
                std::cout << list_legal(fields[1]) << '\n';
            } else if (fields.size() == 3 && fields[0] == "PLAY") {
                const std::string next = play_move(fields[1], fields[2]);
                std::cout << (next.empty() ? "ERR" : next) << '\n';
            } else {
                std::cout << "ERR" << '\n';
            }
        } catch (const std::exception&) {
            // 不正な SFEN など例外は、プロセスを落とさず ERR で返す
            std::cout << "ERR" << '\n';
        }
        std::cout.flush();
    }
    return 0;
}
