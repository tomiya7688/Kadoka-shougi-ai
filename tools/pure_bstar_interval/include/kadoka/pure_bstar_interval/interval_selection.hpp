#pragma once

// {
//   責務: [候補ごとの楽観・悲観の境界を保持し、厳密な境界だけで最良候補の分離を判定する、ゲーム非依存の区間選択を提供する],
//   依存: [標準ライブラリのみ（局面・合法手・評価は含まない）]
// }

#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kadoka::pure_bstar_interval {

/*
{
  "責務": { "BoundKind": "区間の境界が厳密か経験的かを表す" },
  "補足": [
    "Exact は、評価の上限・下限が理論上の境界として与えられたことを表す",
    "Empirical は、標本や測定から推定した区間であり、証明には使わない（#553 の設計）"
  ]
}
*/
enum class BoundKind : unsigned char {
    Exact,
    Empirical,
};

/*
{
  "責務": { "CandidateInterval": "1候補の悲観（下限）と楽観（上限）の区間を保持する" },
  "フィールド": {
    "pessimistic": "候補の値の下限（悲観側）",
    "optimistic": "候補の値の上限（楽観側）",
    "kind": "境界が厳密か経験的か"
  },
  "補足": [
    "有効な区間は、値が有限で pessimistic <= optimistic を満たす",
    "区間の検査は validate_interval と select_separated_best が行う"
  ]
}
*/
struct CandidateInterval {
    double pessimistic = 0.0;
    double optimistic = 0.0;
    BoundKind kind = BoundKind::Empirical;
};

/*
{
  "責務": { "SeparationResult": "最良候補の分離を判定した結果を表す" },
  "フィールド": {
    "proven": "全候補が厳密な境界を持ち、最良候補の下限が他候補の上限を厳密に超えたか",
    "best": "proven が真の時の最良候補の添字。偽の時は無し"
  },
  "補足": [
    "経験的な区間が1つでも含まれる時、proven は必ず偽になる",
    "best が無いことは、最良候補が無いことを意味しない。証明できないことだけを意味する"
  ]
}
*/
struct SeparationResult {
    bool proven = false;
    std::optional<std::size_t> best;
};

/*
{
  "責務": { "validate_interval": "区間が有効かを検査し、無効なら例外を送出する" },
  "処理": [
    "1: 悲観・楽観の値が有限かを確かめる",
    "2: 悲観が楽観以下かを確かめる",
    "3: 無効なら std::invalid_argument を送出する"
  ],
  "引数": { "interval": "検査する区間" },
  "戻り値": "なし（無効な時は例外）",
  "エラー": "std::invalid_argument（値が有限でない、または悲観が楽観より大きい）"
}
*/
inline void validate_interval(const CandidateInterval& interval) {
    if (!std::isfinite(interval.pessimistic) || !std::isfinite(interval.optimistic)) {
        throw std::invalid_argument("区間の境界は有限の値が必要です");
    }
    if (interval.pessimistic > interval.optimistic) {
        throw std::invalid_argument("区間の悲観は楽観以下が必要です");
    }
}

/*
{
  "責務": { "overlaps": "2つの閉区間が共通の値を持つかを判定する" },
  "処理": [
    "1: 一方の悲観が他方の楽観以下なら重なると判定する",
    "2: 両方向の条件を満たす時だけ真を返す"
  ],
  "引数": { "a": "1つ目の区間", "b": "2つ目の区間" },
  "戻り値": "重なる時は真。端の一致も重なりとする",
  "エラー": "std::invalid_argument（どちらかが無効な区間の時）"
}
*/
inline bool overlaps(const CandidateInterval& a, const CandidateInterval& b) {
    validate_interval(a);
    validate_interval(b);
    return a.pessimistic <= b.optimistic && b.pessimistic <= a.optimistic;
}

/*
{
  "責務": { "select_separated_best": "全候補が厳密な境界を持ち、1候補の下限が他の全候補の上限を厳密に超える時だけ、その候補を証明付きの最良として返す" },
  "処理": [
    "1: 全候補を検査し、無効な区間があれば例外を送出する",
    "2: 経験的な区間が1つでもあれば、証明せずに未確定を返す",
    "3: 候補が空なら未確定を返す",
    "4: 各候補について、他の全候補の楽観より悲観が厳密に大きいかを確かめる",
    "5: 条件を満たす候補が1つだけなら、その添字を証明付きで返す。それ以外は未確定"
  ],
  "引数": { "candidates": "候補ごとの区間の列" },
  "戻り値": "証明が成立した時は proven が真と best の添字。成立しない時は proven が偽",
  "エラー": "std::invalid_argument（無効な区間を含む時）",
  "補足": [
    "候補が1つだけの時は、比較相手が無いため厳密な境界があれば証明付きで返す",
    "等号の時は分離と見なさない。同点の候補は証明が成立しない"
  ]
}
*/
inline SeparationResult select_separated_best(const std::vector<CandidateInterval>& candidates) {
    for (const CandidateInterval& candidate : candidates) {
        validate_interval(candidate);
    }
    SeparationResult result;
    if (candidates.empty()) {
        return result;
    }
    for (const CandidateInterval& candidate : candidates) {
        if (candidate.kind != BoundKind::Exact) {
            return result;
        }
    }
    std::optional<std::size_t> found;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        bool separated = true;
        for (std::size_t j = 0; j < candidates.size() && separated; ++j) {
            if (j != i && !(candidates[i].pessimistic > candidates[j].optimistic)) {
                separated = false;
            }
        }
        if (separated) {
            if (found.has_value()) {
                // 2つ以上が分離することは、厳密な区間では起こらない。安全側で証明を取り消す。
                return SeparationResult{};
            }
            found = i;
        }
    }
    if (found.has_value()) {
        result.proven = true;
        result.best = found;
    }
    return result;
}

} // namespace kadoka::pure_bstar_interval
