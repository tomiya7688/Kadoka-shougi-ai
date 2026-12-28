#include "kadoka/tsumero/core_adapter.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/impasse.hpp"
#include "kadoka/movegen.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::tsumero {

/*
{
  "責務": "手番だけを相手に渡した想定の局面を作る",
  "処理": ["SFEN の手番欄を反転し、手数を1増やして読み直す（Core に専用の操作を足さない）"],
  "引数": { "position": "手番側が王手されていない局面" },
  "戻り値": "想定手番の局面",
  "エラー": "手番側が王手されている時は std::invalid_argument を投げる"
}
*/
shogi::Position virtual_pass(const shogi::Position& position) {
    if (shogi::is_in_check(position, position.side_to_move())) {
        throw std::invalid_argument("王手されている局面では手番を渡せません");
    }
    const std::string sfen = position.to_sfen();
    const auto side = sfen.find(' ') + 1;
    const auto hands = sfen.find(' ', side) + 1;
    const auto ply = sfen.find(' ', hands) + 1;
    std::string passed = sfen.substr(0, ply) + std::to_string(position.ply() + 1U);
    passed[side] = position.side_to_move() == shogi::Color::Black ? 'w' : 'b';
    return shogi::Position::from_sfen(passed);
}

/*
{
  "責務": "Core の局面と着手を使う TacticalPort を作る",
  "戻り値": "局面の口"
}
*/
TacticalPort<shogi::Position, shogi::Move> make_core_port() {
    TacticalPort<shogi::Position, shogi::Move> port;
    port.legal_moves = [](const shogi::Position& p) { return shogi::generate_legal_moves(p); };
    port.apply = [](const shogi::Position& p, const shogi::Move& m) { return p.after_move(m); };
    port.can_pass = [](const shogi::Position& p) { return !shogi::is_in_check(p, p.side_to_move()); };
    port.pass_turn = [](const shogi::Position& p) { return virtual_pass(p); };
    port.can_declare_win = [](const shogi::Position& p) {
        return shogi::adjudicate_entering_king_declaration(p, p.side_to_move()).verdict ==
               shogi::EnteringKingDeclarationVerdict::Win;
    };
    return port;
}

} /* namespace kadoka::tsumero */
