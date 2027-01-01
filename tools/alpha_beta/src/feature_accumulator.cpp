#include "kadoka/alpha_beta/feature_accumulator.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace kadoka::alpha_beta {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/* {
  "責務": "[unpromoted: 成駒を持ち駒になる時の基本駒に戻す]",
  "引数": "[type: 駒種]",
  "戻り値": "[base: 基本駒の駒種（歩〜飛はそのまま）]",
  "副作用": "[なし]",
  "エラー": "[玉・空の駒種は invalid_argument]"
} */
PieceType unpromoted(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::Lance:
    case PieceType::Knight:
    case PieceType::Silver:
    case PieceType::Gold:
    case PieceType::Bishop:
    case PieceType::Rook:
        return type;
    case PieceType::ProPawn:
        return PieceType::Pawn;
    case PieceType::ProLance:
        return PieceType::Lance;
    case PieceType::ProKnight:
        return PieceType::Knight;
    case PieceType::ProSilver:
        return PieceType::Silver;
    case PieceType::Horse:
        return PieceType::Bishop;
    case PieceType::Dragon:
        return PieceType::Rook;
    case PieceType::King:
    case PieceType::None:
        break;
    }
    throw std::invalid_argument("piece type cannot be unpromoted into hand");
}

/* {
  "責務": "[promoted: 成った後の駒種を求める]",
  "引数": "[type: 成る前の駒種]",
  "戻り値": "[promoted: 成った後の駒種]",
  "副作用": "[なし]",
  "エラー": "[成れない駒種（金・玉・成駒・空）は invalid_argument]"
} */
PieceType promoted(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return PieceType::ProPawn;
    case PieceType::Lance:
        return PieceType::ProLance;
    case PieceType::Knight:
        return PieceType::ProKnight;
    case PieceType::Silver:
        return PieceType::ProSilver;
    case PieceType::Bishop:
        return PieceType::Horse;
    case PieceType::Rook:
        return PieceType::Dragon;
    default:
        break;
    }
    throw std::invalid_argument("piece type cannot promote");
}

/* {
  "責務": "[is_hand_type: 持ち駒になりうる基本駒（歩〜飛）かを返す]",
  "引数": "[type: 駒種]",
  "戻り値": "[ok: 歩〜飛なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_hand_type(PieceType type) {
    return type >= PieceType::Pawn && type <= PieceType::Rook;
}

/* {
  "責務": "[check_square: マスが 1〜9 の範囲かを確かめる]",
  "引数": "[square: マス]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[範囲外なら invalid_argument]"
} */
void check_square(Square square) {
    if (!square.valid())
        throw std::invalid_argument("square is out of range");
}

/* {
  "責務": "[square_index: マスを 0〜80 の番号にする（筋×段の順）]",
  "引数": "[square: マス（範囲内）]",
  "戻り値": "[index: 0〜80]",
  "副作用": "[なし]",
  "エラー": "[範囲外なら invalid_argument]"
} */
std::size_t square_index(Square square) {
    check_square(square);
    return static_cast<std::size_t>(square.file - 1) * 9 + static_cast<std::size_t>(square.rank - 1);
}

/* {
  "責務": "[side_offset: 視点から見て味方なら 0、相手なら 1 を返す]",
  "引数": "[perspective: 視点の手番] [owner: 所有者]",
  "戻り値": "[offset: 0 または 1]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::size_t side_offset(Color perspective, Color owner) {
    return owner == perspective ? 0 : 1;
}

/* {
  "責務": "[push_feature: 差分の特徴の添字を置き場に加える]",
  "引数": "[list: 置き場] [feature: 添字]",
  "戻り値": "[]",
  "副作用": "[list が増える]",
  "エラー": "[なし]"
} */
void push_feature(std::vector<std::size_t>& list, std::size_t feature) {
    list.push_back(feature);
}

/* {
  "責務": "[check_feature: 特徴の添字が範囲内かを確かめる]",
  "引数": "[feature: 添字]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[範囲外なら out_of_range]"
} */
void check_feature(std::size_t feature) {
    if (feature >= kFeatureCount)
        throw std::out_of_range("feature index is out of range");
}

} /* namespace */

/* {
  "責務": "[FeatureWeights::コンストラクタ: 大きさを検査して重みを保持する]",
  "引数": "[hidden: 隠れ層の幅] [transform: 特徴×隠れ層] [transform_bias: 隠れ層のバイアス] [output: 2×hidden] [output_bias: 出力のバイアス]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[大きさが合わない、または hidden が 0 なら invalid_argument]"
} */
FeatureWeights::FeatureWeights(std::size_t hidden, std::vector<std::int16_t> transform,
                               std::vector<std::int16_t> transform_bias, std::vector<std::int32_t> output,
                               std::int32_t output_bias)
    : hidden_(hidden), transform_(std::move(transform)), transform_bias_(std::move(transform_bias)),
      output_(std::move(output)), output_bias_(output_bias) {
    if (hidden_ == 0)
        throw std::invalid_argument("hidden width must be positive");
    if (transform_.size() != kFeatureCount * hidden_)
        throw std::invalid_argument("transform size must be feature count times hidden width");
    if (transform_bias_.size() != hidden_)
        throw std::invalid_argument("transform bias size must equal hidden width");
    if (output_.size() != 2 * hidden_)
        throw std::invalid_argument("output size must be twice the hidden width");
}

/* {
  "責務": "[Accumulator::コンストラクタ: バイアスで初期化したアキュムレータを作る]",
  "引数": "[weights: 重み（null 不可）]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[weights が null なら invalid_argument]"
} */
Accumulator::Accumulator(std::shared_ptr<const FeatureWeights> weights) : weights_(std::move(weights)) {
    if (!weights_)
        throw std::invalid_argument("weights must not be null");
    values_.resize(weights_->hidden());
    refresh({});
}

/* {
  "責務": "[Accumulator::refresh: バイアスに戻してから有効な特徴の行を足す]",
  "処理": "[1: バイアスを copy する] [2: 特徴ごとに行を足す]",
  "引数": "[active: 有効な特徴の添字の列]",
  "戻り値": "[]",
  "副作用": "[values_ を上書きする]",
  "エラー": "[添字が範囲外なら out_of_range]"
} */
void Accumulator::refresh(const std::vector<std::size_t>& active) {
    const std::size_t hidden = weights_->hidden();
    const auto& bias = weights_->transform_bias();
    for (std::size_t i = 0; i < hidden; ++i)
        values_[i] = bias[i];
    for (const std::size_t feature : active)
        add(feature);
}

/* {
  "責務": "[Accumulator::add: 特徴の行を足す]",
  "引数": "[feature: 特徴の添字]",
  "戻り値": "[]",
  "副作用": "[values_ が変わる]",
  "エラー": "[添字が範囲外なら out_of_range]"
} */
void Accumulator::add(std::size_t feature) {
    check_feature(feature);
    const std::size_t hidden = weights_->hidden();
    const auto& table = weights_->transform();
    const std::size_t base = feature * hidden;
    for (std::size_t i = 0; i < hidden; ++i)
        values_[i] += table[base + i];
}

/* {
  "責務": "[Accumulator::remove: 特徴の行を引く]",
  "引数": "[feature: 特徴の添字（有効だった特徴）]",
  "戻り値": "[]",
  "副作用": "[values_ が変わる]",
  "エラー": "[添字が範囲外なら out_of_range]"
} */
void Accumulator::remove(std::size_t feature) {
    check_feature(feature);
    const std::size_t hidden = weights_->hidden();
    const auto& table = weights_->transform();
    const std::size_t base = feature * hidden;
    for (std::size_t i = 0; i < hidden; ++i)
        values_[i] -= table[base + i];
}

/* {
  "責務": "[board_feature_index: 盤上の駒の特徴の添字を組む（視点・所有者・駒種・マス）]",
  "引数": "[perspective: 視点] [owner: 所有者] [type: 駒種（1〜14）] [square: マス]",
  "戻り値": "[index: 0〜kBoardFeatureCount-1]",
  "副作用": "[なし]",
  "エラー": "[駒種が範囲外、またはマスが範囲外なら invalid_argument]"
} */
std::size_t board_feature_index(Color perspective, Color owner, PieceType type, Square square) {
    const auto type_value = static_cast<std::size_t>(type);
    if (type_value < 1 || type_value > 14)
        throw std::invalid_argument("board feature needs a piece type from pawn to dragon");
    const std::size_t rel = side_offset(perspective, owner);
    return (rel * 14 + (type_value - 1)) * 81 + square_index(square);
}

/* {
  "責務": "[hand_feature_index: 持ち駒「n枚以上」の特徴の添字を組む]",
  "引数": "[perspective: 視点] [owner: 所有者] [type: 基本駒（歩〜飛）] [count: 1〜18]",
  "戻り値": "[index: kBoardFeatureCount 以上 kFeatureCount 未満]",
  "副作用": "[なし]",
  "エラー": "[駒種が基本駒でない、または枚数が 1〜18 の外なら invalid_argument]"
} */
std::size_t hand_feature_index(Color perspective, Color owner, PieceType type, int count) {
    if (!is_hand_type(type))
        throw std::invalid_argument("hand feature needs a base piece type");
    if (count < 1 || count > 18)
        throw std::invalid_argument("hand count for a feature must be from 1 to 18");
    const std::size_t rel = side_offset(perspective, owner);
    const auto type_index = static_cast<std::size_t>(type) - 1;
    return kBoardFeatureCount + (rel * 7 + type_index) * 18 + static_cast<std::size_t>(count - 1);
}

/* {
  "責務": "[collect_active_features: 盤と持ち駒の有効な特徴を全部集める]",
  "処理": "[1: 81マスの駒を見る] [2: 両者の基本駒の枚数ぶん「n枚以上」を並べる]",
  "引数": "[position: 局面] [perspective: 視点] [out: 置き場（空にしてから書く）]",
  "戻り値": "[]",
  "副作用": "[out を書き換える]",
  "エラー": "[持ち駒が18枚を超える場合は invalid_argument]"
} */
void collect_active_features(const Position& position, Color perspective, std::vector<std::size_t>& out) {
    out.clear();
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = position.at(square);
            if (!piece.empty())
                out.push_back(board_feature_index(perspective, piece.color, piece.type, square));
        }
    }
    constexpr std::array<PieceType, 7> kHandTypes{PieceType::Pawn,   PieceType::Lance, PieceType::Knight,
                                                  PieceType::Silver, PieceType::Gold,  PieceType::Bishop,
                                                  PieceType::Rook};
    for (const Color owner : {Color::Black, Color::White}) {
        for (const PieceType type : kHandTypes) {
            const int count = position.hand_count(owner, type);
            if (count > 18)
                throw std::invalid_argument("hand count above 18 cannot be featured");
            for (int n = 1; n <= count; ++n)
                out.push_back(hand_feature_index(perspective, owner, type, n));
        }
    }
}

/* {
  "責務": "[collect_move_delta: 着手で増減する特徴を着手前の局面から求める]",
  "処理": "[1: 通常の手は出発の駒を減らす] [2: 取った駒は盤の特徴を減らし、持ち駒の枚数を1つ増やす] [3: 到着の駒（成りなら成駒）を増やす] [4: 打つ手は持ち駒の枚数を1つ減らす]",
  "引数": "[before: 着手前の局面] [move: 合法手] [perspective: 視点] [added: 増える特徴] [removed: 減る特徴]",
  "戻り値": "[]",
  "副作用": "[added と removed を空にしてから書く]",
  "エラー": "[出発の駒がない・成れない駒を成らせる・玉を取る手は invalid_argument]"
} */
void collect_move_delta(const Position& before, const Move& move, Color perspective, std::vector<std::size_t>& added,
                        std::vector<std::size_t>& removed) {
    added.clear();
    removed.clear();
    check_square(move.to);
    const Color mover = before.side_to_move();

    if (move.is_drop()) {
        if (move.promote)
            throw std::invalid_argument("a drop cannot promote");
        if (!is_hand_type(move.drop_piece))
            throw std::invalid_argument("drop needs a base piece type");
        const int in_hand = before.hand_count(mover, move.drop_piece);
        if (in_hand < 1)
            throw std::invalid_argument("drop needs a piece in hand");
        push_feature(removed, hand_feature_index(perspective, mover, move.drop_piece, in_hand));
        push_feature(added, board_feature_index(perspective, mover, move.drop_piece, move.to));
        return;
    }

    const Square from = *move.from;
    check_square(from);
    const Piece& moving = before.at(from);
    if (moving.empty() || moving.color != mover)
        throw std::invalid_argument("move must start from a piece of the side to move");
    push_feature(removed, board_feature_index(perspective, moving.color, moving.type, from));

    const Piece& captured = before.at(move.to);
    if (!captured.empty()) {
        if (captured.type == PieceType::King)
            throw std::invalid_argument("king cannot be captured");
        push_feature(removed, board_feature_index(perspective, captured.color, captured.type, move.to));
        const PieceType base = unpromoted(captured.type);
        const int in_hand = before.hand_count(mover, base);
        if (in_hand >= 18)
            throw std::invalid_argument("hand count would exceed 18 features");
        push_feature(added, hand_feature_index(perspective, mover, base, in_hand + 1));
    }

    const PieceType landed = move.promote ? promoted(moving.type) : moving.type;
    push_feature(added, board_feature_index(perspective, mover, landed, move.to));
}

/* {
  "責務": "[score_from_accumulators: 隠れ層の値を clipped ReLU にかけ、出力層の重み付き和を返す]",
  "処理": "[1: 手番側と相手側の隠れ層を 0〜kActivationMax に丸める] [2: 出力の重み付き和を64bitで求める] [3: バイアスを足し ±kLearnedScoreLimit に丸める]",
  "引数": "[weights: 重み] [stm: 手番側のアキュムレータ] [opp: 相手側のアキュムレータ]",
  "戻り値": "[score: 手番側の視点の評価値]",
  "副作用": "[なし]",
  "エラー": "[アキュムレータの幅が重みと違う場合は invalid_argument]"
} */
int score_from_accumulators(const FeatureWeights& weights, const Accumulator& stm, const Accumulator& opp) {
    const std::size_t hidden = weights.hidden();
    if (stm.values().size() != hidden || opp.values().size() != hidden)
        throw std::invalid_argument("accumulator width must match the weights");
    const auto& out = weights.output();
    std::int64_t total = weights.output_bias();
    for (std::size_t i = 0; i < hidden; ++i) {
        const std::int64_t a = std::clamp<std::int64_t>(stm.values()[i], 0, kActivationMax);
        const std::int64_t b = std::clamp<std::int64_t>(opp.values()[i], 0, kActivationMax);
        total += static_cast<std::int64_t>(out[i]) * a;
        total += static_cast<std::int64_t>(out[hidden + i]) * b;
    }
    return static_cast<int>(std::clamp<std::int64_t>(total, -kLearnedScoreLimit, kLearnedScoreLimit));
}

/* {
  "責務": "[LearnedFeatureEvaluator::コンストラクタ: 重みを保持する]",
  "引数": "[weights: 重み（null 不可）]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[weights が null なら invalid_argument]"
} */
LearnedFeatureEvaluator::LearnedFeatureEvaluator(std::shared_ptr<const FeatureWeights> weights)
    : weights_(std::move(weights)) {
    if (!weights_)
        throw std::invalid_argument("weights must not be null");
}

/* {
  "責務": "[LearnedFeatureEvaluator::evaluate: 両視点の特徴を全再計算して評価する]",
  "処理": "[1: 手番側と相手側のアキュムレータを作る] [2: 有効な特徴で refresh する] [3: score_from_accumulators で評価する]",
  "引数": "[position: 評価する局面]",
  "戻り値": "[score: 手番側の視点の評価値]",
  "副作用": "[なし]",
  "エラー": "[持ち駒が18枚を超える場合は invalid_argument]"
} */
int LearnedFeatureEvaluator::evaluate(const Position& position) const {
    const Color stm_color = position.side_to_move();
    const Color opp_color = shogi::opposite(stm_color);
    std::vector<std::size_t> active;
    Accumulator stm(weights_);
    collect_active_features(position, stm_color, active);
    stm.refresh(active);
    Accumulator opp(weights_);
    collect_active_features(position, opp_color, active);
    opp.refresh(active);
    return score_from_accumulators(*weights_, stm, opp);
}

} /* namespace kadoka::alpha_beta */
