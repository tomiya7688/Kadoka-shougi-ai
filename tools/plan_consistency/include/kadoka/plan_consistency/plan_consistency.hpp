#pragma once

/* {
  "責務": "諸葛亮二世（#375）の中核である計画（Plan）の状態、計画一貫性、コミットメント、計画変更コスト、計画改訂、緊急改訂を、局面に依存しない純粋な計算として提供する。探索枝には作用せず、実際に指した手だけで状態を更新する",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::plan_consistency {

/* {
  "責務": {
    "PlanParameters": "計画の振る舞いを決める数値をまとめる。リーグの対局結果で調整できるよう、値はこの1か所に集める（自動調整の入口）"
  },
  "処理": [
    "既定値は仮の値で、各行に Issue 番号（#375）を書く",
    "validate で範囲を検査する"
  ],
  "フィールド": {
    "lambda": "計画一貫性の重み（仮の値 #375）",
    "mu": "計画変更コストの重み（仮の値 #375）",
    "commitment_initial": "計画を採用した直後のコミットメント（仮の値 #375）",
    "commitment_step": "1手ごとのコミットメント更新量（仮の値 #375）",
    "contradiction_event_threshold": "矛盾と判定する矛盾度の下限（仮の値 #375）",
    "revision_threshold": "計画改訂に必要な反証の累積量（仮の値 #375）",
    "investment_weight": "捨てる準備（投資）の重み（仮の値 #375）",
    "commitment_weight": "コミットメントの重み（仮の値 #375）",
    "structure_weight": "構造の非互換の重み（仮の値 #375）",
    "tempo_weight": "失った手番（テンポ）の重み（仮の値 #375）"
  },
  "補足": [
    "値は全て有限で、負の重みは持たない",
    "コミットメントは [0, 1] の範囲に収める"
  ]
} */
struct PlanParameters {
    double lambda = 0.5;                        // #375 仮の値
    double mu = 0.5;                            // #375 仮の値
    double commitment_initial = 0.5;            // #375 仮の値
    double commitment_step = 0.1;               // #375 仮の値
    double contradiction_event_threshold = 0.5; // #375 仮の値
    double revision_threshold = 1.0;            // #375 仮の値
    double investment_weight = 0.1;             // #375 仮の値
    double commitment_weight = 0.1;             // #375 仮の値
    double structure_weight = 0.1;              // #375 仮の値
    double tempo_weight = 0.1;                  // #375 仮の値
};

/* {
  "責務": {
    "PlanState": "現在採用している計画と、その進み具合・信頼・反証を保持する。実際に指した手の後にだけ更新する"
  },
  "フィールド": {
    "plan_id": "計画の識別子",
    "objective": "計画の目的（表示と説明に使う）",
    "start_ply": "計画を採用した手数",
    "subgoal_total": "下位目標の総数（0 なら進捗は数えない）",
    "subgoal_done": "達成した下位目標の数",
    "commitment": "[0, 1] の方針維持度。高いほど方針変更しにくい",
    "evidence_for": "計画を支持する証拠の累積量",
    "evidence_against": "計画に反する証拠の累積量",
    "investment": "計画のために準備した手の累積価値（捨てると損失になる）",
    "revision_count": "計画を改訂した回数",
    "last_revision_reason": "直近の改訂理由（未改訂なら空）"
  }
} */
struct PlanState {
    std::string plan_id;
    std::string objective;
    int start_ply = 0;
    int subgoal_total = 0;
    int subgoal_done = 0;
    double commitment = 0.5;
    double evidence_for = 0.0;
    double evidence_against = 0.0;
    double investment = 0.0;
    int revision_count = 0;
    std::string last_revision_reason;
};

/* {
  "責務": {
    "MoveFeatures": "候補手1つの特徴量（盤面評価と計画への寄与）を保持する"
  },
  "フィールド": {
    "board_value": "手番側から見た盤面評価（高いほど良い）",
    "goal_progress": "目標への前進度 [0, 1]",
    "subgoal_progress": "下位目標への前進度 [0, 1]",
    "structural_alignment": "計画の構造に合う度合い [0, 1]",
    "future_enablement": "後の計画の手を可能にする度合い [0, 1]",
    "contradiction": "計画に反する度合い [0, 1]",
    "structural_incompatibility": "計画の構造を壊す度合い [0, 1]（計画変更コスト用）",
    "lost_tempo": "失う手番（テンポ）の量（0 以上）"
  }
} */
struct MoveFeatures {
    double board_value = 0.0;
    double goal_progress = 0.0;
    double subgoal_progress = 0.0;
    double structural_alignment = 0.0;
    double future_enablement = 0.0;
    double contradiction = 0.0;
    double structural_incompatibility = 0.0;
    double lost_tempo = 0.0;
};

/* {
  "責務": {
    "PlanEvent": "実際に指した手が計画へ与えた効果の種類を表す。Revision と Emergency は改訂の判定から付けられる"
  },
  "値": {
    "Progress": "目標または下位目標が前進した",
    "Support": "計画を支持するが前進は無い",
    "Neutral": "計画に影響しない",
    "Contradiction": "計画に反する",
    "Revision": "計画を改訂した",
    "Emergency": "緊急改訂（王手・詰み・大駒損など）で計画を無視した"
  }
} */
enum class PlanEvent { Progress, Support, Neutral, Contradiction, Revision, Emergency };

/* {
  "責務": {
    "ChoiceResult": "候補手の選択結果を保持する。候補が無い時は index を持たず、停止理由を入れる"
  },
  "フィールド": {
    "index": "選んだ候補の添字。候補が無い時は nullopt",
    "stop_reason": "候補が無い時の停止理由（選べた時は空）"
  }
} */
struct ChoiceResult {
    std::optional<std::size_t> index;
    std::string stop_reason;
};

/* {
  "責務": {
    "RevisionAction": "計画を続けるか、改訂するか、緊急改訂するかを表す"
  },
  "値": {
    "Continue": "現在の計画を続ける",
    "Revise": "反証が閾値を超え、改訂の利得がコストを上回るので改訂する",
    "EmergencyRevise": "緊急事態のため、計画を無視して改訂する"
  }
} */
enum class RevisionAction { Continue, Revise, EmergencyRevise };

/* {
  "責務": {
    "RevisionDecision": "改訂の判定結果と、その理由を保持する"
  },
  "フィールド": {
    "action": "続行・改訂・緊急改訂のいずれか",
    "reason": "判定の理由（記録用。既定の文字列は英小文字の識別子）"
  }
} */
struct RevisionDecision {
    RevisionAction action = RevisionAction::Continue;
    std::string reason;
};

/* {
  "責務": "パラメータの範囲を検査する",
  "処理": [
    "全ての値が有限かを確かめる",
    "重みとステップが 0 以上かを確かめる",
    "コミットメントの初期値が [0, 1] かを確かめる",
    "範囲外なら例外を投げる"
  ],
  "引数": {
    "parameters": "検査する値"
  },
  "戻り値": [],
  "エラー": [
    "範囲外なら std::invalid_argument"
  ]
} */
void validate(const PlanParameters& parameters);

/* {
  "責務": "候補手の特徴量を検査する",
  "処理": [
    "全ての値が有限かを確かめる",
    "進捗・構造・矛盾の値が [0, 1] かを確かめる",
    "テンポが 0 以上かを確かめる"
  ],
  "引数": {
    "features": "検査する特徴量"
  },
  "戻り値": [],
  "エラー": [
    "範囲外または非有限なら std::invalid_argument"
  ]
} */
void validate(const MoveFeatures& features);

/* {
  "責務": "計画一貫性 PlanConsistency(a) を求める。目標・下位目標・構造・将来への寄与の和から矛盾を引く",
  "処理": [
    "goal_progress + subgoal_progress + structural_alignment + future_enablement - contradiction を返す"
  ],
  "引数": {
    "features": "候補手の特徴量（検査済みであること）"
  },
  "戻り値": {
    "consistency": "計画一貫性（高いほど計画に沿う）"
  }
} */
[[nodiscard]] double plan_consistency(const MoveFeatures& features);

/* {
  "責務": "実際に指す手を計画への効果で分類する",
  "処理": [
    "矛盾が矛盾の閾値以上なら Contradiction",
    "目標または下位目標が前進していれば Progress",
    "計画の寄与が正なら Support",
    "それ以外は Neutral"
  ],
  "引数": {
    "features": "指す手の特徴量（検査済みであること）",
    "parameters": "矛盾の閾値を含むパラメータ"
  },
  "戻り値": {
    "event": "分類された効果"
  }
} */
[[nodiscard]] PlanEvent classify_move(const MoveFeatures& features, const PlanParameters& parameters);

/* {
  "責務": "計画変更コスト（PlanSwitchCost）の基準値を求める。投資・コミットメント・構造・テンポの重み付き和",
  "処理": [
    "investment_weight * 投資 + commitment_weight * コミットメント + structure_weight * 構造の非互換 + tempo_weight * 失う手番 を返す"
  ],
  "引数": {
    "state": "現在の計画の状態",
    "features": "候補手の特徴量（検査済みであること）",
    "parameters": "重みを含むパラメータ"
  },
  "戻り値": {
    "cost": "計画を捨てる時の基準コスト（0 以上）"
  }
} */
[[nodiscard]] double switch_cost(const PlanState& state, const MoveFeatures& features,
                                 const PlanParameters& parameters);

/* {
  "責務": "候補手の採点 Score(a) を求める。盤面評価に、計画一貫性の重みと、計画を捨てるコストを加減する",
  "処理": [
    "緊急時は盤面評価だけを返す（計画の項を無効にする）",
    "通常時は board + lambda * consistency - mu * contradiction * switch_cost とする"
  ],
  "引数": {
    "state": "現在の計画の状態",
    "features": "候補手の特徴量（検査済みであること）",
    "emergency": "緊急時なら true",
    "parameters": "重みを含むパラメータ"
  },
  "戻り値": {
    "score": "候補手の採点（高いほど良い）"
  }
} */
[[nodiscard]] double candidate_score(const PlanState& state, const MoveFeatures& features, bool emergency,
                                     const PlanParameters& parameters);

/* {
  "責務": "採点が最大の候補手を選ぶ。計画を変えない状態を読むだけで、状態は変えない",
  "処理": [
    "候補が空なら index を持たず停止理由 no_candidates を返す",
    "採点が最大の候補を選ぶ",
    "同点なら添字が小さい候補を選ぶ（決定的な選択）"
  ],
  "引数": {
    "state": "現在の計画の状態",
    "candidates": "候補手の特徴量の列",
    "emergency": "緊急時なら true",
    "parameters": "パラメータ"
  },
  "戻り値": {
    "result": "選んだ候補の添字、または停止理由"
  }
} */
[[nodiscard]] ChoiceResult choose_move(const PlanState& state, std::span<const MoveFeatures> candidates, bool emergency,
                                       const PlanParameters& parameters);

/* {
  "責務": "実際に指した手を計画の状態へ反映した新しい状態を返す。元の状態は変えない（探索枝は反映しない）",
  "処理": [
    "Progress: 下位目標を1つ進め、コミットメントを増やし、投資と支持を加える",
    "Support: コミットメントを半分の量だけ増やし、支持を加える",
    "Contradiction: コミットメントを2倍の量だけ減らし、反証を加える",
    "Neutral: 状態を変えない",
    "コミットメントは [0, 1] に収める"
  ],
  "引数": {
    "state": "反映前の計画の状態",
    "event": "指した手の効果",
    "features": "指した手の特徴量（検査済みであること）",
    "parameters": "ステップ量を含むパラメータ"
  },
  "戻り値": {
    "next": "反映後の新しい計画の状態"
  },
  "エラー": [
    "Revision または Emergency を渡すと std::invalid_argument（改訂は revise_plan で行う）"
  ]
} */
[[nodiscard]] PlanState commit_move(const PlanState& state, PlanEvent event, const MoveFeatures& features,
                                    const PlanParameters& parameters);

/* {
  "責務": "計画を続けるか改訂するかを判定する。改訂は反証が閾値を超え、かつ代替の利得がコストを上回る時だけ",
  "処理": [
    "緊急時は EmergencyRevise（コストを無視する）",
    "反証が閾値以下なら Continue（理由 evidence_below_threshold）",
    "代替の利得がコスト以下なら Continue（理由 gain_not_above_cost）",
    "それ以外は Revise"
  ],
  "引数": {
    "state": "現在の計画の状態",
    "alternative_gain": "代替計画が現在の計画より得する盤面の差（0 以上）",
    "cost": "計画変更コスト（switch_cost の値）",
    "emergency": "緊急時なら true",
    "parameters": "閾値を含むパラメータ"
  },
  "戻り値": {
    "decision": "判定結果と理由"
  },
  "エラー": [
    "利得またはコストが非有限・負なら std::invalid_argument"
  ]
} */
[[nodiscard]] RevisionDecision decide_revision(const PlanState& state, double alternative_gain, double cost,
                                               bool emergency, const PlanParameters& parameters);

/* {
  "責務": "計画を改訂した新しい状態を返す。改訂回数を増やし、新しい計画で進みと証拠を初期化する",
  "処理": [
    "plan_id と objective を新しい計画にする",
    "進み・証拠・投資を 0 にし、コミットメントを初期値に戻す",
    "revision_count を 1 増やし、理由を記録する"
  ],
  "引数": {
    "state": "改訂前の計画の状態",
    "new_plan_id": "新しい計画の識別子",
    "new_objective": "新しい計画の目的",
    "ply": "改訂した手数",
    "reason": "改訂理由（decide_revision の reason か緊急改訂の識別子）",
    "parameters": "初期コミットメントを含むパラメータ"
  },
  "戻り値": {
    "next": "改訂後の新しい計画の状態"
  }
} */
[[nodiscard]] PlanState revise_plan(const PlanState& state, const std::string& new_plan_id,
                                    const std::string& new_objective, int ply, const std::string& reason,
                                    const PlanParameters& parameters);

/* {
  "責務": "手の効果の列から計画の一貫性（CoherenceScore）を求める。同じ目的へ進んだ手の割合を見る",
  "処理": [
    "Progress と Support を正、Contradiction を負として数える",
    "Revision と Emergency は数えない",
    "(正の数 - 負の数) / 数えた総数 を返す。総数が 0 なら 0"
  ],
  "引数": {
    "events": "指した手の効果の列"
  },
  "戻り値": {
    "score": "[-1, 1] の一貫性（高いほど同じ目的へ進む）"
  }
} */
[[nodiscard]] double coherence_score(std::span<const PlanEvent> events);

/* {
  "責務": "緊急事態の有無を判定する。王手・詰み・大駒損のいずれかで緊急とする",
  "処理": [
    "3つのいずれかが true なら true を返す"
  ],
  "引数": {
    "check_to_us": "自玉に王手がかかっている",
    "mate_threat": "詰みの脅威がある",
    "major_piece_loss": "大駒を失う見込みがある"
  },
  "戻り値": {
    "emergency": "緊急なら true"
  }
} */
[[nodiscard]] bool is_emergency(bool check_to_us, bool mate_threat, bool major_piece_loss);

} // namespace kadoka::plan_consistency
