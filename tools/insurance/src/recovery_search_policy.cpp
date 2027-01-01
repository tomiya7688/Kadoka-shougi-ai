#include "kadoka/insurance/recovery_search_policy.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace kadoka::insurance {

namespace {

// 手の種類の数（RecoveryMoveKind の列挙数）。#388 の RecoverySearchPolicy の6種。
constexpr std::size_t kRecoveryMoveKindCount = 6;

/* {
  "責務": "[require_known_kind: 手の種類が列挙の範囲内かを確かめる]",
  "処理": "[1: 範囲外なら invalid_argument を送出する]",
  "引数": "[kind: 検査する手の種類]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外なら invalid_argument]"
} */
void require_known_kind(const RecoveryMoveKind kind) {
    if (static_cast<std::size_t>(kind) >= kRecoveryMoveKindCount)
        throw std::invalid_argument("RecoveryMoveKind の値が範囲外です");
}

} // namespace

/* {
  "責務": "[recovery_move_kind_name: 復旧探索の手の種類の表示用の識別子を返す]",
  "処理": "[1: 種類を名前へ写す]",
  "引数": "[kind: 手の種類]",
  "戻り値": "[name: 英語の識別子（例 KingEscape）]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
std::string_view recovery_move_kind_name(const RecoveryMoveKind kind) {
    require_known_kind(kind);
    switch (kind) {
    case RecoveryMoveKind::KingEscape:
        return "KingEscape";
    case RecoveryMoveKind::ThreatRemoval:
        return "ThreatRemoval";
    case RecoveryMoveKind::ExchangeSimplification:
        return "ExchangeSimplification";
    case RecoveryMoveKind::CounterCheck:
        return "CounterCheck";
    case RecoveryMoveKind::RecaptureMaterialRecovery:
        return "RecaptureMaterialRecovery";
    case RecoveryMoveKind::Retreat:
        return "Retreat";
    }
    throw std::invalid_argument("RecoveryMoveKind の値が範囲外です");
}

/* {
  "責務": "[recovery_move_priority: 手の種類の優先順位（0が最優先）を返す]",
  "処理": "[1: 種類の列挙値をそのまま順位にする（値の順が優先順）]",
  "引数": "[kind: 手の種類]",
  "戻り値": "[rank: 0以上の順位。小さいほど先に探す]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
std::size_t recovery_move_priority(const RecoveryMoveKind kind) {
    require_known_kind(kind);
    return static_cast<std::size_t>(kind);
}

/* {
  "責務": "[order_recovery_moves: 復旧探索の候補手の種類の列を、優先順位の高い順に並べた添字の列へ変換する]",
  "処理": "[1: 各種類の範囲を検査する] [2: 添字の列を作る] [3: 順位の小さい順に安定して並べ替える] [4: 添字の列を返す]",
  "引数": "[kinds: 候補手の種類の列（探索の生成順）]",
  "戻り値": "[order: 優先順の添字の列。同順位は元の順を保つ]",
  "副作用": "[なし]",
  "エラー": "[範囲外の種類があれば invalid_argument]",
  "補足": "[並べ替えるだけで、手の値や合法性は見ない。最終の評価は基準の評価器で比べる]"
} */
std::vector<std::size_t> order_recovery_moves(const std::span<const RecoveryMoveKind> kinds) {
    for (const RecoveryMoveKind kind : kinds)
        require_known_kind(kind);
    std::vector<std::size_t> order(kinds.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&kinds](const std::size_t a, const std::size_t b) {
        return recovery_move_priority(kinds[a]) < recovery_move_priority(kinds[b]);
    });
    return order;
}

} // namespace kadoka::insurance
