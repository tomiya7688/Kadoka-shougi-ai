#include "kadoka/amoeba/population.hpp"

#include "kadoka/movegen.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kadoka::amoeba {

namespace {

/*
{
  "責務": { "hand_total": "持ち駒の配列の総数を返す" },
  "処理": ["配列の各要素を足す"],
  "引数": { "hand": "歩から飛までの持ち駒数の配列" },
  "戻り値": { "total": "持ち駒の総数" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
int hand_total(const std::array<std::uint8_t, 7>& hand) {
    int total = 0;
    for (const std::uint8_t count : hand) {
        total += count;
    }
    return total;
}

/*
{
  "責務": { "is_capture": "指し手が相手の駒のある升への移動（捕獲）かを判定する" },
  "処理": ["移動先の升の駒が空でなく、手番側と異なる色なら捕獲とする"],
  "引数": {
    "position": "指し手の前の局面",
    "move": "判定する指し手"
  },
  "戻り値": { "capture": "捕獲なら true" },
  "副作用": { "局面": "変更しない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool is_capture(const shogi::Position& position, const shogi::Move& move) {
    const shogi::Piece& target = position.at(move.to);
    return !target.empty() && target.color != position.side_to_move();
}

} // namespace

/*
{
  "責務": { "count_population": "指定した色を自軍として1局面の個体数を数える" },
  "処理": [
    "盤上の駒を走査し、玉以外を自軍と相手軍に分けて数える",
    "持ち駒の総和を自軍と相手軍それぞれに足す",
    "盤上と持ち駒の和を total とし、差 delta を求める"
  ],
  "引数": {
    "position": "数える局面（変更しない）",
    "own": "自軍とみなす色"
  },
  "戻り値": { "count": "個体数の内訳" },
  "副作用": { "局面": "変更しない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
PopulationCount count_population(const shogi::Position& position, shogi::Color own) {
    PopulationCount count;
    const shogi::Color enemy = shogi::opposite(own);
    for (const shogi::Piece& piece : position.board()) {
        if (piece.empty() || piece.type == shogi::PieceType::King) {
            continue;
        }
        if (piece.color == own) {
            ++count.own_board;
        } else {
            ++count.enemy_board;
        }
    }
    const auto& own_hand = own == shogi::Color::Black ? position.hands().black : position.hands().white;
    const auto& enemy_hand = enemy == shogi::Color::Black ? position.hands().black : position.hands().white;
    count.own_hand = hand_total(own_hand);
    count.enemy_hand = hand_total(enemy_hand);
    count.own_total = count.own_board + count.own_hand;
    count.enemy_total = count.enemy_board + count.enemy_hand;
    count.delta = count.own_total - count.enemy_total;
    return count;
}

/*
{
  "責務": { "PopulationEvaluator": "重みを検査して評価関数を作る" },
  "引数": { "weights": "個体数評価の重み" },
  "戻り値": { "evaluator": "作った評価関数" },
  "エラー": { "std::invalid_argument": "population が負、または material_percent が 0 から 100 の範囲外" }
}
*/
PopulationEvaluator::PopulationEvaluator(PopulationWeights weights) : weights_(weights) {
    if (weights_.population < 0) {
        throw std::invalid_argument("population weight must not be negative");
    }
    if (weights_.material_percent < 0 || weights_.material_percent > 100) {
        throw std::invalid_argument("material_percent must be between 0 and 100");
    }
}

/*
{
  "責務": { "evaluate": "手番側の視点の個体数評価値を返す" },
  "処理": [
    "手番側を自軍として個体数の差 delta を求める",
    "delta に population 重みを掛ける",
    "駒価値の評価値に material_percent / 100 を掛けて加える"
  ],
  "引数": { "position": "評価する局面（変更しない）" },
  "戻り値": { "score": "手番側の視点の評価値" },
  "副作用": { "局面": "変更しない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
int PopulationEvaluator::evaluate(const shogi::Position& position) const {
    const PopulationCount count = count_population(position, position.side_to_move());
    const int material = material_.evaluate(position);
    return weights_.population * count.delta + material * weights_.material_percent / 100;
}

/*
{
  "責務": { "weights": "保持している重みを返す" },
  "戻り値": { "weights": "構築時の重み" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
const PopulationWeights& PopulationEvaluator::weights() const noexcept {
    return weights_;
}

/*
{
  "責務": { "analyze_captures": "手番側の合法な捕獲手を列挙し、取り返しの有無を調べる" },
  "処理": [
    "合法手を生成し、移動先に相手の駒がある手を捕獲とみなす",
    "捕獲後の局面で相手の合法手に同じ升への手があるかを調べる"
  ],
  "引数": { "position": "分析する局面（変更しない）" },
  "戻り値": { "captures": "捕獲手の一覧。捕獲が無ければ空" },
  "副作用": { "局面": "変更しない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
std::vector<CaptureInfo> analyze_captures(const shogi::Position& position) {
    std::vector<CaptureInfo> captures;
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        if (!is_capture(position, move)) {
            continue;
        }
        CaptureInfo info;
        info.move = move;
        info.captured = position.at(move.to).type;
        // 捕獲後は相手が手番になるため、相手の合法手で同じ升へ行けるかを見る
        const shogi::Position child = position.after_move(move);
        for (const shogi::Move& reply : shogi::generate_legal_moves(child)) {
            if (reply.to == move.to) {
                info.recapturable = true;
                break;
            }
        }
        captures.push_back(info);
    }
    return captures;
}

} // namespace kadoka::amoeba
