#pragma once

/* {
  "責務": "固定 SFEN 集合の局面から対局を実行し、攻撃性能の記録を作る層を提供する",
  "依存": ["kadoka_shogi_core", "kadoka_shogi_alpha_beta", "attack_metrics.hpp"],
  "補足": ["着手は差し替え可能な関数で受け取る。つめるやつ（#196）とかたいやつ（#200）はここに接続する", "関連 Issue は #195"]
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack_metrics/attack_metrics.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <functional>
#include <istream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::attack_metrics {

// 独立検査で詰みの有無を調べる手数の上限（3手詰まで）
inline constexpr int kTruthMatePlies = 3;

/* {
  "責務": "固定 SFEN 集合の1局面を表す",
  "フィールド": {
    "id": "局面の識別子",
    "mate_plies": "独立検査の詰み手数（1 か 3。0 は3手以内に詰みなし）",
    "sfen": "攻撃側が手番の SFEN"
  }
} */
struct AttackPosition {
    std::string id;
    int mate_plies = 0;
    std::string sfen;
};

/* {
  "責務": "着手の関数が1手番で返す内容を表す",
  "フィールド": {
    "move": "指す手（指せない場合は nullopt）",
    "claimed_mate_plies": "詰みを主張する場合の手数（主張しないなら nullopt）",
    "nodes": "この手番の探索ノード数"
  }
} */
struct Decision {
    std::optional<shogi::Move> move;
    std::optional<int> claimed_mate_plies;
    std::int64_t nodes = 0;
};

// 局面を受け取り着手を返す関数。攻撃側と守備側の接続口
using Policy = std::function<Decision(const shogi::Position&)>;

/* {
  "責務": "αβ探索を使う基準探索の着手関数を作る",
  "引数": {
    "evaluator": "葉の評価関数（返した関数より長く生存すること）",
    "options": "探索の上限"
  },
  "戻り値": "Policy。詰み点が出た時は詰み手数を主張する",
  "エラー": "options が不正なら、呼び出し時に invalid_argument"
} */
[[nodiscard]] Policy make_search_policy(const alpha_beta::Evaluator& evaluator,
                                        const alpha_beta::SearchOptions& options);

/* {
  "責務": "手番側が指定手数以内に相手を詰ませられるかを、全ての手を調べて独立に検査する",
  "引数": {
    "position": "攻撃側が手番の局面",
    "plies": "手数の上限（1以上。偶数は1つ下の奇数と同じ）"
  },
  "戻り値": "詰ませられるなら true",
  "補足": ["王手でない手も含める", "王手でなく合法手が無い状態は詰みに数えない"]
} */
[[nodiscard]] bool can_force_mate(const shogi::Position& position, int plies);

/* {
  "責務": "SFEN を盤の180度回転と先後の入れ替えで反転する",
  "引数": {"sfen": "元の SFEN"},
  "戻り値": "反転した SFEN",
  "エラー": "SFEN として不正なら invalid_argument"
} */
[[nodiscard]] std::string mirror_sfen(std::string_view sfen);

/* {
  "責務": "固定 SFEN 集合（id、詰み手数、SFEN のタブ区切り）を読み込む",
  "引数": {"input": "入力。空行と # で始まる行は読み飛ばす"},
  "戻り値": "局面の列",
  "エラー": "列の不足、手数が 0/1/3 以外、id の重複、不正な SFEN は invalid_argument"
} */
[[nodiscard]] std::vector<AttackPosition> load_positions(std::istream& input);

/* {
  "責務": "1局面から対局を実行し、攻撃性能の記録を1件作る",
  "引数": {
    "position": "固定集合の局面",
    "attacker": "手番側の着手関数",
    "defender": "相手側の着手関数",
    "max_plies": "打ち切る手数（1以上）"
  },
  "戻り値": "AttackRecord。打ち切りや着手なしは unknown。探索コストは攻撃側の手番の合計",
  "エラー": "宣言した詰み手数が独立検査と違う、合法でない手が返る、max_plies が 0 以下の場合は invalid_argument"
} */
[[nodiscard]] AttackRecord play_position(const AttackPosition& position, const Policy& attacker, const Policy& defender,
                                         int max_plies);

/* {
  "責務": "集合の全局面を、そのままと先後反転の2通りで実行する",
  "引数": {
    "positions": "固定集合",
    "attacker": "攻撃側の着手関数",
    "defender": "守備側の着手関数",
    "max_plies": "打ち切る手数"
  },
  "戻り値": "記録の列（局面ごとに2件。反転側の id は末尾が /mirror）",
  "エラー": "play_position と同じ"
} */
[[nodiscard]] std::vector<AttackRecord> run_positions(std::span<const AttackPosition> positions, const Policy& attacker,
                                                      const Policy& defender, int max_plies);

} // namespace kadoka::attack_metrics
