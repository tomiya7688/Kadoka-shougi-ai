#pragma once

/* {
  "責務": "Expert（専門AI）の根の証拠の記録、残り予算の割当、根の証拠の統合を、対局・Core・学習に依存しない純粋な関数として提供する",
  "依存": ["標準ライブラリと engine.hpp の SearchLimits（ヘッダのみ。リンクしない）"],
  "補足": [
    "YukiExpert（#305）と ExpertRunner（#443）への接続は、依存先の実装後に行う",
    "取消し（cancel）は SearchLimits に項目が無いため、std::stop_token を呼び出し口へ別に渡す",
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
#include <stop_token>
#include <string>
#include <vector>

namespace kadoka::expert_connection {

/* {
  "責務": "時間予算の最終確定分の予約で使う下限（ミリ秒）",
  "値": 300,
  "根拠": "tests/usi_match の timeout_margin_ms=300 と同じ桁（#518）"
} */
inline constexpr std::int64_t kFinalReserveMinMs = 300;

/* {
  "責務": "時間・ノードの最終確定分の予約に使う割合（百分率）",
  "値": 10,
  "根拠": "残量の1割を最終確定に残す。既存の値が無いため Issue #518 の既定値"
} */
inline constexpr std::int64_t kFinalReservePercent = 10;

/* {
  "責務": "割当時間の超過を期限切れと扱うまでの猶予（ミリ秒）",
  "値": 50,
  "根拠": "期限で止まる探索の時刻確認の粒度を吸収するための仮値（#518）"
} */
inline constexpr std::int64_t kOverrunGraceMs = 50; // 仮値 #518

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
    "取消し（cancel）は SearchLimits に含めず、run_experts が std::stop_token を呼び出し口へ渡す",
    "割当時間が 0 の expert は run_experts が呼ばずに期限切れとする"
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
  "責務": "ExpertEntry: 1つの expert の識別子と、予算内で根の証拠を返す呼び出し口を保持する（Expert の登録の口。YukiExpert の実体は依存先の実装後に差し込む）",
  "フィールド": {
    "expert_id": "expert の識別子（空は不可）",
    "invoke": "SearchLimits と取消しの stop_token を受け取り、根の証拠を返す呼び出し。例外を投げたら失敗として扱う"
  },
  "補足": ["取消しは協調的。呼び出し口が stop_token を見て途中結果（Cancelled）を返す。強制停止はしない"]
} */
struct ExpertEntry {
    std::string expert_id;
    std::function<RootEvidence(const kadoka::shogi::SearchLimits&, std::stop_token)> invoke;
};

/* {
  "責務": "RunOptions: 実行の取消しと時計を保持する",
  "フィールド": {
    "stop": "取消しの通知（既定は取消し無し）",
    "now": "単調時計。空なら std::chrono::steady_clock（試験では固定の時計を差し込む）"
  }
} */
struct RunOptions {
    std::stop_token stop{};
    std::function<std::chrono::steady_clock::time_point()> now{};
};

/* {
  "責務": "ScaleFusion: 1つの尺度の証拠だけを統合した結果を保持する",
  "フィールド": {
    "scale": "尺度",
    "result": "その尺度の使える証拠を統合した結果"
  }
} */
struct ScaleFusion {
    ScoreScale scale = ScoreScale::Centipawn;
    FusionResult result;
};

/* {
  "責務": "ExpertRunResult: 予算の割当、expert ごとの記録された根の証拠、統合結果を1回の実行の結果としてまとめる",
  "フィールド": {
    "plan": "予算の割当と最終確定の予約",
    "records": "expert ごとの根の証拠（呼び出しの順。失敗・取消し・期限切れで呼ばなかった expert も入る）",
    "elapsed": "expert ごとの実行時間（records と同じ順。呼ばなかった expert は 0）",
    "fusion": "records 全体を fuse_root_evidence で統合した結果",
    "by_scale": "使える証拠を尺度ごとに統合した結果（尺度の列挙順。使える証拠が無い尺度は含まない）"
  }
} */
struct ExpertRunResult {
    BudgetPlan plan;
    std::vector<RootEvidence> records;
    std::vector<std::chrono::milliseconds> elapsed;
    FusionResult fusion;
    std::vector<ScaleFusion> by_scale;
};

/* {
  "責務": "fuse_by_scale: 使える根の証拠を尺度ごとに分けて統合する（尺度をまたぐ比較はしない）",
  "処理": [
    "1: 尺度の列挙順に、その尺度の使える証拠（失敗でなく根手がある）を集める",
    "2: 1件以上ある尺度だけ fuse_root_evidence で統合する"
  ],
  "引数": { "evidence": "expert ごとの根の証拠" },
  "戻り値": "尺度ごとの統合結果",
  "副作用": "なし",
  "エラー": "不正な証拠は std::invalid_argument"
} */
std::vector<ScaleFusion> fuse_by_scale(std::span<const RootEvidence> evidence);

/* {
  "責務": "select_root_evidence: 実行結果から最終の着手に使う根の証拠を1つ選ぶ",
  "処理": [
    "1: 全体の統合が採用ならその証拠",
    "2: 尺度が混在する時は、登録順で最初の使える証拠の尺度（主 expert の尺度）の統合結果を使う",
    "3: それ以外（使える証拠なし・厳密な証拠の矛盾）は選ばない"
  ],
  "引数": { "result": "run_experts の結果" },
  "戻り値": "選んだ証拠。選べない時は nullopt（呼び出し側が合法手の fallback を使う）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::optional<RootEvidence> select_root_evidence(const ExpertRunResult& result);

/* {
  "責務": "run_experts: 残量を expert へ割り当て、各 expert を順に呼び、根の証拠を記録して統合する",
  "処理": [
    "1: 入力を検証する（expert が空、呼び出し口が空なら例外）",
    "2: input.expert_count を expert の数にして plan_budget で割り当てる",
    "3: 取消し済みなら呼ばずに Cancelled、割当が 0 か全体の期限（残量 - 予約）を過ぎたら呼ばずに Deadline の証拠を記録する",
    "4: それ以外は to_search_limits の結果と stop_token を渡して呼ぶ。例外は Failed の証拠に変える。証拠の expert_id は登録の識別子にする",
    "5: 完了を申告しても割当時間 + kOverrunGraceMs を超えた証拠は Deadline にする",
    "6: 記録した証拠を全体と尺度ごとに統合する"
  ],
  "引数": { "input": "残量（expert 数は experts の要素数で置き換える）", "experts": "呼び出す expert の一覧（先頭が主 expert）", "options": "取消しと時計" },
  "戻り値": "ExpertRunResult",
  "副作用": "呼ぶと決めた expert の呼び出し口を1回ずつ呼ぶ",
  "エラー": "expert が空、呼び出し口が空、expert_id が空、または呼び出し口が返した証拠が不正な時は std::invalid_argument",
  "補足": ["統合の結果が Adopted でなくても records は返す（理由を残すため）"]
} */
ExpertRunResult run_experts(const BudgetInput& input, std::span<const ExpertEntry> experts,
                            const RunOptions& options = {});

} /* namespace kadoka::expert_connection */
