#include "kadoka/eggra_bank/debt_detector.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::eggra_bank {

namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/*
{
  "責務": { "apply_legal": "合法手であることを確かめて指した後の局面を返す" },
  "引数": { "position": "指す前の局面", "move": "指し手" },
  "戻り値": { "next": "指した後の局面" },
  "エラー": { "invalid_argument": "合法手でない" }
}
*/
Position apply_legal(const Position& position, const Move& move) {
    for (const Move& legal : shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return position.after_move(move);
        }
    }
    throw std::invalid_argument("合法でない指し手です");
}

} // namespace

double material_balance(const Position& position, Color owner, const DetectorConfig& config) {
    double total = 0.0;
    for (const auto& piece : position.board()) {
        if (!piece.empty()) {
            const double value = config.piece_values[static_cast<std::size_t>(piece.type)];
            total += piece.color == owner ? value : -value;
        }
    }
    // 持駒は歩から飛まで（PieceType の 1 から 7）
    for (std::size_t type = 1; type <= 7; ++type) {
        const auto piece = static_cast<PieceType>(type);
        total += config.piece_values[type] *
                 (position.hand_count(owner, piece) - position.hand_count(shogi::opposite(owner), piece));
    }
    return total / 2.0;
}

int king_shelter(const Position& position, Color owner) {
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const Square king{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const auto& piece = position.at(king);
            if (piece.type != PieceType::King || piece.color != owner) {
                continue;
            }
            int shelter = 0;
            for (int df = -1; df <= 1; ++df) {
                for (int dr = -1; dr <= 1; ++dr) {
                    const int f = file + df;
                    const int r = rank + dr;
                    if ((df == 0 && dr == 0) || f < 1 || f > 9 || r < 1 || r > 9) {
                        continue;
                    }
                    const Square next{static_cast<std::uint8_t>(f), static_cast<std::uint8_t>(r)};
                    const auto& near_piece = position.at(next);
                    shelter += !near_piece.empty() && near_piece.color == owner ? 1 : 0;
                    shelter -= shogi::is_square_attacked(position, next, shogi::opposite(owner)) ? 1 : 0;
                }
            }
            return shelter;
        }
    }
    return 0;
}

std::vector<DetectedDebt> detect_debts(const Position& before, const Move& move, const DetectorConfig& config) {
    const Color owner = before.side_to_move();
    const Position after = apply_legal(before, move);
    // 相手が取らない場合を起点に、相手の駒取りと自分の取り返しまでの最悪の損得を求める
    double worst = material_balance(after, owner, config);
    for (const Move& reply : shogi::generate_legal_moves(after)) {
        if (after.at(reply.to).empty()) {
            continue;
        }
        const Position taken = after.after_move(reply);
        double best = material_balance(taken, owner, config);
        for (const Move& recapture : shogi::generate_legal_moves(taken)) {
            if (recapture.to == reply.to) {
                best = std::max(best, material_balance(taken.after_move(recapture), owner, config));
            }
        }
        worst = std::min(worst, best);
    }

    std::vector<DetectedDebt> debts;
    const double loss = material_balance(before, owner, config) - worst;
    if (loss > 0.0) {
        debts.push_back({DebtType::Material, loss});
    }
    const int shelter_loss = king_shelter(before, owner) - king_shelter(after, owner);
    if (shelter_loss > 0) {
        debts.push_back({DebtType::KingSafety, config.king_safety_unit * shelter_loss});
    }
    // 先手は段が増える方向、後手は段が減る方向が後退
    if (!move.is_drop() && !move.promote && before.at(move.to).empty() &&
        before.at(*move.from).type != PieceType::King) {
        const int step = static_cast<int>(move.to.rank) - static_cast<int>(move.from->rank);
        if ((owner == Color::Black ? step : -step) > 0) {
            debts.push_back({DebtType::Tempo, config.tempo_unit});
        }
    }
    return debts;
}

RepaymentPlan build_repayment_plan(const Position& before, const Move& move,
                                   const std::vector<std::vector<Move>>& continuations, DebtType type,
                                   const DetectorConfig& config) {
    const Color owner = before.side_to_move();
    const int issued = static_cast<int>(before.ply());
    const Position after = apply_legal(before, move);

    RepaymentPlan plan;
    plan.source = type == DebtType::Material ? RepaymentSource::MaterialRecovery
                  : type == DebtType::Tempo  ? RepaymentSource::InitiativeConversion
                                             : RepaymentSource::ForcedSequenceGain;
    plan.expected_maturity = issued + config.horizon;

    const std::size_t count = std::min(continuations.size(), static_cast<std::size_t>(std::max(0, config.pv_count)));
    double total = 0.0;
    int repaying = 0;
    int latest = 0;
    for (std::size_t i = 0; i < count; ++i) {
        Position current = after;
        double material = material_balance(before, owner, config);
        int shelter = king_shelter(before, owner);
        double gain = 0.0;
        int last_ply = 0;
        const std::size_t length =
            std::min(continuations[i].size(), static_cast<std::size_t>(std::max(0, config.horizon)));
        for (std::size_t n = 0; n < length; ++n) {
            const bool own_move = current.side_to_move() == owner;
            current = apply_legal(current, continuations[i][n]);
            double found = 0.0;
            if (own_move) {
                // 手損は王手（主導権の回復）で返済する
                if (type == DebtType::Tempo && shogi::is_in_check(current, shogi::opposite(owner))) {
                    found = config.tempo_unit;
                }
            } else {
                // 相手の応手まで進んだ局面だけを実現した損得とする
                const double next_material = material_balance(current, owner, config);
                const int next_shelter = king_shelter(current, owner);
                if (type == DebtType::Material) {
                    found = std::max(0.0, next_material - material);
                } else if (type == DebtType::KingSafety) {
                    found = config.king_safety_unit * std::max(0, next_shelter - shelter);
                }
                material = next_material;
                shelter = next_shelter;
            }
            if (found > 0.0) {
                gain += found;
                last_ply = static_cast<int>(current.ply());
            }
        }
        if (gain > 0.0) {
            total += gain;
            ++repaying;
            latest = std::max(latest, last_ply);
        }
    }
    if (repaying > 0) {
        plan.expected_repayment = total / repaying;
        plan.confidence = static_cast<double>(repaying) / static_cast<double>(count);
        plan.expected_maturity = latest;
    }
    return plan;
}

} // namespace kadoka::eggra_bank
