#pragma once

// {
//   責務: [炭素呼吸の守備構造モデル（Diamond Territory・守備結合グラフ・Carbon State・資源配分・崩壊予測・再結晶化・受け方の判断）を純粋関数として提供する],
//   依存: [kadoka_shogi_core（局面・攻撃判定）]
// }

#include "kadoka/attack.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::carbon {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kCarbonBreathingId = "carbon_breathing";

// ダイヤモンド美濃の基準の金銀の数（3八銀・4七銀・4九金・5八金）
inline constexpr int kDiamondReferenceCount = 4;

// 守備結合グラフで扱う守備駒の上限（玉に近い順に採用し、超えた分は無視する）
inline constexpr std::size_t kMaxDefenders = 12; // 初期値 #339

// 攻撃資源（未固定の金銀）がこの数より少ないと、新たな結合を組まない
inline constexpr int kMinAttackResources = 2; // 初期値 #339

// 1局中の結合手（囲いを増やす手）の上限。超えたら、相手が攻めていても補強しない
inline constexpr int kCompletionTempoCap = 6; // 初期値 #339

// 再結晶化の候補ごとの目標の駒数（玉の連結成分を、この数まで組み直す）
inline constexpr int kRecrystallizeSmallCluster = 3;     // 初期値 #339
inline constexpr int kRecrystallizeAlternateMino = 4;    // 初期値 #339
inline constexpr int kRecrystallizeEmergencyShelter = 2; // 初期値 #339
inline constexpr int kRecrystallizeUpperStructure = 5;   // 初期値 #339

/* {
  "責務": { "CarbonState": "炭素（金銀）の用途の状態を表す。Carbon State の11状態に対応する" },
  "値": {
    "FreeCarbon": "まだ用途を固定していない金銀",
    "MinoSeed": "美濃の核（基準の金銀が1枚）",
    "Bonding": "基準の金銀が2枚以上で、まだ完成していない",
    "Diamond": "ダイヤモンド美濃が完成し、攻撃を受けていない",
    "Compressed": "完成しているが、攻撃を受けて耐圧中",
    "Defect": "結合に弱点（未支持の守備駒・崩壊の危険）がある",
    "Fracture": "囲いが破壊された",
    "Recrystallizing": "崩れた後の再構築中",
    "Sublimation": "守備駒を攻撃へ放出中",
    "Descendant": "ダイヤモンド由来の中終盤（呼び出し側が指定する）",
    "Outside": "玉が盤上に無い"
  }
}
*/
enum class CarbonState : std::uint8_t {
    FreeCarbon,
    MinoSeed,
    Bonding,
    Diamond,
    Compressed,
    Defect,
    Fracture,
    Recrystallizing,
    Sublimation,
    Descendant,
    Outside,
};

/* {
  "責務": { "PressureResponse": "相手の攻撃圧に対する受け方の選択を表す" },
  "値": {
    "ContinueBonding": "結合を続ける",
    "ReinforceDefect": "弱点を補強する",
    "EvacuateKing": "玉を退避させる",
    "ExchangeAttacker": "攻め駒を交換する",
    "ReleaseDefender": "守備駒を攻撃へ放出する",
    "AbandonDiamond": "ダイヤモンド美濃を諦める"
  }
}
*/
enum class PressureResponse : std::uint8_t {
    ContinueBonding,
    ReinforceDefect,
    EvacuateKing,
    ExchangeAttacker,
    ReleaseDefender,
    AbandonDiamond,
};

/* {
  "責務": { "CarbonFlags": "局面の外から与える、Carbon State の補助的な状態フラグを保持する" },
  "フィールド": {
    "fractured": "直前に囲いが破壊されたか",
    "rebuilding": "再結晶化の途中か",
    "releasing": "守備駒を攻撃へ放出している途中か",
    "descendant": "ダイヤモンド由来の中終盤か（呼び出し側が判定する）"
  },
  "補足": ["既定値はすべて偽。フラグは履歴を持つ呼び出し側が与え、モデルは局面だけからは推測しない"]
}
*/
struct CarbonFlags {
    bool fractured = false;
    bool rebuilding = false;
    bool releasing = false;
    bool descendant = false;
};

/* {
  "責務": { "DiamondTerritory": "ダイヤモンド美濃の基準の金銀との一致度（DiamondAffinity D(position)）を保持する" },
  "フィールド": {
    "matched": "基準の金銀と同じ種類の駒が基準の升にある数（0〜4）",
    "total": "基準の金銀の数（常に4）",
    "affinity": "matched / total（0〜1）。部分形成もこの値で評価する",
    "complete": "4枚とも一致して完成しているか"
  },
  "補足": ["基準の升は本文の3八銀・4七銀・4九金・5八金を先手側の視点で置いたもの（初期値 #339）。後手側は盤の向きを反転して使う"]
}
*/
struct DiamondTerritory {
    int matched = 0;
    int total = kDiamondReferenceCount;
    double affinity = 0.0;
    bool complete = false;
};

/* {
  "責務": { "BondNode": "守備結合グラフの1頂点（玉または守備駒）を表す" },
  "フィールド": {
    "square": "頂点の升",
    "is_king": "玉かどうか",
    "attacked": "相手の駒に攻撃されているか",
    "degree": "同じ側の隣接する頂点（玉を含む）の数",
    "recapture_support": "味方の駒の利きがこの升に届くか（取られた後に取り返せるかの近似。仮の定義 #339）"
  }
}
*/
struct BondNode {
    shogi::Square square{};
    bool is_king = false;
    bool attacked = false;
    int degree = 0;
    bool recapture_support = false; // 味方の利きがある（仮の定義。固定の結合を取り返す辺の近似）#339
};

/* {
  "責務": { "BondGraph": "玉と守備駒を頂点、隣接を支持の辺とする守備結合グラフと、その指標を保持する" },
  "フィールド": {
    "king_present": "玉が盤上にあるか（無ければ頂点は空）",
    "king_attacked": "玉が攻撃されているか",
    "nodes": "頂点の列。玉が先頭にある（玉が無い時は空）",
    "adjacency": "頂点ごとの隣接する頂点の番号の列",
    "edge_count": "辺の数",
    "bond_density": "辺の数 / 頂点対の数（0〜1）",
    "min_cut": "守備駒を取り除いて、玉と繋がらない守備駒を作るのに必要な最小数。無い時は守備駒の数",
    "critical_redundancy": "どの守備駒を1枚取り除いても、残りの守備駒が玉と繋がり続ける割合（0〜1）",
    "local_overload": "攻撃されていて支持が1以下の守備駒の数",
    "unsupported_defenders": "隣接する味方の頂点が無い守備駒の数",
    "attacked_defenders": "攻撃されている守備駒の数",
    "unrecaptured_attacked_defenders": "攻撃されていて、味方の利きで取り返せない守備駒の数（取り返しの辺が無い近似。仮の定義 #339）",
    "fracture_risk": "(未支持 + 過負荷) / 守備駒の数（0〜1）",
    "escape_squares": "玉の隣（盤内）の空き升の数",
    "protected_escape_squares": "escape_squares のうち、玉を除く守る側の金・銀の利きが届く升の数（脱出路の保護の辺）"
  },
  "補足": ["守備駒は玉から Chebyshev 距離2以内の金銀で、玉に近い順に kMaxDefenders 枚まで採用する"]
}
*/
struct BondGraph {
    bool king_present = false;
    bool king_attacked = false;
    std::vector<BondNode> nodes{};
    std::vector<std::vector<std::size_t>> adjacency{};
    int edge_count = 0;
    double bond_density = 0.0;
    int min_cut = 0;
    double critical_redundancy = 1.0;
    int local_overload = 0;
    int unsupported_defenders = 0;
    int attacked_defenders = 0;
    int unrecaptured_attacked_defenders = 0; // 攻撃され、取り返せない守備駒の数 #339
    double fracture_risk = 0.0;
    int escape_squares = 0;           // 玉の隣の空き升の数（脱出路の保護の辺の対象）
    int protected_escape_squares = 0; // 玉を除く守る側の金銀の利きが届く脱出路の数
};

/* {
  "責務": { "AllocationTerms": "金銀を囲いへ入れる価値の各項を保持する（AllocationValue の入力）" },
  "フィールド": {
    "king_safety_gain": "玉の安全性の上昇（cp）",
    "long_horizon_survival_gain": "長期の生存の上昇（cp）",
    "opponent_attack_suppression": "相手の攻めの抑制（cp）",
    "familiarity": "その形の習熟（cp）",
    "attack_resource_loss": "攻撃資源の損失（cp）。減点",
    "completion_tempo": "完成までの手数（cp）。減点",
    "initiative_loss": "主導権の損失（cp）。減点",
    "flexibility_loss": "形の柔軟性の損失（cp）。減点"
  },
  "補足": ["各項の係数は初期値 #339。評価は Core の局面からのみ推定する"]
}
*/
struct AllocationTerms {
    double king_safety_gain = 0.0;
    double long_horizon_survival_gain = 0.0;
    double opponent_attack_suppression = 0.0;
    double familiarity = 0.0;
    double attack_resource_loss = 0.0;
    double completion_tempo = 0.0;
    double initiative_loss = 0.0;
    double flexibility_loss = 0.0;
};

/* {
  "責務": { "FracturePrediction": "次に崩れる地点・崩壊までの手数・必要な攻撃資源・脱出路・反撃の窓を保持する" },
  "フィールド": {
    "next_break_node": "次に崩れやすい頂点の番号（崩れやすい点が無ければ空）",
    "moves_to_fracture": "臨界の崩壊までの予測手数。崩れの危険が無い時は -1",
    "attacker_resources_needed": "崩壊させるのに必要な攻撃資源の数（min_cut）",
    "escape_available": "玉の隣に、攻撃されていない空きの升があるか",
    "counterattack_window": "反撃の窓の手数の予測（脱出路があれば2、無ければ0）"
  }
}
*/
struct FracturePrediction {
    std::optional<std::size_t> next_break_node{};
    int moves_to_fracture = -1;
    int attacker_resources_needed = 0;
    bool escape_available = false;
    int counterattack_window = 0;
};

/* {
  "責務": { "RebuildOption": "崩れた後の再結晶化の候補1件を保持する" },
  "フィールド": {
    "name": "候補の名前（smaller_cluster・alternate_mino・emergency_shelter・upper_structure）",
    "target_size": "候補の目標の駒数（玉を含む）",
    "rebuild_cost": "目標へ届かせるための組み直しの数（目標の数 - 残りの連結成分の数。0以上）",
    "survival_value": "残った連結成分のうち目標に含まれる数（生存価値の代理）"
  }
}
*/
struct RebuildOption {
    std::string name;
    int target_size = 0;
    int rebuild_cost = 0;
    int survival_value = 0;
};

/* {
  "責務": { "PressureInputs": "受け方の選択に使う、相手の攻撃圧と資源の状態を保持する" },
  "フィールド": {
    "king_attacked": "玉が攻撃されているか",
    "attacked_defenders": "攻撃されている守備駒の数",
    "fracture_risk": "崩れの危険（0〜1）",
    "attack_resources_left": "未固定の攻撃資源の数",
    "completion_possible": "完成が見込めるか",
    "bond_allowed": "結合を続けてよいか（fortify_allowed の結果）"
  }
}
*/
struct PressureInputs {
    bool king_attacked = false;
    int attacked_defenders = 0;
    double fracture_risk = 0.0;
    int attack_resources_left = 0;
    bool completion_possible = false;
    bool bond_allowed = false;
};

// {
//   責務: [compute_diamond_territory: 指定側の金銀と基準のダイヤモンド美濃の一致度（DiamondAffinity）を求める],
//   処理: [1: 基準の4升を指定側の視点で求める] [2: 各升に同じ種類の金銀があるかを数える] [3: 一致数から affinity と完成の有無を求める],
//   引数: [position: 局面（変更しない）] [side: 評価する側],
//   戻り値: [territory: 一致度],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] DiamondTerritory compute_diamond_territory(const shogi::Position& position, shogi::Color side);

// {
//   責務: [build_bond_graph: 指定側の玉と守備駒から守備結合グラフと各指標を作る],
//   処理: [1: 玉を探し、無ければ空のグラフを返す] [2: 玉に近い金銀を守備駒として採用する] [3: 隣接を辺にして連結と攻撃の状態を求める] [4: 最小カット・冗長性・過負荷・崩れの危険を求める],
//   引数: [position: 局面（変更しない）] [side: 守る側],
//   戻り値: [graph: 守備結合グラフ],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] BondGraph build_bond_graph(const shogi::Position& position, shogi::Color side);

// {
//   責務: [classify_carbon_state: 一致度・結合グラフ・補助フラグから Carbon State を決める],
//   処理: [1: 玉が無ければ Outside] [2: 破壊・放出・再構築・由来のフラグを順に見る] [3: 完成の有無と攻撃・崩れの危険で Diamond・Compressed・Defect を決める] [4: 一致数で MinoSeed・Bonding・FreeCarbon を決める],
//   引数: [territory: 一致度] [graph: 守備結合グラフ] [flags: 補助フラグ],
//   戻り値: [state: 炭素の状態],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] CarbonState classify_carbon_state(const DiamondTerritory& territory, const BondGraph& graph,
                                                const CarbonFlags& flags);

// {
//   責務: [allocation_value: 金銀を囲いへ入れる価値（AllocationValue）を求める],
//   処理: [1: 利得の各項を足す] [2: 減点の各項を引く],
//   引数: [terms: 価値の各項],
//   戻り値: [value: AllocationValue（cp）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double allocation_value(const AllocationTerms& terms);

// {
//   責務: [estimate_allocation_terms: 結合の前後の局面から価値の各項を推定する],
//   処理: [1: 一致数の増分を玉の安全性と攻撃資源の損失に割り当てる] [2: 連結の冗長性を長期の生存に割り当てる] [3: 完成までの手数を減点にする],
//   引数: [before: 結合前の一致度] [after: 結合後の一致度] [after_graph: 結合後の守備結合グラフ] [tempo_used: 既に使った結合手数],
//   戻り値: [terms: 価値の各項],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] AllocationTerms estimate_allocation_terms(const DiamondTerritory& before, const DiamondTerritory& after,
                                                        const BondGraph& after_graph, int tempo_used);

// {
//   責務: [should_allocate_bond: 価値と攻撃資源から、金銀を囲いへ入れてよいかを決める],
//   処理: [1: 価値が正であることを確かめる] [2: 攻撃資源が kMinAttackResources 以上あることを確かめる],
//   引数: [value: AllocationValue] [attack_resources_left: 未固定の攻撃資源の数],
//   戻り値: [allowed: 両方満たせば true],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool should_allocate_bond(double value, int attack_resources_left);

// {
//   責務: [fortify_allowed: 囲いを増やす手を許してよいかを決める（無限補強の禁止）],
//   処理: [1: 玉が無ければ偽] [2: 結合の手数が kCompletionTempoCap に達していれば偽] [3: 完成済みで崩れの危険が無ければ偽] [4: それ以外は真],
//   引数: [territory: 一致度] [graph: 守備結合グラフ] [bond_moves_used: 既に使った結合手数],
//   戻り値: [allowed: 補強してよければ true],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool fortify_allowed(const DiamondTerritory& territory, const BondGraph& graph, int bond_moves_used);

// {
//   責務: [predict_fracture: 次に崩れる地点と崩壊までの手数、脱出路を予測する],
//   処理: [1: 崩れ点の得点（未支持2点・攻撃1点・支持1以下1点）が最大の守備駒を選ぶ] [2: 崩れの危険があれば min_cut を手数にする] [3: 玉の隣の攻撃されていない空き升を探す],
//   引数: [position: 局面（変更しない）] [side: 守る側] [graph: 守備結合グラフ],
//   戻り値: [prediction: 崩壊の予測],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] FracturePrediction predict_fracture(const shogi::Position& position, shogi::Color side,
                                                  const BondGraph& graph);

// {
//   責務: [recrystallization_options: 崩れた後に玉の連結成分から組み直す候補を列挙する],
//   処理: [1: 玉と繋がる頂点数（残った連結成分）を求める] [2: 4候補それぞれの組み直し数と生存価値を求める],
//   引数: [graph: 守備結合グラフ],
//   戻り値: [options: 候補の列（smaller_cluster・alternate_mino・emergency_shelter・upper_structure の順）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<RebuildOption> recrystallization_options(const BondGraph& graph);

// {
//   責務: [choose_pressure_response: 攻撃圧に応じた受け方を選ぶ（硬さだけで受け続けない）],
//   処理: [1: 攻撃が無ければ結合を続けるか放出する] [2: 玉が攻撃されていれば崩れの危険で退避か攻め駒交換] [3: 崩れの危険があれば弱点を補強] [4: 資源不足なら放出、完成不能なら諦める],
//   引数: [inputs: 攻撃圧と資源の状態],
//   戻り値: [response: 受け方],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] PressureResponse choose_pressure_response(const PressureInputs& inputs);

// {
//   責務: [should_release_defender: 安全になり守備駒を攻撃へ放出してよいかを決める],
//   処理: [1: 攻撃された守備駒が無いこと] [2: 玉が攻撃されていないこと] [3: 崩れの危険が無いこと] を全て満たすかを見る,
//   引数: [graph: 守備結合グラフ],
//   戻り値: [release: 放出してよければ true],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool should_release_defender(const BondGraph& graph);

// {
//   責務: [counterattack_candidates: 攻撃されていない守備駒のうち、合法手で相手玉の隣接升へ動けるものの数を求める（攻撃への転用の候補）],
//   処理: [1: 相手玉を探し、無ければ0を返す] [2: 指定側が手番の局面で合法手を生成する] [3: 攻撃されていない守備駒の升から相手玉の隣接升への合法手を数える（同じ駒は1枚と数える）],
//   引数: [position: 局面（変更しない）] [side: 守る側] [graph: 守備結合グラフ],
//   戻り値: [count: 反撃に動ける守備駒の数],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int counterattack_candidates(const shogi::Position& position, shogi::Color side, const BondGraph& graph);

// {
//   責務: [state_name: Carbon State の表示名を返す],
//   引数: [state: 炭素の状態],
//   戻り値: [name: 英字の名前（ログ用）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string state_name(CarbonState state);

} // namespace kadoka::carbon
