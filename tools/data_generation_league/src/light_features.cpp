#include "kadoka/datagen/light_features.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::datagen {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/* {
  "責務": "kTargetDeviation: 校正後の特徴差の標準偏差の目標値（歩1の単位）を保持する",
  "補足": "仮値 #500。pilot の結果で確定する"
} */
constexpr double kTargetDeviation = 0.5; // 仮値 #500

/* {
  "責務": "kReferenceSfens: 尺度校正の固定参照局面 v1（序盤・駒交換後・持駒あり・終盤）を保持する",
  "補足": "版を変える時は特徴の尺度の版も上げる（#500）"
} */
constexpr std::array<const char*, 4> kReferenceSfens{
    "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
    "lnsgk1snl/1r4gb1/p1pppp1pp/6p2/1p5P1/2P6/PP1PPPP1P/1BG4R1/LNS1KGSNL b - 11",
    "ln1gk2nl/1r1s2g2/p1pppp1pp/6p2/9/2P4P1/PP1PPPP1P/2G4R1/LNS1KGSNL b BSPbp 31",
    "ln5nl/5kg2/3p1p1pp/p1p1p1p2/9/2P3P2/PP1PP1N1P/2G3SG1/LN2K3L b RBGSPbs2p 91",
};

/* {
  "責務": "with_side: 盤面と持駒を保ったまま手番を指定した側にした局面を返す",
  "引数": "position: 元の局面 / color: 手番にする側",
  "戻り値": "手番を変えた局面",
  "処理": "SFEN の手番欄を書き換えて読み直す"
} */
Position with_side(const Position& position, Color color) {
    if (position.side_to_move() == color)
        return position;
    std::string sfen = position.to_sfen();
    const auto space = sfen.find(' ');
    sfen[space + 1] = color == Color::Black ? 'b' : 'w';
    return Position::from_sfen(sfen);
}

/* {
  "責務": "SideValues: 片側の特徴の素の値を保持する",
  "フィールド": {"values": "EvalFeature 順の値（material と endgame は呼び出し側で決める）"}
} */
struct SideValues {
    FeatureVector values{};
};

/* {
  "責務": "side_values: 片側の玉安全・可動域・利き・戦術・攻撃・成り・展開・持駒の値を求める",
  "引数": "position: 局面 / color: 対象の側",
  "戻り値": "素の値",
  "処理": "盤上の81升を走査し、利き判定と疑似合法手の生成を使う"
} */
SideValues side_values(const Position& position, Color color) {
    SideValues out;
    auto& v = out.values;
    const Color enemy = shogi::opposite(color);
    Square own_king{};
    Square enemy_king{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const auto& piece = position.at(square);
            // 自分から見た段。9が自陣の最下段、1が敵陣の最奥
            const int relative = color == Color::Black ? rank : 10 - rank;
            if (shogi::is_square_attacked(position, square, color)) {
                const bool center = file >= 4 && file <= 6 && rank >= 4 && rank <= 6;
                v[static_cast<std::size_t>(EvalFeature::control)] += center || relative <= 3 ? 2.0 : 1.0;
            }
            if (piece.empty())
                continue;
            if (piece.type == PieceType::King) {
                (piece.color == color ? own_king : enemy_king) = square;
                continue;
            }
            if (piece.color != color)
                continue;
            const bool promoted = piece.type >= PieceType::ProPawn;
            const bool promotable = piece.type != PieceType::Gold && !promoted;
            if (promoted)
                v[static_cast<std::size_t>(EvalFeature::promotion)] += 2.0;
            else if (promotable && relative <= 4)
                v[static_cast<std::size_t>(EvalFeature::promotion)] += 1.0;
            if (piece.type != PieceType::Pawn)
                v[static_cast<std::size_t>(EvalFeature::development)] += std::min(9 - relative, 4);
        }
    }
    // 玉の周囲8升。守り駒と逃げ場は安全、相手の利きは危険。敵玉の周囲への利きは攻撃圧力
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0)
                continue;
            const Square near{static_cast<std::uint8_t>(own_king.file + df),
                              static_cast<std::uint8_t>(own_king.rank + dr)};
            if (own_king.valid() && near.valid()) {
                const bool threatened = shogi::is_square_attacked(position, near, enemy);
                const auto& piece = position.at(near);
                auto& safety = v[static_cast<std::size_t>(EvalFeature::king_safety)];
                if (threatened)
                    safety -= 1.0;
                else if (piece.empty())
                    safety += 0.5;
                if (!piece.empty() && piece.color == color)
                    safety += 1.0;
            }
            const Square target{static_cast<std::uint8_t>(enemy_king.file + df),
                                static_cast<std::uint8_t>(enemy_king.rank + dr)};
            if (enemy_king.valid() && target.valid()) {
                if (shogi::is_square_attacked(position, target, color))
                    v[static_cast<std::size_t>(EvalFeature::attack)] += 1.0;
                else if (position.at(target).empty()) {
                    // 持駒があれば打ち込める空き升
                    const auto& hand = color == Color::Black ? position.hands().black : position.hands().white;
                    if (std::any_of(hand.begin(), hand.end(), [](std::uint8_t n) { return n > 0; }))
                        v[static_cast<std::size_t>(EvalFeature::drop)] += 1.0;
                }
            }
        }
    }
    if (shogi::is_in_check(position, enemy))
        v[static_cast<std::size_t>(EvalFeature::attack)] += 2.0;
    const auto& hand = color == Color::Black ? position.hands().black : position.hands().white;
    for (const std::uint8_t count : hand)
        if (count > 0)
            v[static_cast<std::size_t>(EvalFeature::drop)] += 1.0;
    v[static_cast<std::size_t>(EvalFeature::mobility)] =
        static_cast<double>(shogi::generate_pseudo_legal_moves(with_side(position, color)).size());
    v[static_cast<std::size_t>(EvalFeature::tactical)] = hanging_value(position, color);
    return out;
}

} // namespace

/* {
  "責務": "piece_points: 駒種の価値を歩1の単位で返す",
  "引数": "type: 駒種",
  "戻り値": "MaterialEvaluator の駒価値を100で割った値。玉と空は0",
  "処理": "固定表を引く"
} */
double piece_points(PieceType type) noexcept {
    constexpr std::array<double, 15> points{0, 1, 3, 4, 5, 6, 8, 10, 0, 6, 6, 6, 6, 10, 12};
    return points[static_cast<std::size_t>(type)];
}

/* {
  "責務": "material_balance: 指定した側から見た盤上と持駒の価値の差を返す",
  "引数": "position: 局面 / color: 視点",
  "戻り値": "歩1の単位の差",
  "処理": "既存の MaterialEvaluator を再利用し、視点に合わせて符号を変える"
} */
double material_balance(const Position& position, Color color) {
    const double value = alpha_beta::MaterialEvaluator{}.evaluate(position) / 100.0;
    return position.side_to_move() == color ? value : -value;
}

/* {
  "責務": "hanging_value: by 側が取れて、相手が守っていない相手の駒の価値の合計を返す",
  "引数": "position: 局面 / by: 取る側",
  "戻り値": "歩1の単位の合計（玉は含めない）",
  "処理": "相手の駒ごとに両側の利きを調べる"
} */
double hanging_value(const Position& position, Color by) {
    double total = 0.0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const auto& piece = position.at(square);
            if (piece.empty() || piece.color == by || piece.type == PieceType::King)
                continue;
            if (shogi::is_square_attacked(position, square, by) &&
                !shogi::is_square_attacked(position, square, piece.color))
                total += piece_points(piece.type);
        }
    }
    return total;
}

/* {
  "責務": "position_features: 1局面の10特徴を、指定した側と相手の差で返す",
  "引数": "position: 局面 / color: 視点",
  "戻り値": "EvalFeature 順の未校正の値",
  "処理": "両側の素の値の差を取り、material と endgame を加える"
} */
FeatureVector position_features(const Position& position, Color color) {
    const auto mine = side_values(position, color).values;
    const auto theirs = side_values(position, shogi::opposite(color)).values;
    FeatureVector result{};
    for (std::size_t index = 0; index < kEvalFeatureCount; ++index)
        result[index] = mine[index] - theirs[index];
    result[static_cast<std::size_t>(EvalFeature::material)] = material_balance(position, color);
    // 進行度は手数と持駒の多い方を使う（0〜1）
    int held = 0;
    for (const auto count : position.hands().black)
        held += count;
    for (const auto count : position.hands().white)
        held += count;
    const double progress =
        std::clamp(std::max((static_cast<double>(position.ply()) - 40.0) / 60.0, held / 10.0), 0.0, 1.0);
    const auto attack = static_cast<std::size_t>(EvalFeature::attack);
    const auto safety = static_cast<std::size_t>(EvalFeature::king_safety);
    result[static_cast<std::size_t>(EvalFeature::endgame)] =
        progress * ((mine[attack] - theirs[safety]) - (theirs[attack] - mine[safety]));
    return result;
}

/* {
  "責務": "calibrate_scales: 参照局面の全合法手の特徴差分のばらつきから尺度係数を作る",
  "引数": "references: 参照局面の列",
  "戻り値": "calibrated=true の係数",
  "処理": "特徴ごとの和と二乗和から標準偏差を求め、目標値との比を係数にする",
  "補足": "参照局面が空か合法手が無い場合は std::invalid_argument"
} */
FeatureScales calibrate_scales(std::span<const Position> references) {
    FeatureVector sum{};
    FeatureVector squares{};
    std::size_t count = 0;
    const FeatureScales raw{};
    for (const auto& position : references) {
        for (const auto& move : shogi::generate_legal_moves(position)) {
            const auto delta = move_features(position, move, raw);
            for (std::size_t index = 0; index < kEvalFeatureCount; ++index) {
                sum[index] += delta[index];
                squares[index] += delta[index] * delta[index];
            }
            ++count;
        }
    }
    if (count == 0)
        throw std::invalid_argument("calibration needs legal moves in reference positions");
    FeatureScales scales;
    for (std::size_t index = 1; index < kEvalFeatureCount; ++index) {
        const double mean = sum[index] / static_cast<double>(count);
        const double variance = squares[index] / static_cast<double>(count) - mean * mean;
        if (variance > 1e-12)
            scales.factors[index] = kTargetDeviation / std::sqrt(variance);
    }
    scales.calibrated = true;
    return scales;
}

/* {
  "責務": "default_scales: 固定参照局面 v1 で校正した尺度係数を返す",
  "引数": "なし",
  "戻り値": "保持した係数",
  "処理": "初回だけ固定 SFEN 列を読み、calibrate_scales を呼ぶ"
} */
const FeatureScales& default_scales() {
    static const FeatureScales scales = [] {
        std::vector<Position> positions;
        for (const char* sfen : kReferenceSfens)
            positions.push_back(Position::from_sfen(sfen));
        return calibrate_scales(positions);
    }();
    return scales;
}

/* {
  "責務": "move_features: 1手の着手前後の特徴差を、尺度を掛けた値で返す",
  "引数": "before: 着手前の局面 / move: 合法手 / scales: 尺度係数",
  "戻り値": "手番側の視点の正規化済み特徴差",
  "処理": "着手後の特徴から着手前の特徴を引き、係数を掛ける"
} */
FeatureVector move_features(const Position& before, const shogi::Move& move, const FeatureScales& scales) {
    const Color mover = before.side_to_move();
    const auto base = position_features(before, mover);
    auto result = position_features(before.after_move(move), mover);
    for (std::size_t index = 0; index < kEvalFeatureCount; ++index)
        result[index] = (result[index] - base[index]) * scales.factors[index];
    return result;
}

} // namespace kadoka::datagen
