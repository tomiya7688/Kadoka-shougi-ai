#include "kadoka/specialty/piece_symmetry_objective.hpp"

namespace kadoka::specialty {
namespace {

// 盤の筋の数（1..9）
constexpr int kFiles = 9;
// 盤の段の数（1..9）
constexpr int kRanks = 9;

// {
//   責務: [same_piece: 2つのマスの駒が種類と手番の両方で一致するかを判定する],
//   処理: [1: 駒の種類を比べる] [2: 手番を比べる],
//   引数: [a: 比べる駒] [b: 比べる駒],
//   戻り値: [same: 一致すればtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_piece(const shogi::Piece& a, const shogi::Piece& b) {
    return a.type == b.type && a.color == b.color;
}

} // namespace

// {
//   責務: [evaluate: 候補の手先の局面の左右対称度を評価する],
//   処理: [1: 全81マスについて筋 f と 10-f の駒を比べ一致数を数える] [2: 一致率を求める] [3: 2*一致率-1 を score にし結果を検査する],
//   引数: [candidate: 候補の文脈（after の局面を使う）] [episode: 対局状態（使わない）],
//   戻り値: [result: score は [-1,1]、confidence は 1.0、metrics は symmetry（一致率）],
//   副作用: [なし],
//   エラー: [結果が範囲外なら invalid_argument]
// }
ObjectiveResult PieceSymmetryObjective::evaluate(const CandidateContext& candidate, const EpisodeState& episode) const {
    // 1-ply かつ stateless のため、対局状態は読まない
    static_cast<void>(episode);

    const shogi::Position& after = candidate.after;
    int matched = 0;
    for (int rank = 1; rank <= kRanks; ++rank) {
        for (int file = 1; file <= kFiles; ++file) {
            const int mirror_file = (kFiles + 1) - file;
            const shogi::Piece& left =
                after.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            const shogi::Piece& right =
                after.at(shogi::Square{static_cast<std::uint8_t>(mirror_file), static_cast<std::uint8_t>(rank)});
            if (same_piece(left, right))
                ++matched;
        }
    }

    const double symmetry = static_cast<double>(matched) / static_cast<double>(kFiles * kRanks);
    ObjectiveResult result;
    result.score = 2.0 * symmetry - 1.0;
    result.confidence = 1.0;
    result.metrics.push_back(Metric{"symmetry", symmetry});
    validate_objective_result(result);
    return result;
}

} // namespace kadoka::specialty
