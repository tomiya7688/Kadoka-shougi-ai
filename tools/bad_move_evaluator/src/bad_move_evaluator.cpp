#include "kadoka/bad_move/bad_move_evaluator.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace kadoka::bad_move {
namespace {

// {
//   責務: [require_unit: 値が有限かつ [0, 1] の範囲にあることを確かめる],
//   処理: [1: NaN と無限大を拒否する] [2: 範囲外を拒否する],
//   引数: [value: 検査する値] [label: エラーメッセージに入れる項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [値が非有限または範囲外なら std::invalid_argument]
// }
void require_unit(const double value, const std::string& label) {
    // NaN と無限大は比較が成り立たないため、先に有限性を確かめる。
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(label + " は有限かつ [0, 1] の値である必要があります");
}

// {
//   責務: [require_optional_unit: 値があるときだけ [0, 1] の有限値か確かめる],
//   処理: [1: nulloptなら未計算として通す] [2: 値があれば require_unit で検査する],
//   引数: [value: 検査する任意の値] [label: エラーメッセージに入れる項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [値が非有限または範囲外なら std::invalid_argument]
// }
void require_optional_unit(const std::optional<double>& value, const std::string& label) {
    if (value.has_value())
        require_unit(*value, label);
}

// {
//   責務: [piece_loss_value: 駒種ごとの駒損の目安価値を返す（参照実装の固定表）],
//   処理: [1: 駒種を価値へ対応づける] [2: 玉は取られない前提のため 0 とする],
//   引数: [type: 駒種],
//   戻り値: [value: 駒損の目安価値（0 以上）],
//   副作用: [なし],
//   エラー: [なし]
// }
double piece_loss_value(const shogi::PieceType type) noexcept {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 1.0;
    case shogi::PieceType::Lance:
    case shogi::PieceType::Knight:
        return 3.0;
    case shogi::PieceType::Silver:
    case shogi::PieceType::Gold:
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
        return 5.0;
    case shogi::PieceType::Bishop:
        return 8.0;
    case shogi::PieceType::Rook:
    case shogi::PieceType::Horse:
        return 10.0;
    case shogi::PieceType::Dragon:
        return 12.0;
    case shogi::PieceType::King:
    case shogi::PieceType::None:
        return 0.0;
    }
    return 0.0;
}

// {
//   責務: [max_immediate_loss: 着手後に相手の合法な取りで失う自駒の最大価値を求める],
//   処理: [1: 着手後の局面で相手の合法手を生成する] [2: 行先に自駒がある相手の取りの価値を比べる] [3: 最大値を返す],
//   引数: [after: 着手後の局面（相手の手番）] [mover: 着手した側の色],
//   戻り値: [loss: 失う駒の最大価値（取られる駒が無ければ 0）],
//   副作用: [なし],
//   エラー: [なし]
// }
double max_immediate_loss(const shogi::Position& after, const shogi::Color mover) {
    double loss = 0.0;
    for (const Move& reply : shogi::generate_legal_moves(after)) {
        const shogi::Piece& target = after.at(reply.to);
        // 取られるのは着手した側の駒だけを数える。
        if (target.empty() || target.color != mover)
            continue;
        loss = std::max(loss, piece_loss_value(target.type));
    }
    return loss;
}

// {
//   責務: [OwnSafety: ある局面で一方の側が相手から受けている脅威を保持する],
//   フィールド: [hanging_value: 相手が取り得る自駒の価値総量] [defenders: 自玉周辺の自駒の数（玉を除く）]
//              [attacked: 自玉の周辺と玉の升のうち相手が利く升の数]
// }
struct OwnSafety {
    double hanging_value = 0.0;
    int defenders = 0;
    int attacked = 0;
};

// {
//   責務: [with_side_to_move: 駒配置と持ち駒を保ったまま、指定の側を手番にした局面を作る],
//   処理: [1: 手番が同じならそのまま返す] [2: 違えば SFEN の手番欄を差し替えて読み直す],
//   引数: [position: 元の局面] [side: 手番にする側],
//   戻り値: [position: 手番を差し替えた局面],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::Position with_side_to_move(const shogi::Position& position, const shogi::Color side) {
    if (position.side_to_move() == side)
        return position;
    std::string sfen = position.to_sfen();
    // SFEN の手番欄は、盤面欄の直後の1文字である。
    sfen[sfen.find(' ') + 1] = side == shogi::Color::Black ? 'b' : 'w';
    return shogi::Position::from_sfen(sfen);
}

// {
//   責務: [measure_safety: 指定の側の自駒と自玉が相手から受けている脅威を数える],
//   処理: [1: 相手を手番にして盤上の駒の擬似合法手を生成し、利く升を記録する（打ちは利きではないため除く）]
//         [2: 利かれている自駒の価値を1駒1回だけ足す] [3: 自玉の3x3の範囲で守備駒と利かれている升を数える],
//   引数: [position: 調べる局面] [owner: 守る側],
//   戻り値: [safety: 脅威の集計。玉が無ければ玉の周辺の値は 0],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [合法手ではなく擬似合法手を使う。王手中の局面の手番を差し替えると玉を取る手が現れ、合法手生成が扱えないため。
//         相手自身の駒がある升は利きに数えない]
// }
OwnSafety measure_safety(const shogi::Position& position, const shogi::Color owner) {
    const shogi::Position threat = with_side_to_move(position, shogi::opposite(owner));
    std::array<bool, 81> reached{};
    for (const Move& move : shogi::generate_pseudo_legal_moves(threat)) {
        if (!move.is_drop())
            reached[static_cast<std::size_t>((move.to.rank - 1) * 9 + (move.to.file - 1))] = true;
    }

    OwnSafety safety;
    std::optional<shogi::Square> king;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Piece& piece = position.at(shogi::Square{file, rank});
            if (piece.empty() || piece.color != owner)
                continue;
            if (piece.type == shogi::PieceType::King)
                king = shogi::Square{file, rank};
            if (reached[static_cast<std::size_t>((rank - 1) * 9 + (file - 1))])
                safety.hanging_value += piece_loss_value(piece.type);
        }
    }
    if (!king.has_value())
        return safety;

    for (int rank = king->rank - 1; rank <= king->rank + 1; ++rank) {
        for (int file = king->file - 1; file <= king->file + 1; ++file) {
            if (rank < 1 || rank > 9 || file < 1 || file > 9)
                continue;
            const shogi::Piece& piece =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (!piece.empty() && piece.color == owner && piece.type != shogi::PieceType::King)
                ++safety.defenders;
            if (reached[static_cast<std::size_t>((rank - 1) * 9 + (file - 1))])
                ++safety.attacked;
        }
    }
    return safety;
}

} // namespace

// {
//   責務: [same_move: 2つの指し手が同じ着手かを、着手の全フィールドで判定する],
//   処理: [1: 移動元（打ちの場合は無し）を比べる] [2: 行先・打つ駒・成りを比べる],
//   引数: [lhs: 比較する指し手] [rhs: 比較する指し手],
//   戻り値: [same: 同じ着手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& lhs, const Move& rhs) noexcept {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [validate_evaluation: 評価の列が契約を満たすか検査する],
//   処理: [1: 件数が入力の合法手と同じか確かめる] [2: 各位置の手が入力と同じ着手か確かめる（欠落・重複・未知を検出）]
//         [3: badness と confidence が有限かつ [0, 1] か確かめる] [4: risk と collapse が有りなら有限かつ [0, 1] か確かめる],
//   引数: [legal_moves: 入力した合法手の列] [evaluation: 検査する評価の列],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [契約違反があれば std::invalid_argument]
// }
void validate_evaluation(std::span<const Move> legal_moves, const BadMoveEvaluation& evaluation) {
    if (evaluation.moves.size() != legal_moves.size())
        throw std::invalid_argument("評価の件数が合法手の件数と一致しません");

    for (std::size_t i = 0; i < legal_moves.size(); ++i) {
        // 件数と順序が一致すれば、欠落・重複・未知の手は同時に検出される。
        if (!same_move(evaluation.moves[i].move, legal_moves[i]))
            throw std::invalid_argument("評価の手が入力の合法手と順序または内容で一致しません");

        const BadMoveScore& score = evaluation.moves[i];
        require_unit(score.badness, "badness");
        require_unit(score.confidence, "confidence");
        require_optional_unit(score.risk, "risk");
        require_optional_unit(score.collapse, "collapse");
    }
}

// {
//   責務: [select_safe_move: 悪手評価から、最も安全な手を決定的に選ぶ],
//   処理: [1: 設定と評価の値域を検査する] [2: confidence >= min_confidence の評価を有効とする]
//         [3: badness < unsafe_threshold の有効な手があれば、その中で badness 最小の手を選ぶ]
//         [4: 無ければ有効な手の中で badness 最小（least-bad）の手を選ぶ] [5: 同点は入力順で先の手を選ぶ],
//   引数: [evaluation: 悪手評価の列] [config: 選択の設定],
//   戻り値: [move: 選んだ手。有効な評価が無ければ nullopt],
//   副作用: [なし],
//   エラー: [設定・評価の値が非有限または範囲外なら std::invalid_argument]
// }
std::optional<Move> select_safe_move(const BadMoveEvaluation& evaluation, const SafetySelectionConfig& config) {
    require_unit(config.unsafe_threshold, "unsafe_threshold");
    require_unit(config.min_confidence, "min_confidence");

    const BadMoveScore* best_safe = nullptr;
    const BadMoveScore* best_any = nullptr;
    for (const BadMoveScore& score : evaluation.moves) {
        require_unit(score.badness, "badness");
        require_unit(score.confidence, "confidence");
        require_optional_unit(score.risk, "risk");
        require_optional_unit(score.collapse, "collapse");

        // 信頼度が閾値未満の評価は判断に使わない。
        if (score.confidence < config.min_confidence)
            continue;

        // 厳密な比較にして、同点は先に並んだ手を残す。
        if (best_any == nullptr || score.badness < best_any->badness)
            best_any = &score;
        if (score.badness < config.unsafe_threshold && (best_safe == nullptr || score.badness < best_safe->badness))
            best_safe = &score;
    }

    // 安全手が無くても投了せず、有効な候補の中で最もマシな手を返す。
    const BadMoveScore* chosen = best_safe != nullptr ? best_safe : best_any;
    if (chosen == nullptr)
        return std::nullopt;
    return chosen->move;
}

// {
//   責務: [RuleBasedBadMoveEvaluator: 特徴を正規化する上限値を指定して作る],
//   処理: [1: 2つの上限値が正の有限値か確かめる],
//   引数: [full_loss_value: 駒の価値の特徴が 1 になる値] [full_exposure_count: 玉の露出が 1 になる数],
//   戻り値: [evaluator: 作った評価器],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 値が正の有限値でない場合]
// }
RuleBasedBadMoveEvaluator::RuleBasedBadMoveEvaluator(const double full_loss_value, const double full_exposure_count)
    : full_loss_value_(full_loss_value), full_exposure_count_(full_exposure_count) {
    if (!std::isfinite(full_loss_value_) || full_loss_value_ <= 0.0)
        throw std::invalid_argument("full_loss_value は正の有限値である必要があります");
    if (!std::isfinite(full_exposure_count_) || full_exposure_count_ <= 0.0)
        throw std::invalid_argument("full_exposure_count は正の有限値である必要があります");
}

// {
//   責務: [name: 評価器の表示名を返す],
//   戻り値: [name: "rule_based_material_loss"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string_view RuleBasedBadMoveEvaluator::name() const noexcept {
    return "rule_based_material_loss";
}

// {
//   責務: [observe: 各合法手の特徴を合成せずに返す],
//   処理: [1: 着手前の脅威を1回数える] [2: 各合法手の着手後の局面で駒損と脅威を求める] [3: 着手前から悪化した分を入力順に並べる],
//   引数: [position: 評価の基準となる局面（変更しない）] [legal_moves: 評価対象の合法手],
//   戻り値: [features: 合法手ごとの特徴],
//   副作用: [なし],
//   エラー: [着手が盤外などで不正な場合は shogi 側の std::invalid_argument を送出する]
// }
std::vector<RuleBasedMoveFeatures> RuleBasedBadMoveEvaluator::observe(const shogi::Position& position,
                                                                      std::span<const Move> legal_moves) const {
    std::vector<RuleBasedMoveFeatures> features;
    features.reserve(legal_moves.size());
    if (legal_moves.empty())
        return features;

    const shogi::Color mover = position.side_to_move();
    const OwnSafety before = measure_safety(position, mover);
    for (const Move& move : legal_moves) {
        // 着手後の局面は別に作るため、入力の局面は変更されない。
        const shogi::Position after = position.after_move(move);
        const OwnSafety now = measure_safety(after, mover);

        RuleBasedMoveFeatures feature;
        feature.move = move;
        feature.material_loss = max_immediate_loss(after, mover);
        // 守備駒の減少と利きの増加は、それぞれ改善しても相殺しない。
        feature.king_exposure =
            std::max(0, before.defenders - now.defenders) + std::max(0, now.attacked - before.attacked);
        feature.hanging_increase = std::max(0.0, now.hanging_value - before.hanging_value);
        features.push_back(feature);
    }
    return features;
}

// {
//   責務: [evaluate: 各合法手の特徴を観測して悪手評価を求める],
//   処理: [1: observe で特徴を得る] [2: 正規化した特徴の最大を [0, 1] に丸めて badness とする] [3: 入力順に評価を並べる],
//   引数: [position: 評価の基準となる局面（変更しない）] [legal_moves: 評価対象の合法手],
//   戻り値: [evaluation: 合法手ごとの評価],
//   副作用: [なし],
//   エラー: [着手が盤外などで不正な場合は shogi 側の std::invalid_argument を送出する]
// }
BadMoveEvaluation RuleBasedBadMoveEvaluator::evaluate(const shogi::Position& position,
                                                      std::span<const Move> legal_moves) const {
    BadMoveEvaluation evaluation;
    evaluation.moves.reserve(legal_moves.size());

    for (const RuleBasedMoveFeatures& feature : observe(position, legal_moves)) {
        BadMoveScore score;
        score.move = feature.move;
        // 特徴は重なり合うため、重み付き和ではなく最大を取り、二重に数えない。
        score.badness = std::min(
            1.0, std::max({feature.material_loss / full_loss_value_, feature.hanging_increase / full_loss_value_,
                           feature.king_exposure / full_exposure_count_}));
        // 参照実装は risk と collapse を計算しないため、未計算として残す。
        score.risk = std::nullopt;
        score.collapse = std::nullopt;
        // 規則で決まる値なので、信頼度は最大とする。
        score.confidence = 1.0;
        evaluation.moves.push_back(score);
    }
    return evaluation;
}

} // namespace kadoka::bad_move
