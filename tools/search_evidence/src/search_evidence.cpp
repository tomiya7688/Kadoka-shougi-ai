#include "kadoka/search_evidence/search_evidence.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::search_evidence {

/* {
  "責務": { "validate_search_evidence": "SearchEvidence が共通契約を満たすか検査する" },
  "処理": [
    "depth が負でないことを確かめる",
    "uncertainty が有限かつ0以上であることを確かめる",
    "pv の各手が空の駒打ちでないことを確かめる"
  ],
  "引数": { "evidence": "検査する探索結果" },
  "戻り値": [],
  "副作用": { "なし": "引数を変更しない" },
  "エラー": {
    "std::invalid_argument": "depth が負、uncertainty が NaN・無限大・負、または pv に駒種が無い駒打ちがある場合"
  }
} */
void validate_search_evidence(const SearchEvidence& evidence) {
    // 深さは探索で進めた手数なので負にはならない
    if (evidence.depth < 0)
        throw std::invalid_argument("search evidence depth must not be negative");

    // NaN と無限大は比較で通ってしまうため、有限性を先に確かめる
    if (!std::isfinite(evidence.uncertainty) || evidence.uncertainty < 0.0)
        throw std::invalid_argument("search evidence uncertainty must be finite and non-negative");

    // 駒打ちは駒種が必要。駒種 None の駒打ちは指せない手なので拒否する
    for (const Move& move : evidence.pv) {
        if (move.is_drop() && move.drop_piece == shogi::PieceType::None)
            throw std::invalid_argument("search evidence pv contains a drop without piece type");
    }
}

} // namespace kadoka::search_evidence
