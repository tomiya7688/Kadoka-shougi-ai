#pragma once

#include "kadoka/uncertainty/abstention.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::uncertainty {

/* {
  "責務": "EscalationLevel: 追加探索の段階 L0〜L2 を表す",
  "処理": "値を列挙するだけで、判定処理は持たない",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "L0 は評価器のみ、L1 は浅い返し手探索、L2 は最悪ケース（CVaR）寄りの深い探索を表す。L3（追加の評価器）は対局評価の依存先が無いため未実装（#300）。段階の順序は L0 < L1 < L2。"
} */
enum class EscalationLevel { L0, L1, L2 };

/* {
  "責務": "UncertaintySignal: 追加探索の要否を決める不確かさ信号の組を表す",
  "処理": "値を保持するだけで、判定処理は持たない。検査は decide_escalation で行う",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "数値はすべて0以上1以下の有限値で渡す。フラグは対局評価の結果から呼び出し側が立てる。"
} */
struct UncertaintySignal {
    /* {
      "責務": "best_uncertainty: 最良候補の不確かさを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "範囲外や非有限値は decide_escalation で std::invalid_argument",
      "補足": "ConfidenceResult::uncertainty と同じ向き。"
    } */
    double best_uncertainty;

    /* {
      "責務": "top_gap: 上位2候補の fused risk の差を表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "範囲外や非有限値は decide_escalation で std::invalid_argument",
      "補足": "小さいほど候補間で迷っている。"
    } */
    double top_gap;

    /* {
      "責務": "evaluator_disagreement: 評価器間の不一致の大きさを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "範囲外や非有限値は decide_escalation で std::invalid_argument",
      "補足": "大きいほど評価器同士が食い違っている。"
    } */
    double evaluator_disagreement;

    /* {
      "責務": "collapse_badness_conflict: collapse head と badness head の矛盾を表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "true なら最も深い段階の追加探索を要求する。"
    } */
    bool collapse_badness_conflict;

    /* {
      "責務": "critical_state: 王手・詰み近傍などの危険な局面かを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "true なら最も深い段階の追加探索を要求する。"
    } */
    bool critical_state;

    /* {
      "責務": "all_unsafe: 候補が全て unsafe と判定されたかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "true なら最も深い段階の追加探索を要求する。unknown は安全扱いしないため、safe が無ければ true とする。"
    } */
    bool all_unsafe;
};

/* {
  "責務": "EscalationPolicy: 追加探索の判定に使う閾値の組を、生成時に検査して保持する",
  "処理": [
    "1: 棄権・上位の閾値の組（AbstentionThresholds）を保持する",
    "2: min_top_gap と max_disagreement が有限かつ0以上1以下か検査する",
    "3: 検査を通った値を保持する"
  ],
  "引数": "なし（既定値を持たず、生成時に呼び出し側が全てを必ず指定する）",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "閾値が無効な場合は std::invalid_argument",
  "補足": "既定値は置かない。値は Issue #300 の実測後に呼び出し側が決める。"
} */
class EscalationPolicy {
  public:
    /* {
      "責務": "EscalationPolicy: 無効な閾値の組を、呼び出し側へ明示させずに作ることを防ぐ",
      "処理": "既定コンストラクタを削除し、引数なしの生成をコンパイル時に拒否する",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "EscalationPolicy{} と書くと必ずコンパイルエラーになる。"
    } */
    EscalationPolicy() = delete;

    /* {
      "責務": "EscalationPolicy: 閾値の組を検査して保持する",
      "処理": [
        "1: thresholds を保持する",
        "2: min_top_gap が有限かつ0以上1以下か検査する",
        "3: max_disagreement が有限かつ0以上1以下か検査する",
        "4: 検査を通った値を保持する"
      ],
      "引数": [
        "thresholds: 棄権閾値と上位閾値の組（検査済み）",
        "min_top_gap: 上位2候補の差がこれ未満なら候補間で迷っているとみなす閾値",
        "max_disagreement: 評価器間の不一致がこれを超えたら追加探索を要求する閾値"
      ],
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "閾値が無効な場合は std::invalid_argument",
      "補足": "値の決定は Issue #300 の実測後に呼び出し側が行う。"
    } */
    EscalationPolicy(AbstentionThresholds thresholds, double min_top_gap, double max_disagreement);

    /* {
      "責務": "thresholds: 棄権閾値と上位閾値の組を返す",
      "処理": "保持している閾値の組を参照で返す",
      "引数": "なし",
      "戻り値": "棄権閾値と上位閾値の組",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] const AbstentionThresholds& thresholds() const noexcept;

    /* {
      "責務": "min_top_gap: 上位2候補の差の下限を返す",
      "処理": "保持している値を返す",
      "引数": "なし",
      "戻り値": "0以上1以下の閾値",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] double min_top_gap() const noexcept;

    /* {
      "責務": "max_disagreement: 評価器間の不一致の上限を返す",
      "処理": "保持している値を返す",
      "引数": "なし",
      "戻り値": "0以上1以下の閾値",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] double max_disagreement() const noexcept;

  private:
    // 棄権閾値と上位閾値の組。コンストラクタで検査済み。
    AbstentionThresholds thresholds_;
    // 上位2候補の差の下限（0以上1以下）。コンストラクタで検査済み。
    double min_top_gap_;
    // 評価器間の不一致の上限（0以上1以下）。コンストラクタで検査済み。
    double max_disagreement_;
};

/* {
  "責務": "TimeBudgetContext: 追加予算を決める時間管理の入力（残り時間・秒読み・候補数・不確かさ・局面の重大さ）を表す",
  "処理": "生成時に各値を検査して保持する。予算（最大段階）への換算は行わない",
  "引数": "なし（既定値を持たない）",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "無効な値は std::invalid_argument",
  "補足": "残り時間から段階への換算は budget_max_level で行う。換算の閾値は仮の値（#300）。接続点は decide_escalation の max_level。"
} */
class TimeBudgetContext {
  public:
    /* {
      "責務": "TimeBudgetContext: 既定値を持たせず、入力の全てを生成時に必ず指定させる",
      "処理": "既定コンストラクタを削除し、引数なしの生成をコンパイル時に拒否する",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "TimeBudgetContext{} と書くと必ずコンパイルエラーになる。"
    } */
    TimeBudgetContext() = delete;

    /* {
      "責務": "TimeBudgetContext: 時間管理の入力を検査して保持する",
      "処理": [
        "1: remaining_ms と byoyomi_ms が有限かつ0以上か検査する",
        "2: candidate_count が1以上か検査する",
        "3: uncertainty が有限かつ0以上1以下か検査する",
        "4: 検査を通った値を保持する"
      ],
      "引数": [
        "remaining_ms: 持ち時間の残り（ミリ秒）",
        "byoyomi_ms: 秒読みの時間（ミリ秒）",
        "candidate_count: 候補手の数",
        "uncertainty: 最良候補の不確かさ（0以上1以下）",
        "critical_state: 王手・詰み近傍などの危険な局面かどうか"
      ],
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "値が無効な場合は std::invalid_argument",
      "補足": "単位はミリ秒で統一する。"
    } */
    TimeBudgetContext(double remaining_ms, double byoyomi_ms, std::size_t candidate_count, double uncertainty,
                      bool critical_state);

    /* {
      "責務": "remaining_ms: 持ち時間の残り（ミリ秒）を返す",
      "処理": "保持している値を返す",
      "引数": "なし",
      "戻り値": "0以上の有限値",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] double remaining_ms() const noexcept;

    /* {
      "責務": "byoyomi_ms: 秒読みの時間（ミリ秒）を返す",
      "処理": "保持している値を返す",
      "引数": "なし",
      "戻り値": "0以上の有限値",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] double byoyomi_ms() const noexcept;

    /* {
      "責務": "candidate_count: 候補手の数を返す",
      "処理": "保持している値を返す",
      "引数": "なし",
      "戻り値": "1以上の整数",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] std::size_t candidate_count() const noexcept;

    /* {
      "責務": "uncertainty: 最良候補の不確かさを返す",
      "処理": "保持している値を返す",
      "引数": "なし",
      "戻り値": "0以上1以下の値",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] double uncertainty() const noexcept;

    /* {
      "責務": "critical_state: 危険な局面かどうかを返す",
      "処理": "保持している値を返す",
      "引数": "なし",
      "戻り値": "危険な局面なら true",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] bool critical_state() const noexcept;

  private:
    // 持ち時間の残り（ミリ秒）。コンストラクタで検査済み。
    double remaining_ms_;
    // 秒読みの時間（ミリ秒）。コンストラクタで検査済み。
    double byoyomi_ms_;
    // 候補手の数（1以上）。コンストラクタで検査済み。
    std::size_t candidate_count_;
    // 最良候補の不確かさ（0以上1以下）。コンストラクタで検査済み。
    double uncertainty_;
    // 危険な局面かどうか。
    bool critical_state_;
};

/* {
  "責務": "EscalationDecision: 追加探索の判定結果を、テレメトリを兼ねる記録として表す",
  "処理": "値を保持するだけで、判定処理は持たない",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "route は不確かさだけから決まる行き先で、予算による上限の影響を受けない。予算で段階が下がっても route が Act にはならない。"
} */
struct EscalationDecision {
    /* {
      "責務": "route: 不確かさから決まる行き先（指す・棄権・上位へ回す）を表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "予算で段階が下がっても変わらない。"
    } */
    Route route;

    /* {
      "責務": "wanted_level: 信号から求めた必要な段階を表す（予算の上限を掛ける前）",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    EscalationLevel wanted_level;

    /* {
      "責務": "level: 予算の上限を掛けた後に実際に使う段階を表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "wanted_level が max_level 以下なら wanted_level と同じ。"
    } */
    EscalationLevel level;

    /* {
      "責務": "capped_by_budget: 予算の上限で段階が下がったかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "true でも route は Act にならない。不確かな判断は安全扱いせず、上位の fallback へ戻す。"
    } */
    bool capped_by_budget;

    /* {
      "責務": "needs_deeper_search: 追加探索が必要な信号が1つでもあったかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "false なら L0 で足りる。"
    } */
    bool needs_deeper_search;

    /* {
      "責務": "by_gap: 上位2候補の差が小さいことを理由に追加探索を要求したかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    bool by_gap;

    /* {
      "責務": "by_disagreement: 評価器間の不一致を理由に追加探索を要求したかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    bool by_disagreement;

    /* {
      "責務": "by_conflict: collapse head と badness head の矛盾を理由に追加探索を要求したかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    bool by_conflict;

    /* {
      "責務": "by_critical: 危険な局面を理由に追加探索を要求したかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    bool by_critical;

    /* {
      "責務": "by_all_unsafe: 全候補 unsafe を理由に追加探索を要求したかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    bool by_all_unsafe;
};

/* {
  "責務": "CandidateJudgement: 候補1手の判定結果を表す（unknown を含む）",
  "処理": "値を保持するだけで、判定処理は持たない",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "verdict が Unknown の候補は安全とみなさない。"
} */
enum class Verdict { Safe, Unsafe, Unknown };

/* {
  "責務": "CandidateJudgement: 候補1手の判定と危険度を組にして表す",
  "処理": "値を保持するだけ",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "risk は0以上1以下の有限値で渡す。"
} */
struct CandidateJudgement {
    /* {
      "責務": "verdict: 候補の判定（Safe・Unsafe・Unknown）を表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "Unknown は安全扱いしない。"
    } */
    Verdict verdict;

    /* {
      "責務": "risk: 候補の危険度を表す（小さいほど良い）",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "範囲外や非有限値は choose_fallback で std::invalid_argument",
      "補足": "なし"
    } */
    double risk;
};

/* {
  "責務": "FallbackChoice: 全候補 unsafe の場合を含む、最後に選ぶ候補の結果を表す",
  "処理": "値を保持するだけで、判定処理は持たない",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
struct FallbackChoice {
    /* {
      "責務": "index: 選ばれた候補の添字を表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    std::size_t index;

    /* {
      "責務": "all_unsafe: Safe の候補が1つも無かったかを表す",
      "処理": "値を保持するだけ",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "true の場合は危険度が最小の候補（least-bad）を選んでいる。"
    } */
    bool all_unsafe;
};

/* {
  "責務": "decide_escalation: 不確かさの信号と方針から、行き先と追加探索の段階を決める（L0〜L2 の参照規則）",
  "処理": [
    "1: 数値の信号が0以上1以下の有限値か検査する",
    "2: 不確かさから行き先（route）を決める",
    "3: 候補間の差・評価器間の不一致・フラグから、追加探索が必要か決める",
    "4: 必要なければ L0、全候補 unsafe・矛盾・危険局面・Escalate の帯なら L2、それ以外は L1 とする",
    "5: max_level を超える段階は max_level に下げ、下げた事実を記録する"
  ],
  "引数": [
    "signal: 不確かさ信号の組",
    "policy: 閾値の組（検査済み）",
    "max_level: 予算が許す最大の段階（時間管理の接続点）"
  ],
  "戻り値": "行き先・必要な段階・実際の段階・理由を含む EscalationDecision",
  "副作用": "なし",
  "エラー": "数値の信号が無効なら std::invalid_argument",
  "補足": "同じ入力からは必ず同じ結果を返し、乱数や時刻を使わない（決定性）。予算を使い切っても route は Act にならず、呼び出し側は choose_fallback で扱う。"
} */
[[nodiscard]] EscalationDecision decide_escalation(const UncertaintySignal& signal, const EscalationPolicy& policy,
                                                   EscalationLevel max_level);

/* {
  "責務": "budget_max_level: 時間管理の入力から、予算が許す追加探索の最大段階を決める（時間管理の接続点）",
  "処理": [
    "1: 残り時間と秒読みの合計を、候補手の数で割って1候補あたりの時間を求める",
    "2: 1候補あたりの時間が短い段階から順に L0・L1・L2 の上限を選ぶ",
    "3: 決めた上限を返す。危険な局面かどうかは上限を変えない"
  ],
  "引数": [
    "budget: 検査済みの時間管理の入力"
  ],
  "戻り値": "EscalationLevel: decide_escalation の max_level に渡す段階",
  "副作用": "なし",
  "エラー": "なし（入力は TimeBudgetContext の生成時に検査済み）",
  "補足": "換算の閾値は Issue #300 の仮の値で、実測後に見直す。危険な局面でも時間を超えて深く探さない（時間切れは fallback で扱う）。同じ入力からは必ず同じ結果を返す。"
} */
[[nodiscard]] EscalationLevel budget_max_level(const TimeBudgetContext& budget);

/* {
  "責務": "choose_fallback: 候補から最後に指す手を選ぶ。全候補 unsafe なら least-bad を選ぶ",
  "処理": [
    "1: 候補が空でないことと risk が0以上1以下の有限値か検査する",
    "2: Safe の候補が1つでもあれば、Safe の中で risk が最小のものを選ぶ",
    "3: Safe が無ければ、全候補の中で risk が最小のものを選び all_unsafe を true にする",
    "4: risk が同じなら添字が小さい方を選ぶ"
  ],
  "引数": "candidates: 候補の判定の列（空でないこと）",
  "戻り値": "選ばれた添字と all_unsafe の有無を含む FallbackChoice",
  "副作用": "なし",
  "エラー": "候補が空、または risk が無効なら std::invalid_argument",
  "補足": "Unknown は Safe として選ばない（分からない = 安全、にはしない）。同じ入力からは必ず同じ結果を返す。"
} */
[[nodiscard]] FallbackChoice choose_fallback(const std::vector<CandidateJudgement>& candidates);

} // namespace kadoka::uncertainty
