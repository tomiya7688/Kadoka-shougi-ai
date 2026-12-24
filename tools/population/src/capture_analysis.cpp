#include "kadoka/population/capture_analysis.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/population/population.hpp"

#include <stdexcept>
#include <vector>

namespace kadoka::population {

namespace {

/* {
  "責務": "same_move: 2つの着手が同じ手かを比べる",
  "処理": ["1: 移動元（打ちは空）、行き先、打つ駒、成りを比べる"],
  "引数": {"left": "比べる着手", "right": "比べる着手"},
  "戻り値": "同じ手なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_move(const shogi::Move& left, const shogi::Move& right) {
    return left.from == right.from && left.to == right.to && left.drop_piece == right.drop_piece &&
           left.promote == right.promote;
}

/* {
  "責務": "count_captures_of_color: 指定した陣営の駒がある升へ向かう合法手の数を数える",
  "処理": ["1: 合法手を生成する", "2: 行き先の升の駒が target 陣営のものである手を数える"],
  "引数": {"position": "局面（変更しない）", "target": "取られる側の陣営"},
  "戻り値": "該当する合法手の数",
  "副作用": "なし",
  "エラー": "なし"
} */
int count_captures_of_color(const shogi::Position& position, shogi::Color target) {
    int count = 0;
    for (const auto& move : shogi::generate_legal_moves(position)) {
        const shogi::Piece& piece = position.at(move.to);
        if (!piece.empty() && piece.color == target)
            ++count;
    }
    return count;
}

} // namespace

/* {
  "責務": "count_capture_moves: 手番側が取れる合法手の数を数える",
  "処理": ["1: 合法手を生成する", "2: 行き先の升に相手の駒がある手を数える"],
  "引数": {"position": "数える局面（変更しない）"},
  "戻り値": "捕獲の合法手の数",
  "副作用": "なし",
  "エラー": "なし"
} */
int count_capture_moves(const shogi::Position& position) {
    return count_captures_of_color(position, shogi::opposite(position.side_to_move()));
}

/* {
  "責務": "analyze_move: 合法手1手について捕獲・取り返し・個体数の増減を求める",
  "処理": ["1: 着手が合法手に含まれるか確かめる", "2: 取る駒と着手前後の個体数を求める", "3: 着手後の相手の応手から取り返しと脅威を数える"],
  "引数": {"position": "着手前の局面（変更しない）", "move": "分析する合法手"},
  "戻り値": "捕獲と取り返しの分析結果",
  "副作用": "なし",
  "エラー": "着手が合法手でない場合は std::invalid_argument"
} */
CaptureAnalysis analyze_move(const shogi::Position& position, const shogi::Move& move) {
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    bool found = false;
    for (const auto& candidate : legal) {
        if (same_move(candidate, move)) {
            found = true;
            break;
        }
    }
    if (!found)
        throw std::invalid_argument("move is not legal in the position");

    const shogi::Color mover = position.side_to_move();
    const shogi::Color opponent = shogi::opposite(mover);
    const shogi::Piece& target = position.at(move.to);
    const bool is_capture = !target.empty() && target.color == opponent;

    const shogi::Position after = position.after_move(move);
    const PopulationBreakdown own_before = count_side_population(position, mover);
    const PopulationBreakdown own_after = count_side_population(after, mover);
    const PopulationBreakdown enemy_before = count_side_population(position, opponent);
    const PopulationBreakdown enemy_after = count_side_population(after, opponent);

    CaptureAnalysis result;
    result.is_capture = is_capture;
    if (is_capture)
        result.captured_type = target.type;
    result.own_population_delta = own_after.total - own_before.total;
    result.enemy_population_delta = enemy_after.total - enemy_before.total;
    result.own_capture_frontier = count_capture_moves(position);

    // 着手後は相手が手番。動かした駒のある升へ相手の駒が取りに行けるかを見る。
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
    const shogi::Piece& moved_piece = after.at(move.to);
    for (const auto& reply : replies) {
        const shogi::Piece& reply_target = after.at(reply.to);
        if (!reply_target.empty() && reply_target.color == mover) {
            ++result.opponent_capture_options;
            if (reply.to == move.to && !moved_piece.empty())
                result.recapturable = true;
        }
    }
    return result;
}

} // namespace kadoka::population
