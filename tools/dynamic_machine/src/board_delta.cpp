#include "kadoka/dynamic_machine/board_delta.hpp"

#include "kadoka/mei/core_adapter.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::dynamic_machine {
namespace {

using shogi::PieceType;

/*
{
  "責務": { "color_index": "色を特徴量の添字（黒=0, 白=1）に変換する" },
  "処理": ["Color の値をそのまま添字にする"],
  "引数": { "color": "色" },
  "戻り値": { "index": "0 または 1" }
}
*/
std::size_t color_index(Color color) noexcept {
    return static_cast<std::size_t>(color);
}

/*
{
  "責務": { "is_promoted_type": "駒種が成り駒かを判定する" },
  "処理": ["と金から竜までの範囲に入るかを見る"],
  "引数": { "type": "駒種" },
  "戻り値": { "promoted": "成り駒ならtrue" }
}
*/
bool is_promoted_type(PieceType type) noexcept {
    return type >= PieceType::ProPawn && type <= PieceType::Dragon;
}

/*
{
  "責務": { "with_side_to_move": "盤面と持駒を変えずに手番だけを指定の色にした局面を作る" },
  "処理": ["SFEN の手番欄を指定の色に書き換える", "書き換えた SFEN から局面を作る"],
  "引数": {
    "position": "元の局面",
    "color": "新しい手番の色"
  },
  "戻り値": { "side_position": "手番だけが異なる局面" },
  "エラー": { "std::invalid_argument": "SFEN の形式が想定外のとき" }
}
*/
Position with_side_to_move(const Position& position, Color color) {
    if (position.side_to_move() == color)
        return position;

    // SFEN は「盤面 手番 持駒 手数」の4欄。手番欄だけを差し替える。
    std::istringstream input(position.to_sfen());
    std::vector<std::string> fields;
    std::string field;
    while (input >> field)
        fields.push_back(field);
    if (fields.size() != 4)
        throw std::invalid_argument("unexpected SFEN layout while switching side to move");
    fields[1] = color == Color::Black ? "b" : "w";

    std::string sfen;
    for (std::size_t index = 0; index < fields.size(); ++index) {
        if (index != 0)
            sfen += ' ';
        sfen += fields[index];
    }
    return Position::from_sfen(sfen);
}

/*
{
  "責務": { "same_piece": "2つの升の駒が同じかを判定する（空升同士は同じ）" },
  "処理": ["空かどうかを比べる", "両方に駒があれば種類と色を比べる"],
  "引数": {
    "lhs": "比較する升の駒",
    "rhs": "比較する升の駒"
  },
  "戻り値": { "same": "同じならtrue" }
}
*/
bool same_piece(const shogi::Piece& lhs, const shogi::Piece& rhs) noexcept {
    if (lhs.empty() || rhs.empty())
        return lhs.empty() == rhs.empty();
    return lhs.type == rhs.type && lhs.color == rhs.color;
}

/*
{
  "責務": { "abs_diff": "2つの整数の差の絶対値を実数で返す" },
  "処理": ["差の絶対値を求める"],
  "引数": {
    "before": "着手前の値",
    "after": "着手後の値"
  },
  "戻り値": { "diff": "差の絶対値" }
}
*/
double abs_diff(int before, int after) noexcept {
    return static_cast<double>(std::abs(after - before));
}

/*
{
  "責務": { "count_changed_controls": "両局面の81升の利きの有無が異なる（色と升の組の）数を数える" },
  "処理": ["色ごとに升を走査して有無が異なる数を足す"],
  "引数": {
    "before": "着手前の特徴量",
    "after": "着手後の特徴量"
  },
  "戻り値": { "changed": "利きが変わった（色と升の組の）数" }
}
*/
double count_changed_controls(const PositionFeatures& before, const PositionFeatures& after) noexcept {
    double changed = 0.0;
    for (std::size_t color = 0; color < 2; ++color) {
        for (std::size_t index = 0; index < 81; ++index) {
            if (before.control[color][index] != after.control[color][index])
                changed += 1.0;
        }
    }
    return changed;
}

} // namespace

std::string_view component_name(DeltaComponent component) noexcept {
    switch (component) {
    case DeltaComponent::PiecePlacement:
        return "piece_placement";
    case DeltaComponent::Material:
        return "material";
    case DeltaComponent::Control:
        return "control";
    case DeltaComponent::Mobility:
        return "mobility";
    case DeltaComponent::LegalMoveSet:
        return "legal_move_set";
    case DeltaComponent::Contact:
        return "contact";
    case DeltaComponent::Structure:
        return "structure";
    case DeltaComponent::Threat:
        return "threat";
    case DeltaComponent::KingSafety:
        return "king_safety";
    case DeltaComponent::Promotion:
        return "promotion";
    }
    return "unknown";
}

int piece_value(PieceType type) noexcept {
    switch (type) {
    case PieceType::Pawn:
        return 1;
    case PieceType::Lance:
        return 3;
    case PieceType::Knight:
        return 3;
    case PieceType::Silver:
        return 5;
    case PieceType::Gold:
        return 6;
    case PieceType::Bishop:
        return 8;
    case PieceType::Rook:
        return 10;
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6;
    case PieceType::Horse:
        return 10;
    case PieceType::Dragon:
        return 12;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

std::size_t square_index(Square square) noexcept {
    return static_cast<std::size_t>(square.file - 1) * 9 + static_cast<std::size_t>(square.rank - 1);
}

PositionFeatures extract_features(const Position& position) {
    PositionFeatures features;
    features.board = position.board();

    // 色ごとの擬似合法手数と合法手数は、その色を手番にした局面で数える。
    // 同じ走査で、その色の攻撃の辺（敵駒を取れる移動元と行先の組）を重複なく数える。
    for (const Color color : {Color::Black, Color::White}) {
        const std::size_t index = color_index(color);
        const Position side_position = with_side_to_move(position, color);
        add_relations(side_position, color, features.relations);
        const auto pseudo = shogi::generate_pseudo_legal_moves(side_position);
        features.pseudo_mobility[index] = static_cast<int>(pseudo.size());

        std::vector<bool> seen_edge(81 * 81, false);
        for (const auto& move : pseudo) {
            if (!move.from)
                continue;
            const shogi::Piece& target = side_position.at(move.to);
            if (target.empty() || target.color == color)
                continue;
            const std::size_t edge = square_index(*move.from) * 81 + square_index(move.to);
            if (!seen_edge[edge]) {
                seen_edge[edge] = true;
                features.attack_edges += 1;
            }
        }

        // 王手になる擬似合法手を数える。相手玉を取る手は玉取りとして数えない（局面が不正になるため）。
        // 相手玉が既に王手を受けている局面では、どの手も王手に見えてしまうため0とする。
        int checks = 0;
        if (!shogi::is_in_check(side_position, shogi::opposite(color))) {
            for (const auto& move : pseudo) {
                const shogi::Piece& target = side_position.at(move.to);
                if (target.type == PieceType::King && target.color != color)
                    continue;
                if (shogi::is_in_check(side_position.after_move(move), shogi::opposite(color)))
                    checks += 1;
            }
        }
        features.checking_moves[index] = checks;

        // 相手玉を取れる局面では、合法手生成が玉取りを例外にするため、玉取りを除いた擬似合法手で近似する。
        if (shogi::is_in_check(position, shogi::opposite(color))) {
            int count = 0;
            for (const auto& move : pseudo) {
                const shogi::Piece& target = side_position.at(move.to);
                if (!(target.type == PieceType::King && target.color != color))
                    count += 1;
            }
            features.legal_moves[index] = count;
        } else {
            features.legal_moves[index] = static_cast<int>(shogi::generate_legal_moves(side_position).size());
        }
    }

    // 盤上の駒から材料・成り駒・歩の筋・脅かされた駒を数える。
    std::array<std::array<bool, 10>, 2> has_pawn_on_file{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const shogi::Piece& piece = position.at(square);
            for (const Color color : {Color::Black, Color::White}) {
                const bool attacked = shogi::is_square_attacked(position, square, color);
                features.control[color_index(color)][square_index(square)] = attacked;
            }
            if (piece.empty())
                continue;

            const std::size_t owner = color_index(piece.color);
            if (piece.type != PieceType::King)
                features.material_on_board[owner] += piece_value(piece.type);
            if (is_promoted_type(piece.type))
                features.promoted_pieces[owner] += 1;
            if (piece.type == PieceType::Pawn)
                has_pawn_on_file[owner][file] = true;

            // 敵の利きに入る非玉駒を数える。
            if (piece.type != PieceType::King &&
                shogi::is_square_attacked(position, square, shogi::opposite(piece.color)))
                features.threatened_pieces[owner] += 1;
        }
    }

    // 持駒の価値を色ごとに足す。持駒の添字は歩(1)から飛車(7)までの順。
    const shogi::Hands& hands = position.hands();
    for (std::size_t index = 0; index < hands.black.size(); ++index) {
        const auto type = static_cast<PieceType>(index + 1);
        features.material_in_hand[0] += static_cast<int>(hands.black[index]) * piece_value(type);
        features.material_in_hand[1] += static_cast<int>(hands.white[index]) * piece_value(type);
    }

    // 歩の無い筋の数（1..9筋）を色ごとに数える。
    for (const Color color : {Color::Black, Color::White}) {
        int open = 0;
        for (std::uint8_t file = 1; file <= 9; ++file) {
            if (!has_pawn_on_file[color_index(color)][file])
                open += 1;
        }
        features.open_files[color_index(color)] = open;
    }

    // 玉の周囲8升のうち敵の利きに入る升数と、玉が王手を受けているかを足す。
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square king{file, rank};
            const shogi::Piece& piece = position.at(king);
            if (piece.type != PieceType::King)
                continue;

            const Color owner = piece.color;
            int danger = shogi::is_in_check(position, owner) ? 1 : 0;
            for (int df = -1; df <= 1; ++df) {
                for (int dr = -1; dr <= 1; ++dr) {
                    if (df == 0 && dr == 0)
                        continue;
                    const int nf = static_cast<int>(file) + df;
                    const int nr = static_cast<int>(rank) + dr;
                    if (nf < 1 || nf > 9 || nr < 1 || nr > 9)
                        continue;
                    const Square neighbor{static_cast<std::uint8_t>(nf), static_cast<std::uint8_t>(nr)};
                    if (shogi::is_square_attacked(position, neighbor, shogi::opposite(owner)))
                        danger += 1;
                }
            }
            features.king_danger[color_index(owner)] += danger;
        }
    }
    normalize_relations(features.relations);

    return features;
}

/*
{
  "責務": { "BoardDeltaEvaluator": "重みを検証して評価器を作る" },
  "処理": ["重みが有限で0以上であることを確かめる", "重みを保存する"],
  "引数": { "weights": "成分ごとの重み", "distance": "総量の距離" },
  "エラー": { "std::invalid_argument": "重みが負または非有限のとき" }
}
*/
BoardDeltaEvaluator::BoardDeltaEvaluator(std::array<double, kDeltaComponentCount> weights, DeltaDistance distance)
    : weights_(weights), distance_(distance) {
    for (const double weight : weights_) {
        // 負の重みや非有限の重みは、総量の意味を壊すため拒否する。
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("BoardDelta weights must be finite and non-negative");
    }
}

/*
{
  "責務": { "default_weights": "全成分の既定の重み（1.0）を返す" },
  "引数": {},
  "戻り値": { "weights": "全成分が1.0の配列" }
}
*/
std::array<double, kDeltaComponentCount> BoardDeltaEvaluator::default_weights() noexcept {
    std::array<double, kDeltaComponentCount> weights{};
    weights.fill(1.0);
    return weights;
}

/*
{
  "責務": { "evaluate": "着手前後の特徴量から成分内訳つきの BoardDelta を計算する" },
  "処理": ["成分ごとの生の差分を求める", "scale で正規化する", "重みを掛けて合計する"],
  "引数": {
    "before": "着手前の特徴量",
    "after": "着手後の特徴量"
  },
  "戻り値": { "signature": "成分内訳と総量" }
}
*/
DynamicSignature BoardDeltaEvaluator::evaluate(const PositionFeatures& before, const PositionFeatures& after) const {
    DynamicSignature signature;

    // 占有が変わった升数（駒の種類か色が異なる升）を数える。
    double placement = 0.0;
    for (std::size_t index = 0; index < 81; ++index) {
        if (!same_piece(before.board[index], after.board[index]))
            placement += 1.0;
    }

    // 盤上と持駒の価値の差を、色ごとに絶対値で足す。
    double material = 0.0;
    double mobility = 0.0;
    double legal = 0.0;
    double king = 0.0;
    double promotion = 0.0;
    for (std::size_t color = 0; color < 2; ++color) {
        material += abs_diff(before.material_on_board[color], after.material_on_board[color]);
        material += abs_diff(before.material_in_hand[color], after.material_in_hand[color]);
        mobility += abs_diff(before.pseudo_mobility[color], after.pseudo_mobility[color]);
        legal += abs_diff(before.legal_moves[color], after.legal_moves[color]);
        king += abs_diff(before.king_danger[color], after.king_danger[color]);
        king += abs_diff(before.relations.king_defenders[color], after.relations.king_defenders[color]);
        king += abs_diff(before.relations.king_escapes[color], after.relations.king_escapes[color]);
        promotion += abs_diff(before.promoted_pieces[color], after.promoted_pieces[color]);
    }

    signature.raw[static_cast<std::size_t>(DeltaComponent::PiecePlacement)] = placement;
    signature.raw[static_cast<std::size_t>(DeltaComponent::Material)] = material;
    signature.raw[static_cast<std::size_t>(DeltaComponent::Control)] = count_changed_controls(before, after);
    signature.raw[static_cast<std::size_t>(DeltaComponent::Mobility)] = mobility;
    signature.raw[static_cast<std::size_t>(DeltaComponent::LegalMoveSet)] = legal;
    signature.raw[static_cast<std::size_t>(DeltaComponent::Contact)] =
        relation_distance(before.relations.contact, after.relations.contact);
    signature.raw[static_cast<std::size_t>(DeltaComponent::Structure)] =
        relation_distance(before.relations.structure, after.relations.structure);
    signature.raw[static_cast<std::size_t>(DeltaComponent::Threat)] =
        relation_distance(before.relations.threat, after.relations.threat);
    signature.raw[static_cast<std::size_t>(DeltaComponent::KingSafety)] = king;
    signature.raw[static_cast<std::size_t>(DeltaComponent::Promotion)] = promotion;

    // 成分ごとに scale で正規化してから、重みと距離で総量にする。
    for (std::size_t index = 0; index < kDeltaComponentCount; ++index)
        signature.normalized[index] = signature.raw[index] / kComponentScales[index];
    combine(signature);
    return signature;
}

/*
{
  "責務": { "combine": "正規化済みの成分から重み付きの値と総量を作り直す" },
  "引数": { "signature": "normalized を入れた内訳" },
  "戻り値": []
}
*/
void BoardDeltaEvaluator::combine(DynamicSignature& signature) const noexcept {
    double sum = 0.0;
    for (std::size_t index = 0; index < kDeltaComponentCount; ++index) {
        signature.weighted[index] = weights_[index] * signature.normalized[index];
        sum += distance_ == DeltaDistance::WeightedL2 ? signature.weighted[index] * signature.normalized[index]
                                                      : signature.weighted[index];
    }
    signature.total = distance_ == DeltaDistance::WeightedL2 ? std::sqrt(sum) : sum;
}

/*
{
  "責務": { "evaluate_move": "指し手が分かる場合の BoardDelta を計算する（成る手は PromotionDelta を足す）" },
  "処理": ["2局面の差を評価する", "成る手なら PromotionDelta の絶対値の合計を成り成分に足す"],
  "引数": { "position": "着手前の局面", "move": "合法手", "before": "着手前の特徴量", "after": "着手後の特徴量" },
  "戻り値": { "signature": "成分内訳と総量" }
}
*/
DynamicSignature BoardDeltaEvaluator::evaluate_move(const Position& position, const shogi::Move& move,
                                                    const PositionFeatures& before,
                                                    const PositionFeatures& after) const {
    DynamicSignature signature = evaluate(before, after);
    if (!move.promote || !move.from)
        return signature;

    // 再利用する特徴量は promote の手だけから作る。候補の列挙はしない（合法手の再生成を避ける）。
    kadoka::mei::PromotionCandidate candidate;
    candidate.from = *move.from;
    candidate.to = move.to;
    candidate.promote_move = move;
    const auto delta = kadoka::mei::promotion_delta_features(position, candidate);

    // 方向を問わないため、符号付きの和ではなく項目ごとの絶対値を足す。
    signature.promotion_activity = std::abs(delta.mobility_gain) + std::abs(delta.control_gain) +
                                   std::abs(delta.tactical_gain) + std::abs(delta.king_pressure_gain) +
                                   std::abs(delta.survival_gain) + std::abs(delta.lost_native_movement);
    signature.normalized[static_cast<std::size_t>(DeltaComponent::Promotion)] +=
        signature.promotion_activity / kPromotionActivityScale;
    combine(signature);
    return signature;
}

/*
{
  "責務": { "evaluate": "2局面から直接 BoardDelta を計算する（特徴量の抽出を含む）" },
  "処理": ["両局面の特徴量を抽出する", "特徴量の版の evaluate に渡す"],
  "引数": {
    "before": "着手前の局面",
    "after": "着手後の局面"
  },
  "戻り値": { "signature": "成分内訳と総量" }
}
*/
DynamicSignature BoardDeltaEvaluator::evaluate(const Position& before, const Position& after) const {
    return evaluate(extract_features(before), extract_features(after));
}

/*
{
  "責務": { "weights": "設定された重みを返す" },
  "引数": {},
  "戻り値": { "weights": "成分ごとの重み" }
}
*/
const std::array<double, kDeltaComponentCount>& BoardDeltaEvaluator::weights() const noexcept {
    return weights_;
}

/*
{
  "責務": { "dataset_tags": "1着手の変化量から、データセット用のタグを作る" },
  "処理": [
    "総量が0より大きく threshold 以上なら high_transition を付ける",
    "重み付き合計の半分以上を占める成分があれば dominant:成分名 を付ける（総量が0なら付けない）"
  ],
  "引数": {
    "signature": "変化量の内訳",
    "threshold": "高遷移のしきい値（0以上の有限値）"
  },
  "戻り値": { "tags": "付けたタグの列（付与順は high_transition が先）" },
  "エラー": { "std::invalid_argument": "threshold が負または非有限のとき" }
}
*/
std::vector<std::string> dataset_tags(const DynamicSignature& signature, double threshold) {
    if (!std::isfinite(threshold) || threshold < 0.0)
        throw std::invalid_argument("dataset tag threshold must be finite and non-negative");

    std::vector<std::string> tags;
    if (signature.total > 0.0 && signature.total >= threshold)
        tags.emplace_back("high_transition");

    // 重み付き合計の半分以上を占める成分があれば、その成分を支配的な変化として付ける。
    if (signature.total > 0.0) {
        std::size_t best = 0;
        for (std::size_t index = 1; index < kDeltaComponentCount; ++index) {
            if (signature.weighted[index] > signature.weighted[best])
                best = index;
        }
        if (signature.weighted[best] >= 0.5 * signature.total) {
            const auto name = component_name(static_cast<DeltaComponent>(best));
            tags.push_back("dominant:" + std::string(name));
        }
    }
    for (const DeltaComponent component :
         {DeltaComponent::Material, DeltaComponent::Control, DeltaComponent::Mobility}) {
        if (signature.normalized[static_cast<std::size_t>(component)] >= kExplosionThreshold)
            tags.push_back(std::string(component_name(component)) + "_explosion");
    }
    return tags;
}

/*
{
  "責務": { "transition_tags": "指し手の種類から、遷移のデータセット用タグを作る" },
  "引数": { "position": "着手前の局面", "move": "合法手" },
  "戻り値": { "tags": "capture・drop・promotion・check の順" }
}
*/
std::vector<std::string> transition_tags(const Position& position, const shogi::Move& move) {
    std::vector<std::string> tags;
    if (move.from && !position.at(move.to).empty())
        tags.emplace_back("capture");
    if (move.is_drop())
        tags.emplace_back("drop");
    if (move.promote)
        tags.emplace_back("promotion");
    const Position next = position.after_move(move);
    if (shogi::is_in_check(next, next.side_to_move()))
        tags.emplace_back("check");
    return tags;
}

} // namespace kadoka::dynamic_machine
