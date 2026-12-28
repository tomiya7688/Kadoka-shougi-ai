#pragma once

/* {
  "責務": "諸葛亮二世（#375）の中核である計画の一貫性（Plan Consistency）、計画の継続を支える Commitment、計画変更のコスト（PlanSwitchCost）、緊急時の改訂（Emergency Revision）、一貫性の集計（CoherenceScore）の純粋な計算を提供する。盤面・探索・学習には依存しない",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::plan_consistency {

/* {
  "責務": {
    "kReferenceConsistencyWeight": "PlanConsistency の重み lambda の初期値（評価値の単位。センチポーン相当）。Issue #375 の例の桁に合わせた値"
  },
  "補足": [
    "評価値の尺度は既存の整数評価（手番側視点）と同じ桁とする。調整は Benchmark（#375 の後続）で行う"
  ]
} */
inline constexpr double kReferenceConsistencyWeight = 30.0;

/* {
  "責務": {
    "kReferenceSwitchCostWeight": "PlanSwitchCost の重み mu の初期値（評価値の単位）。Issue #375 の例の桁に合わせた値"
  }
} */
inline constexpr double kReferenceSwitchCostWeight = 30.0;

/* {
  "責務": {
    "kReferenceRevisionThreshold": "反証の積算がこの値を超えたら計画の見直しを検討する閾値の初期値（Issue #375。反証の重みの単位で1.0）"
  }
} */
inline constexpr double kReferenceRevisionThreshold = 1.0;

/* {
  "責務": {
    "kReferenceInitialCommitment": "新しい計画を採用した時の Commitment の初期値（0以上1以下。Issue #375 で中立の0.5）"
  }
} */
inline constexpr double kReferenceInitialCommitment = 0.5;

/* {
  "責務": {
    "Subgoal": "計画の中間目標を1つ表す（Subgoal contract）"
  },
  "処理": [
    "識別子・達成の有無・重みを保持する"
  ],
  "フィールド": {
    "id": "表示と追跡に使う識別子（空文字は不可）",
    "achieved": "達成済みならtrue",
    "weight": "0以上の有限な重み（進捗の集計に使う）"
  }
} */
struct Subgoal {
    std::string id;
    bool achieved = false;
    double weight = 1.0;
};

/* {
  "責務": {
    "PlanState": "一度立てた計画の状態を表す（PlanState contract）。実際に指した手だけで更新し、探索の枝では更新しない（後続の接続で守る）"
  },
  "処理": [
    "計画の識別子・目的・中間目標・進捗・確信度・Commitment・証拠の積算・改訂回数を保持する",
    "validate_plan で値の範囲を検証する"
  ],
  "フィールド": {
    "plan_id": "計画の識別子（空文字は不可）",
    "objective": "計画の目的（例: 右辺から突破する）",
    "target_region": "対象の領域（例: 右辺）",
    "target_piece_or_structure": "対象の駒または囲い・構造（例: 飛車・美濃囲い。空文字は未指定として許す）",
    "preferred_patterns": "計画に沿う手の型の列（例: 歩の前進。空文字の要素は不可）",
    "forbidden_or_avoid_patterns": "計画に反するため避ける手の型の列（空文字の要素は不可）",
    "subgoals": "中間目標の列",
    "start_ply": "計画を採用した手数（0以上）",
    "progress": "進捗（0以上1以下）",
    "confidence": "確信度（0以上1以下）",
    "commitment": "継続の強さ（0以上1以下。高いほど変更しにくい）",
    "evidence_for": "計画を支持する証拠の積算（0以上）",
    "evidence_against": "計画に反する証拠の積算（0以上）",
    "revision_count": "改訂の回数（0以上）"
  }
} */
struct PlanState {
    std::string plan_id;
    std::string objective;
    std::string target_region;
    std::string target_piece_or_structure;
    std::vector<std::string> preferred_patterns;
    std::vector<std::string> forbidden_or_avoid_patterns;
    std::vector<Subgoal> subgoals;
    std::int32_t start_ply = 0;
    double progress = 0.0;
    double confidence = 0.5;
    double commitment = kReferenceInitialCommitment;
    double evidence_for = 0.0;
    double evidence_against = 0.0;
    std::int32_t revision_count = 0;
};

/* {
  "責務": {
    "validate_plan": "計画の状態が契約どおりかを検証する"
  },
  "処理": [
    "識別子が空でないかを確かめる",
    "進捗・確信度・Commitment が0以上1以下の有限値かを確かめる",
    "証拠の積算・中間目標の重みが0以上の有限値かを確かめる",
    "手数と改訂回数が0以上かを確かめる",
    "手の型の列の要素が空でないかを確かめる"
  ],
  "引数": {
    "plan": "検証する計画の状態"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "契約に反する場合は invalid_argument を送出する"
  ]
} */
void validate_plan(const PlanState& plan);

/* {
  "責務": {
    "subgoal_progress": "中間目標の重み付き達成率を返す（0以上1以下）"
  },
  "処理": [
    "達成済みの重みの合計を全体の重みの合計で割る",
    "中間目標が無い、または重みの合計が0なら0を返す"
  ],
  "引数": {
    "plan": "中間目標を持つ計画の状態（validate_plan 済みであること）"
  },
  "戻り値": {
    "progress": "重み付き達成率"
  },
  "副作用": [],
  "エラー": [
    "重みが負または非有限なら invalid_argument を送出する"
  ]
} */
[[nodiscard]] double subgoal_progress(const PlanState& plan);

/* {
  "責務": {
    "CandidateEffect": "候補手が現在の計画へどれだけ寄与するかを表す（PlanConsistency の入力）"
  },
  "処理": [
    "寄与の各成分と矛盾の度合いを保持する"
  ],
  "フィールド": {
    "goal_progress": "目的への前進（0以上1以下）",
    "subgoal_progress": "中間目標への前進（0以上1以下）",
    "structural_alignment": "陣形・配置の整合（0以上1以下）",
    "future_plan_enablement": "後の手で計画を進める準備（0以上1以下）",
    "contradiction": "計画との矛盾（0以上1以下）"
  }
} */
struct CandidateEffect {
    double goal_progress = 0.0;
    double subgoal_progress = 0.0;
    double structural_alignment = 0.0;
    double future_plan_enablement = 0.0;
    double contradiction = 0.0;
};

/* {
  "責務": {
    "plan_consistency": "候補手の計画との一貫性を、前進の和から矛盾を引いて求める（PlanConsistency）"
  },
  "処理": [
    "前進の4成分の和から矛盾を引く",
    "各成分が0以上1以下の有限値かを確かめる"
  ],
  "引数": {
    "effect": "候補手の寄与"
  },
  "戻り値": {
    "consistency": "一貫性（-1以上4以下）"
  },
  "副作用": [],
  "エラー": [
    "成分が範囲外または非有限なら invalid_argument を送出する"
  ]
} */
[[nodiscard]] double plan_consistency(const CandidateEffect& effect);

/* {
  "責務": {
    "SwitchCostParts": "計画を変えることの費用の内訳を表す（PlanSwitchCost の入力）"
  },
  "処理": [
    "放棄した準備・構造の不適合・失った手番・継続の費用を保持する"
  ],
  "フィールド": {
    "abandoned_investment": "これまで準備した手の放棄（0以上）",
    "structural_incompatibility": "新しい計画と現在の陣形の不適合（0以上）",
    "lost_tempo": "方針変更で失う手番（0以上）",
    "commitment_cost": "継続の強さに応じた費用（0以上）"
  }
} */
struct SwitchCostParts {
    double abandoned_investment = 0.0;
    double structural_incompatibility = 0.0;
    double lost_tempo = 0.0;
    double commitment_cost = 0.0;
};

/* {
  "責務": {
    "plan_switch_cost": "計画変更の費用の合計を返す（PlanSwitchCost）"
  },
  "処理": [
    "4成分の和を返す"
  ],
  "引数": {
    "parts": "費用の内訳"
  },
  "戻り値": {
    "cost": "費用の合計（0以上）"
  },
  "副作用": [],
  "エラー": [
    "成分が負または非有限なら invalid_argument を送出する"
  ]
} */
[[nodiscard]] double plan_switch_cost(const SwitchCostParts& parts);

/* {
  "責務": {
    "ScoreParams": "候補手スコアの重みを保持する（Score(a) = BoardValue + lambda * Consistency - mu * SwitchCost）"
  },
  "フィールド": {
    "consistency_weight": "lambda。0以上の有限値",
    "switch_cost_weight": "mu。0以上の有限値"
  }
} */
struct ScoreParams {
    double consistency_weight = kReferenceConsistencyWeight;
    double switch_cost_weight = kReferenceSwitchCostWeight;
};

/* {
  "責務": {
    "CandidateInput": "候補手1つの入力（評価値・計画への寄与・変更費用）を表す"
  },
  "フィールド": {
    "board_value": "盤面の評価値（手番側視点。高いほど良い）",
    "effect": "計画への寄与",
    "switch_cost": "この候補を採ると計画を変える費用の内訳"
  }
} */
struct CandidateInput {
    double board_value = 0.0;
    CandidateEffect effect;
    SwitchCostParts switch_cost;
};

/* {
  "責務": {
    "candidate_score": "候補手のスコアを求める（Score(a) = BoardValue + lambda * PlanConsistency - mu * PlanSwitchCost）"
  },
  "処理": [
    "緊急時は lambda と mu を0として扱い、盤面の評価値だけで比べる（Emergency Revision）",
    "通常時は重みを掛けて加減する"
  ],
  "引数": {
    "candidate": "候補手の入力",
    "params": "重み",
    "emergency": "王手・詰み・大駒損などの緊急時ならtrue"
  },
  "戻り値": {
    "score": "候補手のスコア"
  },
  "副作用": [],
  "エラー": [
    "評価値が非有限、または重みが負・非有限なら invalid_argument を送出する"
  ]
} */
[[nodiscard]] double candidate_score(const CandidateInput& candidate, const ScoreParams& params, bool emergency);

/* {
  "責務": {
    "select_plan_candidate": "候補手の中から最大スコアの候補手の添字を返す"
  },
  "処理": [
    "各候補のスコアを candidate_score で求める",
    "同点なら添字の小さい候補を採る（決定的な選択）"
  ],
  "引数": {
    "candidates": "候補手の入力の列（空でないこと）",
    "params": "重み",
    "emergency": "緊急時ならtrue"
  },
  "戻り値": {
    "index": "選んだ候補手の添字"
  },
  "副作用": [],
  "エラー": [
    "候補が空なら invalid_argument を送出する",
    "個別の候補が不正なら candidate_score と同じ例外を送出する"
  ]
} */
[[nodiscard]] std::size_t select_plan_candidate(std::span<const CandidateInput> candidates, const ScoreParams& params,
                                                bool emergency);

/* {
  "責務": {
    "CommitmentSignals": "Commitment を更新するための1手分の観測を表す"
  },
  "フィールド": {
    "progress_gain": "今回の手による進捗の増分（0以上1以下）",
    "successful_subgoals": "今回達成した中間目標の数（0以上）",
    "opponent_resistance": "相手の対策の強さ（0以上1以下）",
    "tactical_refutation": "戦術的な反証があればtrue",
    "eval_drop_cp": "計画の筋での評価値の低下量（センチポーン相当、0以上）",
    "plies_elapsed": "今回進んだ手数（0以上）"
  }
} */
struct CommitmentSignals {
    double progress_gain = 0.0;
    std::int32_t successful_subgoals = 0;
    double opponent_resistance = 0.0;
    bool tactical_refutation = false;
    double eval_drop_cp = 0.0;
    std::int32_t plies_elapsed = 0;
};

/* {
  "責務": {
    "CommitmentParams": "Commitment の更新係数を保持する。値は初期値であり、Benchmark（#375 の後続）で調整する"
  },
  "フィールド": {
    "progress_weight": "進捗の増分に掛ける係数（既定 0.2。#375）",
    "subgoal_weight": "達成した中間目標1つあたりの係数（既定 0.1。#375）",
    "resistance_weight": "相手の対策の強さに掛ける係数（既定 0.1。#375）",
    "refutation_penalty": "戦術的反証の減少量（既定 0.3。#375）",
    "eval_drop_weight": "評価値の低下100センチポーンあたりの減少量（既定 0.1。#375）",
    "time_drift": "1手ごとの自然な増加量（既定 0.01。#375）"
  }
} */
struct CommitmentParams {
    double progress_weight = 0.2;
    double subgoal_weight = 0.1;
    double resistance_weight = 0.1;
    double refutation_penalty = 0.3;
    double eval_drop_weight = 0.1;
    double time_drift = 0.01;
};

/* {
  "責務": {
    "update_commitment": "1手の観測から Commitment を更新する（0以上1以下に収める）"
  },
  "処理": [
    "進捗・中間目標の達成は増やす",
    "相手の対策・戦術的反証・評価値の低下は減らす",
    "時間経過は小さく増やす",
    "結果を0以上1以下に切り詰める"
  ],
  "引数": {
    "commitment": "現在の Commitment（0以上1以下）",
    "signals": "今回の観測",
    "params": "更新係数"
  },
  "戻り値": {
    "commitment": "更新後の Commitment（0以上1以下）"
  },
  "副作用": [],
  "エラー": [
    "入力が範囲外または非有限なら invalid_argument を送出する"
  ]
} */
[[nodiscard]] double update_commitment(double commitment, const CommitmentSignals& signals,
                                       const CommitmentParams& params);

/* {
  "責務": {
    "RevisionDecision": "計画を続けるか、改訂するか、緊急に改訂するかの判定結果"
  },
  "処理": [
    "Continue: 計画を続ける",
    "Revise: 通常の改訂（費用を払って新しい計画へ移る）",
    "EmergencyRevise: 緊急時の改訂（費用を無視して移る）"
  ]
} */
enum class RevisionDecision {
    Continue,
    Revise,
    EmergencyRevise,
};

/* {
  "責務": {
    "decide_revision": "反証の積算と、代わりの計画の利得・変更費用から改訂を判定する（Plan Revision と Emergency Revision）"
  },
  "処理": [
    "反証の積算が閾値以下なら Continue を返す（緊急時も閾値は適用する）",
    "緊急時は費用を無視して EmergencyRevise を返す",
    "代わりの計画の利得が変更費用（mu を掛けた値）を超える時だけ Revise を返す。超えなければ Continue"
  ],
  "引数": {
    "plan": "現在の計画の状態",
    "alternative_margin": "代わりの計画が現在の計画より盤面で勝る量（評価値の単位。0以上）",
    "switch_cost": "計画変更の費用（plan_switch_cost の値。0以上）",
    "params": "重み",
    "threshold": "反証の閾値（0以上の有限値）",
    "emergency": "緊急時ならtrue"
  },
  "戻り値": {
    "decision": "判定結果"
  },
  "副作用": [],
  "エラー": [
    "計画の状態が契約に反する、または数値が負・非有限なら invalid_argument を送出する"
  ],
  "補足": [
    "変更は可能だが無料ではない。反証があっても費用に見合う利得が無ければ計画を続ける"
  ]
} */
[[nodiscard]] RevisionDecision decide_revision(const PlanState& plan, double alternative_margin, double switch_cost,
                                               const ScoreParams& params, double threshold, bool emergency);

/* {
  "責務": {
    "revise_plan": "改訂後の新しい計画の状態を作る（改訂回数を1増やし、証拠の積算を0に戻す）"
  },
  "処理": [
    "改訂前の計画の状態を検証する",
    "新しい計画の状態を検証し、改訂回数を1増やす",
    "証拠の積算を0に戻す"
  ],
  "引数": {
    "previous": "改訂前の計画の状態",
    "next": "新しい計画の状態（開始手数と初期 Commitment を設定済み）"
  },
  "戻り値": {
    "plan": "改訂後の計画の状態"
  },
  "副作用": [],
  "エラー": [
    "どちらかの状態が契約に反する場合は invalid_argument を送出する"
  ]
} */
[[nodiscard]] PlanState revise_plan(const PlanState& previous, PlanState next);

/* {
  "責務": {
    "MoveTag": "着手ごとの計画との関係を表す（PLAN_PROGRESS などの tag）"
  },
  "処理": [
    "Progress・Support は一貫性を増やす",
    "Neutral は集計に含めるが増減しない",
    "Contradiction は一貫性を減らす",
    "Revision・Emergency は改訂の記録として数える"
  ]
} */
enum class MoveTag {
    Progress,
    Support,
    Neutral,
    Contradiction,
    Revision,
    Emergency,
};

/* {
  "責務": {
    "CoherenceSummary": "棋譜全体の一貫性の集計結果を表す（CoherenceScore）"
  },
  "フィールド": {
    "coherence_score": "(前進の件数 + 支持の件数 - 矛盾の件数) / 着手数（-1以上1以下。着手が無ければ0）",
    "contradiction_rate": "矛盾の件数 / 着手数（0以上1以下）",
    "revision_rate": "改訂と緊急改訂の件数 / 着手数（0以上1以下）",
    "moves": "集計した着手数"
  }
} */
struct CoherenceSummary {
    double coherence_score = 0.0;
    double contradiction_rate = 0.0;
    double revision_rate = 0.0;
    std::size_t moves = 0;
};

/* {
  "責務": {
    "summarize_coherence": "着手ごとの tag の列から一貫性を集計する（CoherenceScore）"
  },
  "処理": [
    "tag の件数を数え、着手数で割る",
    "着手数が0なら全て0の結果を返す"
  ],
  "引数": {
    "tags": "着手ごとの tag の列"
  },
  "戻り値": {
    "summary": "集計結果"
  },
  "副作用": [],
  "エラー": []
} */
[[nodiscard]] CoherenceSummary summarize_coherence(std::span<const MoveTag> tags);

/* {
  "責務": {
    "HierarchicalPlan": "上位計画（GrandPlan）の下に計画（Plan）の列と、現在採用している計画を持つ階層の状態を表す（Issue #375 の Hierarchical Plans）"
  },
  "処理": [
    "上位計画の識別子と目的を保持し、下位の計画の列から現在の計画（active_index）を選ぶ",
    "下位の手段（計画の中間目標の列）だけを入れ替えても上位計画を変えない"
  ],
  "フィールド": {
    "grand_id": "上位計画の識別子（空文字は不可）",
    "grand_objective": "上位計画の目的（空文字は不可）",
    "plans": "下位の計画の列（1件以上。各要素は validate_plan の契約に従う）",
    "active_index": "現在採用している計画の添字（plans の範囲内）"
  }
} */
struct HierarchicalPlan {
    std::string grand_id;
    std::string grand_objective;
    std::vector<PlanState> plans;
    std::size_t active_index = 0;
};

/* {
  "責務": {
    "validate_hierarchy": "階層計画の状態が契約どおりかを検証する"
  },
  "処理": [
    "上位計画の識別子と目的が空でないかを確かめる",
    "計画の列が空でなく、各計画が validate_plan の契約を満たすかを確かめる",
    "計画の識別子が重複しないかを確かめる",
    "active_index が計画の列の範囲内かを確かめる"
  ],
  "引数": {
    "hierarchy": "検証する階層計画の状態"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "契約に反する場合は invalid_argument を送出する"
  ]
} */
void validate_hierarchy(const HierarchicalPlan& hierarchy);

/* {
  "責務": {
    "replace_means": "現在の計画の中間目標（下位の手段）を入れ替えた新しい階層計画を返す。上位計画・計画の識別子・目的・改訂回数は変えない"
  },
  "処理": [
    "現在の階層計画を検証する",
    "新しい手段が空でないことを確かめる",
    "現在の計画の中間目標だけを new_means に置き換えた複製を作る",
    "これは計画の改訂（Plan Revision）ではないため、revision_count と証拠の積算は変えない"
  ],
  "引数": {
    "hierarchy": "現在の階層計画（validate_hierarchy 済みであること）",
    "new_means": "入れ替え後の中間目標の列（1件以上）"
  },
  "戻り値": {
    "updated": "手段だけを入れ替えた階層計画"
  },
  "副作用": [],
  "エラー": [
    "階層計画が契約に反する、または new_means が空、または中間目標の重みが不正なら invalid_argument を送出する"
  ]
} */
[[nodiscard]] HierarchicalPlan replace_means(const HierarchicalPlan& hierarchy, std::vector<Subgoal> new_means);

/* {
  "責務": {
    "keeps_grand_plan": "2つの階層計画が同じ上位計画と同じ現在の計画を指しているかを判定する"
  },
  "処理": [
    "上位計画の識別子と目的、現在の計画の識別子が一致するかを比べる"
  ],
  "引数": {
    "before": "変更前の階層計画",
    "after": "変更後の階層計画"
  },
  "戻り値": {
    "kept": "上位計画と現在の計画が同じならtrue"
  },
  "副作用": [],
  "エラー": []
} */
[[nodiscard]] bool keeps_grand_plan(const HierarchicalPlan& before, const HierarchicalPlan& after);

/* {
  "責務": {
    "kReferenceMajorLossThresholdCp": "大駒損とみなす損失の閾値（評価値の単位。センチポーン相当）。Issue #375 に桁の指定がないため仮の値である"
  },
  "補足": [
    "仮の値（#375）。既存の評価値の桁に合わせた暫定値で、対局評価（後続）で調整する"
  ]
} */
inline constexpr double kReferenceMajorLossThresholdCp = 500.0; // 仮の値 #375

/* {
  "責務": {
    "EmergencyFacts": "緊急局面の判定に使う、盤面から得た事実（王手・詰みの脅威・大駒損の量）"
  },
  "フィールド": {
    "in_check": "自玉が王手されているか",
    "mate_threat": "詰みの脅威があるか",
    "major_piece_loss_cp": "大駒損の量（評価値の単位。0以上の有限値）"
  },
  "補足": [
    "事実の算出（王手・詰みの判定）は Core（#217）に依存するため、本構造体は呼び出し側が埋める"
  ]
} */
struct EmergencyFacts {
    bool in_check = false;
    bool mate_threat = false;
    double major_piece_loss_cp = 0.0;
};

/* {
  "責務": {
    "is_emergency": "盤面から得た事実が緊急局面（Emergency Revision の対象）に当たるかを判定する"
  },
  "処理": [
    "major_piece_loss_cp と threshold_cp が0以上の有限値かを検証する",
    "王手・詰みの脅威のいずれかがあれば緊急とする",
    "大駒損の量が閾値以上なら緊急とする"
  ],
  "引数": {
    "facts": "盤面から得た事実",
    "threshold_cp": "大駒損とみなす閾値（0以上の有限値。既定は kReferenceMajorLossThresholdCp）"
  },
  "戻り値": {
    "emergency": "緊急局面ならtrue"
  },
  "副作用": [],
  "エラー": [
    "大駒損の量または閾値が負・非有限なら invalid_argument を送出する"
  ]
} */
[[nodiscard]] bool is_emergency(const EmergencyFacts& facts, double threshold_cp);

/* {
  "責務": {
    "PlanSegment": "棋譜の連続した手の区間1つ。同じ計画が続いた範囲を表す"
  },
  "フィールド": {
    "plan_id": "区間の計画の識別子（空でないこと）",
    "start_ply": "区間の先頭の手数（0始まり）",
    "length": "区間の手数（1以上）"
  }
} */
struct PlanSegment {
    std::string plan_id;
    std::size_t start_ply = 0;
    std::size_t length = 0;
};

/* {
  "責務": {
    "segment_by_plan": "手ごとの計画の識別子の列を、同じ計画が連続する区間の列に分ける（計画の区間分割の純粋な部分）"
  },
  "処理": [
    "各手の計画の識別子が空でないかを確かめる",
    "同じ識別子が連続する範囲を1つの区間にまとめ、先頭の手数と長さを求める"
  ],
  "引数": {
    "plan_ids": "手ごとの計画の識別子（先頭の手から順）"
  },
  "戻り値": {
    "segments": "区間の列（手数の昇順）。空の列なら空"
  },
  "副作用": [],
  "エラー": [
    "空の識別子が含まれる場合は invalid_argument を送出する"
  ],
  "補足": [
    "棋譜の計画の付与（学習データの生成）は学習基盤に依存するため、本関数は付与済みの列だけを扱う"
  ]
} */
[[nodiscard]] std::vector<PlanSegment> segment_by_plan(const std::vector<std::string>& plan_ids);

/* {
  "責務": {
    "average_plan_duration": "区間の長さの平均（Plan duration の平均）を求める"
  },
  "処理": [
    "区間の列が空なら0を返す（定義上の値）",
    "各区間の長さの総和を区間数で割る"
  ],
  "引数": {
    "segments": "区間の列"
  },
  "戻り値": {
    "average": "区間の長さの平均（手数）"
  },
  "副作用": [],
  "エラー": []
} */
[[nodiscard]] double average_plan_duration(const std::vector<PlanSegment>& segments);

/* {
  "責務": {
    "kReferenceRiskWeight": "PlanGenerator の候補スコアで危険の成分に掛ける重みの初期値（Issue #375。候補の価値の尺度 0〜1 に合わせた値）"
  },
  "補足": [
    "仮の値 #375: 桁の指定が Issue #375 本文に無いため、価値（0〜1）と同じ桁の 0.5 とした。調整は対局評価（後続）で行う"
  ]
} */
inline constexpr double kReferenceRiskWeight = 0.5; // 仮の値 #375

/* {
  "責務": {
    "PlanTemplate": "局面から計画の候補を作るための戦略テンプレート1件（PlanGenerator の入力）。内容は呼び出し側が定める（Core（#217）未接続のため、盤面には依存しない）"
  },
  "フィールド": {
    "plan_id": "計画の識別子（空文字は不可。テンプレート間で重複不可）",
    "objective": "計画の目的（例: 右辺から突破する）",
    "target_region": "対象の領域（例: 右辺）",
    "subgoal_ids": "中間目標の識別子の列（順序は手段の順）",
    "required_features": "計画の成立に必要な事実の列。割合を実現度とする",
    "blocking_features": "1つでも成り立つと計画を採れない事実の列（実現度0）",
    "risk_features": "計画に伴う危険の事実の列。成り立つ割合を危険度とする",
    "value": "計画の見込みの価値（0以上1以下）",
    "horizon_plies": "想定寿命（手数。1以上）"
  }
} */
struct PlanTemplate {
    std::string plan_id;
    std::string objective;
    std::string target_region;
    std::vector<std::string> subgoal_ids;
    std::vector<std::string> required_features;
    std::vector<std::string> blocking_features;
    std::vector<std::string> risk_features;
    double value = 0.0;
    std::int32_t horizon_plies = 1;
};

/* {
  "責務": {
    "PositionFacts": "呼び出し側が局面から求めた事実（名前の集合）。盤面の解釈は呼び出し側の責務"
  },
  "フィールド": {
    "features": "成り立っている事実の名前の列"
  }
} */
struct PositionFacts {
    std::vector<std::string> features;
};

/* {
  "責務": {
    "PlanCandidate": "局面から生成した計画の候補1件とそのスコア内訳"
  },
  "フィールド": {
    "template_index": "元の PlanTemplate の添字",
    "plan_id": "計画の識別子",
    "feasibility": "実現度（必要な事実の割合。0より大きく1以下）",
    "value": "テンプレートの価値（0以上1以下）",
    "risk": "危険度（危険の事実の割合。0以上1以下）",
    "score": "候補のスコア = 実現度 * 価値 - 危険の重み * 危険度",
    "horizon_plies": "想定寿命（手数）"
  }
} */
struct PlanCandidate {
    std::size_t template_index = 0;
    std::string plan_id;
    double feasibility = 0.0;
    double value = 0.0;
    double risk = 0.0;
    double score = 0.0;
    std::int32_t horizon_plies = 1;
};

/* {
  "責務": {
    "generate_plan_candidates": "局面の事実と戦略テンプレートから、実行可能な計画の候補をスコアの高い順に作る（PlanGenerator の純粋な部分）"
  },
  "処理": [
    "テンプレートの契約（識別子の空・重複、価値と想定寿命の範囲）を検証する",
    "阻害の事実が1つでも成り立つテンプレートを除く",
    "必要な事実の割合を実現度とし、0のテンプレートを除く",
    "危険の事実の割合を危険度として、score = 実現度 * 価値 - 危険の重み * 危険度を求める",
    "スコアの降順に並べる。同点は添字の小さい方を先にする（決定的）"
  ],
  "引数": {
    "templates": "戦略テンプレートの列",
    "facts": "局面から求めた事実",
    "risk_weight": "危険の重み（0以上の有限値）"
  },
  "戻り値": {
    "candidates": "候補の列（スコアの降順）。実行可能な候補が無ければ空"
  },
  "副作用": [],
  "エラー": [
    "識別子の空・重複、価値や想定寿命や危険の重みの範囲外は invalid_argument を送出する"
  ],
  "補足": [
    "局面からの事実の作成（盤面の解釈）は Core（#217）に依存するため、本関数は事実の集合だけを扱う"
  ]
} */
[[nodiscard]] std::vector<PlanCandidate> generate_plan_candidates(std::span<const PlanTemplate> templates,
                                                                  const PositionFacts& facts, double risk_weight);

/* {
  "責務": {
    "start_plan_state": "採用された候補から、実際に指した手で進める計画の状態（PlanState）を作る"
  },
  "処理": [
    "テンプレートの中間目標の識別子から、未達の中間目標の列を作る",
    "確信度を候補の実現度とし、Commitment は初期値、進捗は0とする",
    "作った状態を validate_plan で検証する"
  ],
  "引数": {
    "plan_template": "候補の元になった戦略テンプレート",
    "candidate": "採用された候補（plan_id が一致すること）",
    "start_ply": "計画を採用した手数（0以上）"
  },
  "戻り値": {
    "plan": "作成した計画の状態"
  },
  "副作用": [],
  "エラー": [
    "候補の識別子と一致しない、または契約に反する場合は invalid_argument を送出する"
  ]
} */
[[nodiscard]] PlanState start_plan_state(const PlanTemplate& plan_template, const PlanCandidate& candidate,
                                         std::int32_t start_ply);

} // namespace kadoka::plan_consistency
