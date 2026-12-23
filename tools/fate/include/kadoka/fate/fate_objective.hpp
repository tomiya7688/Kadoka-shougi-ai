#pragma once

/*
{
  "責務": {
    "fate_objective": "相手の未来の前提を壊す手を、Criticality と FateBreakScore で評価し、安全床の内で選ぶ（#387 の v0 の目的関数）"
  },
  "依存": ["kadoka_shogi_fate（fate_graph.hpp の FateGraph）", "標準ライブラリのみ"],
  "補足": [
    "候補手の base_score と invalidated_keys は呼び出し側が作る。invalidated_keys は候補手で壊れる前提キーの一覧（安価な無効化判定の結果）",
    "局面の読み取りだけを行い、グラフと候補を変更しない"
  ]
}
*/

#include "kadoka/fate/fate_graph.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::fate {

/*
{
  "責務": { "FateObjectiveConfig": "目的関数の数値と予算、安全床の設定を保持する" },
  "フィールド": {
    "destroy_epsilon": "DestroyCost の 0 除算を避ける小さな正の値",
    "hypothesis_discount": "未確定の前提の信頼度に掛ける割引（0 以上 1 以下）。仮の値 #387 実測後に定義",
    "use_strength_floor": "true なら安全床を使う。false（PURE 参照向け）では全候補を対象にする",
    "floor_margin_cp": "安全床の許容差（cp）。BaseScore が最良 BaseScore - この値以上の候補だけを安全とする。仮の値 #387 実測後に定義",
    "max_root_candidates": "評価する候補手の上限 N。base_score の高い順に選ぶ"
  }
}
*/
struct FateObjectiveConfig {
    double destroy_epsilon = 1e-6;
    double hypothesis_discount = 0.5;
    bool use_strength_floor = true;
    double floor_margin_cp = 50.0;
    std::size_t max_root_candidates = 8;
};

/*
{
  "責務": { "RootCandidate": "根の合法手1つの評価入力を表す（呼び出し側が作る）" },
  "フィールド": {
    "move_id": "候補手の識別子",
    "base_score": "通常の基礎評価（cp）",
    "invalidated_keys": "この手で壊れる前提キーの一覧。予算外・未知のキーは無視する"
  }
}
*/
struct RootCandidate {
    std::string move_id;
    double base_score = 0.0;
    std::vector<std::string> invalidated_keys;
};

/*
{
  "責務": { "CandidateFateScore": "評価した候補手1つの結果を表す" },
  "フィールド": {
    "move_id": "候補手の識別子",
    "base_score": "基礎評価（cp）",
    "fate_break_score": "FateBreakScore（前提の危険度の減少量の合計）",
    "safe": "安全床を満たすか（安全床を使わない時は常に true）"
  }
}
*/
struct CandidateFateScore {
    std::string move_id;
    double base_score = 0.0;
    double fate_break_score = 0.0;
    bool safe = false;
};

/*
{
  "責務": { "FateSelection": "候補手の選択結果を表す" },
  "フィールド": {
    "selected_index": "選ばれた候補の scores 上の添字。候補が無い時は空",
    "scores": "評価した候補の一覧（base_score の高い順、同点は入力の順）",
    "reason": "選択理由（selected・no_candidates・no_safe_candidate のいずれか）"
  }
}
*/
struct FateSelection {
    std::optional<std::size_t> selected_index;
    std::vector<CandidateFateScore> scores;
    std::string reason;
};

/*
{
  "責務": {
    "criticality_map": "予算内の前提ごとの Criticality を、指定した前提が壊れた後の状態で求める"
  },
  "処理": [
    "1: 壊れた前提を含む経路を除き、生き残った経路を未来ごとに残す",
    "2: 生き残った経路が1つも無い未来は消えたものとして扱う",
    "3: 前提ごとに Necessity（生き残った経路での含有割合の最大）・FutureDamage（value×confidence の和）・SharedDependency（依存する未来の数）を集計する",
    "4: 壊れた前提は 0、それ以外は Necessity×FutureDamage×SharedDependency×Confidence/(DestroyCost+epsilon) とする",
    "5: 未確定の前提の Confidence には hypothesis_discount を掛ける"
  ],
  "引数": {
    "graph": "予算内の FateGraph",
    "destroyed": "壊れた前提キーの一覧（予算外・未知のキーは無視する）",
    "config": "目的関数の設定"
  },
  "戻り値": {
    "criticality": "予算内の前提キーから Criticality への対応（キー順）"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "config の値が範囲外"
  },
  "補足": ["Necessity は因果の証明ではなく、経路の割合による近似である（#387 の v0 方針）"]
}
*/
std::map<std::string, double> criticality_map(const FateGraph& graph, const std::vector<std::string>& destroyed,
                                              const FateObjectiveConfig& config);

/*
{
  "責務": {
    "fate_break_score": "候補手1つが相手の未来の前提を壊す量を、前提ごとの Criticality の減少の合計で求める"
  },
  "処理": [
    "1: 壊されていない状態の Criticality を before として受け取る",
    "2: 候補の invalidated_keys のうち予算内の前提だけを壊した状態の Criticality を求める",
    "3: 予算内の前提ごとに before - after を求めて合計する"
  ],
  "引数": {
    "graph": "予算内の FateGraph",
    "before": "壊されていない状態の criticality_map の結果",
    "candidate": "評価する候補手",
    "config": "目的関数の設定"
  },
  "戻り値": {
    "score": "FateBreakScore（大きいほど相手の未来の前提を多く壊す）"
  },
  "副作用": {},
  "エラー": {}
}
*/
double fate_break_score(const FateGraph& graph, const std::map<std::string, double>& before,
                        const RootCandidate& candidate, const FateObjectiveConfig& config);

/*
{
  "責務": {
    "select_fate_break": "候補手を base_score の高い順に N 個まで評価し、安全床の内で FateBreakScore が最大の手を選ぶ"
  },
  "処理": [
    "1: base_score の高い順（同点は入力の順）に max_root_candidates 個まで取る",
    "2: 壊されていない状態の Criticality を1回だけ求める",
    "3: 各候補の FateBreakScore を求める",
    "4: 安全床を使う時は、最良 base_score - floor_margin_cp 以上の候補を安全とする",
    "5: 安全な候補の中で FateBreakScore が最大の手を選ぶ（同点は base_score、次に入力の順）"
  ],
  "引数": {
    "graph": "予算内の FateGraph",
    "candidates": "根の合法手の評価入力",
    "config": "目的関数の設定"
  },
  "戻り値": {
    "selection": "選ばれた候補と、評価した候補の一覧と理由"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "base_score が有限でない、または config の値が範囲外"
  }
}
*/
FateSelection select_fate_break(const FateGraph& graph, const std::vector<RootCandidate>& candidates,
                                const FateObjectiveConfig& config);

} // namespace kadoka::fate
