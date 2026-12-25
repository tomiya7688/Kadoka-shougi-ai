#include "kadoka/learned_world_model_bridge.hpp"

#include "kadoka/movegen.hpp"

namespace kadoka::shogi {

namespace {

// {
//   "責務": { "same_move": "2つの手が移動元・移動先・打ち駒・成りの全てで一致するかを判定する" },
//   "引数": { "lhs": "比較する手", "rhs": "比較する手" },
//   "戻り値": { "same": "4項目すべてが一致すれば true" }
// }
bool same_move(const Move& lhs, const Move& rhs) {
    // 移動元は打ち駒の場合に空になるため、optional のまま比べる
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece &&
           lhs.promote == rhs.promote;
}

} // namespace

// {
//   "責務": { "is_full_engine_legal_move": "学習モデルが返した手を Full Engine の合法手と照合する" },
//   "処理": [ "合法手を生成し、同一の手があるかを順に調べる" ],
//   "引数": { "position": "実局面", "candidate": "候補手" },
//   "戻り値": { "legal": "合法手に含まれれば true" }
// }
bool is_full_engine_legal_move(const Position& position, const Move& candidate) {
    // 合法手の生成は局面だけに依存するため、結果を比べるだけで局面は変えない
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, candidate)) {
            return true;
        }
    }
    return false;
}

} // namespace kadoka::shogi
