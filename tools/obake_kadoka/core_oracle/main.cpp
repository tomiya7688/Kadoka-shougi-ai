#include "kadoka/judge.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <exception>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::GameJudge;
using kadoka::shogi::JudgeResult;
using kadoka::shogi::JudgeStatus;
using kadoka::shogi::Position;

/*
{
  "責務": { "status_name": "終局判定の分類を、かどか側 Python が読む英字の名前へ変える" },
  "引数": { "status": "JudgeStatus" },
  "戻り値": { "name": "分類名" }
}
*/
const char* status_name(JudgeStatus status) {
    switch (status) {
    case JudgeStatus::Ongoing:
        return "ongoing";
    case JudgeStatus::Checkmate:
        return "checkmate";
    case JudgeStatus::NoLegalMoves:
        return "no_legal_moves";
    case JudgeStatus::RepetitionDraw:
        return "repetition";
    case JudgeStatus::PerpetualCheckLoss:
        return "perpetual_check";
    case JudgeStatus::Resignation:
        return "resignation";
    case JudgeStatus::ImpasseReplay:
        return "impasse_replay";
    case JudgeStatus::DeclarationWin:
        return "declaration_win";
    case JudgeStatus::DeclarationLoss:
        return "declaration_loss";
    }
    return "unknown";
}

/*
{
  "責務": { "format_outcome": "終局判定を 1 行の文字列にする" },
  "処理": ["継続中は ongoing", "勝者がいれば black_win / white_win と理由", "勝者がいなければ draw と理由"],
  "引数": { "result": "JudgeResult" },
  "戻り値": { "line": "例: black_win checkmate" }
}
*/
std::string format_outcome(const JudgeResult& result) {
    if (result.status == JudgeStatus::Ongoing)
        return "ongoing";
    if (result.winner.has_value()) {
        return std::string(*result.winner == Color::Black ? "black_win " : "white_win ") + status_name(result.status);
    }
    return std::string("draw ") + status_name(result.status);
}

} // namespace

/*
{
  "責務": { "main": "かどかの Python 側へ Core の GameJudge を行単位の問い合わせで提供する" },
  "処理": ["標準入力の 1 行を 1 コマンドとして読む", "at / legal / judge / apply / outcome / quit に答える", "履歴は GameJudge が持ち、千日手・連続王手・持将棋を判定する"],
  "戻り値": { "code": "常に 0" },
  "補足": ["at <sfen> は現局面と同じなら履歴を保ち、違えば履歴を捨てて開始局面にする", "不正な入力は error で始まる行を返し、局面は変えない"]
}
*/
int main() {
    std::ios::sync_with_stdio(false);
    auto judge = std::make_unique<GameJudge>();
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string cmd;
        in >> cmd;
        try {
            if (cmd == "quit") {
                break;
            } else if (cmd == "at") {
                std::string sfen;
                std::getline(in >> std::ws, sfen);
                if (judge->current().to_sfen() != sfen)
                    judge = std::make_unique<GameJudge>(Position::from_sfen(sfen));
                std::cout << "ok\n";
            } else if (cmd == "legal") {
                std::string out;
                for (const auto& move : judge->legal_moves()) {
                    if (!out.empty())
                        out += ' ';
                    out += kadoka::shogi::move_to_usi(move);
                }
                std::cout << out << "\n";
            } else if (cmd == "judge") {
                std::string usi;
                in >> usi;
                const bool ongoing = judge->judge().status == JudgeStatus::Ongoing;
                const bool legal = ongoing && kadoka::shogi::move_from_usi(judge->current(), usi).has_value();
                std::cout << (legal ? "legal" : "illegal") << "\n";
            } else if (cmd == "apply") {
                std::string usi;
                in >> usi;
                const auto move = judge->judge().status == JudgeStatus::Ongoing
                                      ? kadoka::shogi::move_from_usi(judge->current(), usi)
                                      : std::nullopt;
                if (!move) {
                    std::cout << "illegal\n";
                } else {
                    judge->apply(*move);
                    std::cout << "ok " << judge->current().to_sfen() << "\n";
                }
            } else if (cmd == "outcome") {
                std::cout << format_outcome(judge->judge()) << "\n";
            } else {
                std::cout << "error unknown command\n";
            }
        } catch (const std::exception& e) {
            std::cout << "error " << e.what() << "\n";
        }
        std::cout.flush();
    }
    return 0;
}
