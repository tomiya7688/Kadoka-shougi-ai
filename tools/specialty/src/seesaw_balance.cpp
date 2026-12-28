#include "kadoka/specialty/seesaw_balance.hpp"

#include "kadoka/specialty/seesaw_policy.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "measure_balance": "盤上の駒の左右の偏りと重心の筋を求める"
  },
  "処理": [
    "1: 駒価値を色ごとに左右の翼へ足し、全体の重心を積算する",
    "2: 0除算を避けて比を求める"
  ],
  "引数": {
    "position": "測る局面"
  },
  "戻り値": [
    "偏りの記録"
  ],
  "副作用": [],
  "エラー": []
}
*/
BalanceReading measure_balance(const shogi::Position& position) {
    constexpr int kCenter = 5;
    std::array<double, 2> low{};
    std::array<double, 2> high{};
    double weight = 0.0;
    double moment = 0.0;
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const shogi::Piece& piece =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            // 玉の価値は0なので重心にも偏りにも影響しない
            const double value = piece.empty() ? 0.0 : piece_value(piece.type);
            if (value <= 0.0)
                continue;
            const auto side = static_cast<std::size_t>(piece.color);
            weight += value;
            moment += value * file;
            if (file < kCenter)
                low[side] += value;
            else if (file > kCenter)
                high[side] += value;
        }
    }
    const auto ratio = [&](std::size_t side) {
        const double sum = low[side] + high[side];
        return sum > 0.0 ? (high[side] - low[side]) / sum : 0.0;
    };
    BalanceReading reading;
    reading.black_imbalance = ratio(static_cast<std::size_t>(shogi::Color::Black));
    reading.white_imbalance = ratio(static_cast<std::size_t>(shogi::Color::White));
    reading.imbalance = (std::fabs(reading.black_imbalance) + std::fabs(reading.white_imbalance)) / 2.0;
    if (weight > 0.0)
        reading.axis = moment / weight;
    return reading;
}

} // namespace kadoka::specialty::seesaw
