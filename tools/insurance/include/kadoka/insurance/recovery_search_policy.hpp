#pragma once
/* {
  "責務": "[RecoverySearchPolicy: 復旧探索の候補手の並べ順（王の逃走、脅威の除去、交換・単純化、反王手、取り返し、退避）を純粋に決める。探索本体（AlphaBeta）への接続は含まない]",
  "依存": "[標準ライブラリのみ]"
} */

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::insurance {

/* {
  "責務": "[RecoveryMoveKind: 復旧探索で優先する手の種類を表す。値の順が優先順（先ほど高い）]",
  "値": "[KingEscape: 王の逃走] [ThreatRemoval: 脅威の除去] [ExchangeSimplification: 交換・単純化] [CounterCheck: 反王手] [RecaptureMaterialRecovery: 取り返し・駒損の回復] [Retreat: 大駒などの退避]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
enum class RecoveryMoveKind : std::uint8_t {
    KingEscape,
    ThreatRemoval,
    ExchangeSimplification,
    CounterCheck,
    RecaptureMaterialRecovery,
    Retreat,
};

/* {
  "責務": "[recovery_move_kind_name: 復旧探索の手の種類の表示用の識別子を返す]",
  "処理": "[1: 種類を名前へ写す]",
  "引数": "[kind: 手の種類]",
  "戻り値": "[name: 英語の識別子（例 KingEscape）]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
[[nodiscard]] std::string_view recovery_move_kind_name(RecoveryMoveKind kind);

/* {
  "責務": "[recovery_move_priority: 手の種類の優先順位（0が最優先）を返す]",
  "処理": "[1: 種類の列挙値をそのまま順位にする（値の順が優先順）]",
  "引数": "[kind: 手の種類]",
  "戻り値": "[rank: 0以上の順位。小さいほど先に探す]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
[[nodiscard]] std::size_t recovery_move_priority(RecoveryMoveKind kind);

/* {
  "責務": "[order_recovery_moves: 復旧探索の候補手の種類の列を、優先順位の高い順に並べた添字の列へ変換する]",
  "処理": "[1: 各種類の順位を検査する] [2: 順位の小さい順に安定して並べ替える] [3: 元の添字の列を返す]",
  "引数": "[kinds: 候補手の種類の列（探索の生成順）]",
  "戻り値": "[order: 優先順の添字の列。同順位は元の順を保つ]",
  "副作用": "[なし]",
  "エラー": "[範囲外の種類があれば invalid_argument]",
  "補足": "[並べ替えるだけで、手の値や合法性は見ない。最終の評価は基準の評価器で比べる]"
} */
[[nodiscard]] std::vector<std::size_t> order_recovery_moves(std::span<const RecoveryMoveKind> kinds);

} // namespace kadoka::insurance
