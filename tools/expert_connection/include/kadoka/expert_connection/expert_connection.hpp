#pragma once

/* {
  "責務": "Expert（専門AI）の根の証拠の記録、残り予算の割当、根の証拠の統合を、対局・Core・学習に依存しない純粋な関数として提供する",
  "依存": ["標準ライブラリと engine.hpp の SearchLimits（ヘッダのみ。リンクしない）"],
  "補足": [
    "YukiExpert（#305）と ExpertRunner（#443）への接続は、依存先の実装後に行う",
    "取消し（cancel）は SearchLimits に項目が無いため、to_search_limits に含めない",
    "証明の検証（Core の合法手・終局判定）は本モジュールに含めない"
  ]
} */

#include "kadoka/engine.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::expert_connection {

/* {
  "責務": "時間予算の最終確定分の予約で使う下限（ミリ秒）",
  "値": 300, "状態": "仮の値（#518）",
  "根拠": "本文に根拠は無い。tests/usi_match の timeout_margin_ms（既定 500、テストの設定 300）と同じ桁を目安にした（#518）"
} */
inline constexpr std::int64_t kFinalReserveMinMs = 300;

/* {
  "責務": "時間・ノードの最終確定分の予約に使う割合（百分率）",
  "値": 10, "状態": "仮の値（#518）",
  "根拠": "残量の1割を最終確定に残す。既存の値が無いため Issue #518 の既定値"
} */
inline constexpr std::int64_t kFinalReservePercent = 10;

/* {
  "責務": "ScoreScale: 評価値の尺度を表す。異なる尺度の値は直接比べず、統合を拒否する",
  "値": {
    "Centipawn": "評価値（センチポーン）",
    "WinRate": "勝率（0 以上 1 以下）"
  }
} */
enum class ScoreScale : std::uint8_t {
    Centipawn,
    WinRate,
};

/* {
  "責務": "Bound: 評価値が点の値か、境界か、推定かを表す（#443 の exact / lower / upper / estimate に対応）",
  "値": {
    "Exact": "厳密な値（完了した探索または検証済みの証明に基づく）",
    "Lower": "下界（点の値ではない）",
    "Upper": "上界（点の値ではない）",
    "Estimate": "推定値（点の値の推定）"
  }
} */
enum class Bound : std::uint8_t {
    Exact,
    Lower,
    Upper,
    Estimate,
};

/* {
  "責務": "StopReason: expert が探索を止めた理由を表す",
  "値": {
    "Completed": "予定の深さまで完了した",
    "Deadline": "期限に達して途中で止まった",
    "Cancelled": "外部の取消しで止まった",
    "NodeLimit": "ノード上限に達して止まった",
    "Failed": "expert が失敗した（結果は使わない）"
  }
} */
enum class StopReason : std::uint8_t {
    Completed,
    Deadline,
    Cancelled,
    NodeLimit,
    Failed,
};

/* {
  "責務": "RootEvidence: 1つの expert が根の局面について返した証拠を保持する",
  "フィールド": {
    "expert_id": "expert の識別子（空は不可）",
    "move": "根の着手（USI 形式）。失敗時は空でよい",
    "scale": "評価値の尺度",
    "bound": "評価値の種別",
    "score": "評価値（有限値）",
    "completed_depth": "完了した探索の深さ",
    "nodes": "探索したノード数",
    "stop": "停止理由",
    "fallback": "合法手の確保など、既定の簡易手段による結果なら true（同じ条件では主探索の結果より後に置く）",
    "model_version": "expert の版（評価関数・設定の版。空でよい）"
  },
  "補足": ["SearchResult.score_cp へは無条件に代入しない（#443 の v3）"]
} */
struct RootEvidence {
    std::string expert_id;
    std::string move;
    ScoreScale scale = ScoreScale::Centipawn;
    Bound bound = Bound::Estimate;
    double score = 0.0;
    unsigned completed_depth = 0;
    std::uint64_t nodes = 0;
    StopReason stop = StopReason::Completed;
    bool fallback = false;
    std::string model_version;
};

/* {
  "責務": "BudgetInput: 予算を割り当てる前の残量と expert 数を保持する",
  "フィールド": {
    "remaining": "残り時間（0 以上）",
    "node_limit": "残りノード上限（無制限なら nullopt）",
    "expert_count": "割り当てる expert の数（1 以上）"
  }
} */
struct BudgetInput {
    std::chrono::milliseconds remaining{0};
    std::optional<std::uint64_t> node_limit{};
    std::size_t expert_count = 1;
};

/* {
  "責務": "ExpertBudget: 1つの expert に割り当てた時間とノード上限を保持する",
  "フィールド": {
    "time": "割当時間",
    "node_limit": "割当ノード上限（無制限なら nullopt）"
  }
} */
struct ExpertBudget {
    std::chrono::milliseconds time{0};
    std::optional<std::uint64_t> node_limit{};
};

/* {
  "責務": "BudgetPlan: 残量を expert へ均等に割り当てた結果と、最終確定分の予約を保持する",
  "フィールド": {
    "experts": "expert ごとの割当（要素数は expert_count と同じ）",
    "reserved_final": "最終確定（検証と選択）に残す時間",
    "reserved_nodes": "最終確定に残すノード数（ノード上限が無ければ 0）"
  },
  "補足": ["割当の合計と予約の合計は、残量と一致する"]
} */
struct BudgetPlan {
    std::vector<ExpertBudget> experts;
    std::chrono::milliseconds reserved_final{0};
    std::uint64_t reserved_nodes = 0;
};

/* {
  "責務": "FusionStatus: 根の証拠の統合結果の種類を表す",
  "値": {
    "Adopted": "1つの根の証拠を採用した",
    "Empty": "証拠が1つも無い",
    "AllFailed": "使える証拠が無い（全 expert 失敗）",
    "MixedScale": "使える証拠の尺度が混在し、統合を拒否した",
    "ContradictoryExact": "厳密な証拠が異なる根手を指した（矛盾）"
  }
} */
enum class FusionStatus : std::uint8_t {
    Adopted,
    Empty,
    AllFailed,
    MixedScale,
    ContradictoryExact,
};

/* {
  "責務": "FusionResult: 根の証拠の統合結果と、採用した証拠を保持する",
  "フィールド": {
    "status": "統合結果の種類",
    "chosen": "採用した根の証拠（採用時のみ値を持つ）"
  }
} */
struct FusionResult {
    FusionStatus status = FusionStatus::Empty;
    std::optional<RootEvidence> chosen{};
};

/* {
  "責務": "plan_budget: 残量から expert ごとの時間とノード上限を均等に割り当て、最終確定分を予約する",
  "処理": [
    "1: 入力を検証する",
    "2: 残量の1割と下限 kFinalReserveMinMs の大きい方を、残量の上限で切り詰めて時間の予約とする",
    "3: 残りを expert 数で均等に割り、端数は最終確定分に残す",
    "4: ノード上限があれば、同じ割合で予約し、残りを均等に割る"
  ],
  "引数": { "input": "残量と expert 数" },
  "戻り値": "割当と予約。合計は残量と一致する",
  "副作用": "なし",
  "エラー": "残量が負、expert 数が 0 の時は std::invalid_argument"
} */
BudgetPlan plan_budget(const BudgetInput& input);

/* {
  "責務": "to_search_limits: 1つの expert の割当を既存の SearchLimits へ変換する（時間とノード上限）",
  "処理": [
    "1: 割当時間が負なら例外にする",
    "2: 割当時間を time_limit へ入れる",
    "3: ノード上限を node_limit へ入れる（無制限なら空のまま）"
  ],
  "引数": { "budget": "expert 1つの割当" },
  "戻り値": "SearchLimits。depth_limit は空のまま",
  "副作用": "なし",
  "エラー": "割当時間が負の時は std::invalid_argument",
  "補足": [
    "取消し（cancel）は SearchLimits に項目が無いため含めない。Engine の cancel 契約の確定後（依存: #443）に追加する",
    "割当時間が 0 の時の扱い（即時停止か）は ExpertRunner 側で決める"
  ]
} */
kadoka::shogi::SearchLimits to_search_limits(const ExpertBudget& budget);

/* {
  "責務": "fuse_root_evidence: 複数の expert の根の証拠から、採用する1つを決める。決められない時は理由を返す",
  "処理": [
    "1: 各証拠を検証する（expert_id・評価値・根手を確認する）",
    "2: 失敗した証拠を外す。使える証拠が無ければ AllFailed",
    "3: 使える証拠の尺度が混在すれば MixedScale を返し、統合しない",
    "4: 厳密（Exact）な証拠どうしで根手が異なれば ContradictoryExact を返す",
    "5: 種別の順位（Exact、Estimate、Lower/Upper）、完了の有無、深さ、ノード数、expert_id の順で1つ選ぶ"
  ],
  "引数": { "evidence": "expert ごとの根の証拠" },
  "戻り値": "統合結果。採用できた時だけ chosen を持つ",
  "副作用": "なし",
  "エラー": "expert_id が空、評価値が有限でない、または完了・中断の証拠に根手が無い時は std::invalid_argument"
} */
FusionResult fuse_root_evidence(std::span<const RootEvidence> evidence);

/* {
  "責務": "ExpertCall: 1つの expert を、割り当てられた SearchLimits で呼び、根の証拠を返す関数の型（ExpertRunner の差し替え点。#305 の YukiExpert と #443 の ExpertRunner は、この型の関数として接続する）",
  "引数": { "limits": "この expert に割り当てた時間とノード上限" },
  "戻り値": "根の証拠。例外を送出した時は Failed の証拠として扱う",
  "副作用": "expert の実行（呼び出し側の実装による）",
  "補足": ["依存先の実装前は、テストの fake を使う（#518）"]
} */
using ExpertCall = std::function<RootEvidence(const kadoka::shogi::SearchLimits& limits)>;

/* {
  "責務": "ExpertEntry: 呼び出す expert の識別子と呼び出し関数の組を保持する",
  "フィールド": {
    "expert_id": "expert の識別子（空は不可）。返された証拠の expert_id はこの値に揃える",
    "call": "expert を呼ぶ関数（ExpertCall）"
  }
} */
struct ExpertEntry {
    std::string expert_id;
    ExpertCall call;
};

/* {
  "責務": "ExpertRunOutcome: 予算付きの expert 実行の結果（割当、各 expert の証拠、統合結果）を保持する",
  "フィールド": {
    "plan": "予算の割当と最終確定の予約",
    "evidence": "expert ごとの根の証拠（入力の順序と同じ）",
    "fusion": "根の証拠の統合結果"
  }
} */
struct ExpertRunOutcome {
    BudgetPlan plan;
    std::vector<RootEvidence> evidence;
    FusionResult fusion;
};

/* {
  "責務": "run_budgeted_experts: 残量を expert へ均等に割り当て、各 expert を SearchLimits 付きで呼び、根の証拠を統合する（接続の I/F）",
  "処理": [
    "1: expert_id が空の entry を拒否する",
    "2: input の expert_count を experts の数に揃えて plan_budget で割り当てる",
    "3: 各 expert を to_search_limits の結果で呼ぶ。例外を送出した expert は Failed の証拠にする",
    "4: 返された証拠の expert_id を entry の expert_id に揃える",
    "5: fuse_root_evidence で統合する"
  ],
  "引数": {
    "experts": "呼び出す expert の一覧（空は不可）",
    "input": "残量とノード上限。expert_count は experts の数で置き換える"
  },
  "戻り値": "予算の割当、証拠、統合結果",
  "副作用": "各 expert の呼び出し（ExpertCall の中身による）",
  "エラー": "experts が空、expert_id が空、残量が負の時は std::invalid_argument。統合の入力が不正な時も std::invalid_argument（呼び出し側の実装の不備）"
} */
ExpertRunOutcome run_budgeted_experts(std::span<const ExpertEntry> experts, const BudgetInput& input);

} /* namespace kadoka::expert_connection */
