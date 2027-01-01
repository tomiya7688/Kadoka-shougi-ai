#pragma once

/* {
  "責務": "攻撃性能の対局記録から、詰み到達・寄せ・勝ち切り・攻撃失敗・探索コストの指標を集計する純粋な関数を提供する（対局の実行は含まない）",
  "依存": "標準ライブラリのみ",
  "補足": ["対局の実行（Core 依存）は別の層に残し、ここは記録の集計だけを行う", "関連 Issue は #195"]
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace kadoka::attack_metrics {

/* {
  "責務": "攻撃側から見た1局（または1局面の攻撃試行）の結果",
  "値": {
    "Win": "攻撃側が勝ち切った",
    "Loss": "攻撃側が負けた",
    "Draw": "引き分けた",
    "Unknown": "判定できなかった（集計では別に数える）"
  }
} */
enum class Outcome {
    Win,
    Loss,
    Draw,
    Unknown,
};

/* {
  "責務": "攻撃性能の1件の記録（局面・結果・詰み主張と検証結果・探索コスト）を表す",
  "フィールド": {
    "id": "固定 SFEN 集合の中の局面の識別子（表示と照合に使う）",
    "known_win": "独立に勝ちが確認された局面か（勝ち切り率の分母に入る）",
    "outcome": "攻撃側の結果",
    "plies": "手数（0 以上）",
    "mate_claimed": "攻撃側が詰みを見つけたと主張したか",
    "mate_truth": "独立検査による詰みの真偽（未確認は nullopt）",
    "nodes": "探索ノード数（0 以上）",
    "time_ms": "探索時間（ミリ秒、0 以上の有限値）"
  },
  "副作用": "なし",
  "エラー": "値の範囲が不正な場合は compute_attack_metrics が invalid_argument を送出する"
} */
struct AttackRecord {
    std::string id;
    bool known_win = false;
    Outcome outcome = Outcome::Unknown;
    int plies = 0;
    bool mate_claimed = false;
    std::optional<bool> mate_truth;
    std::int64_t nodes = 0;
    double time_ms = 0.0;
};

/* {
  "責務": "信頼区間の下限と上限を表す",
  "フィールド": {
    "low": "下限（0 以上 1 以下）",
    "high": "上限（0 以上 1 以下）"
  }
} */
struct Interval {
    double low = 0.0;
    double high = 0.0;
};

/* {
  "責務": "攻撃性能の集計結果を表す（比率は分母が無ければ nullopt）",
  "フィールド": {
    "n_records": "記録の件数",
    "win_count": "攻撃側が勝った件数（寄せ成功数）",
    "loss_count": "攻撃側が負けた件数",
    "draw_count": "引き分けの件数",
    "unknown_count": "判定できなかった件数",
    "known_win_count": "独立に勝ちが確認された局面の件数（勝ち切り率の分母）",
    "known_win_win_count": "独立に勝ちが確認された局面で勝ち切った件数",
    "known_win_unknown_count": "独立に勝ちが確認された局面で結果が unknown の件数（別集計）",
    "win_conversion_rate": "勝ち切り率（known_win_win_count / known_win_count）",
    "win_conversion_ci95": "勝ち切り率の 95% Wilson 信頼区間",
    "mate_detection_rate": "詰み発見率（詰みが真の局面のうち詰みと主張した割合）",
    "mate_accuracy": "詰み正答率（真偽が確認できた記録のうち主張と真偽が一致した割合）",
    "false_proof_rate": "誤証明率（詰みと主張し真偽が確認できた記録のうち、実際は詰みでない割合）",
    "attack_failure_rate": "攻撃失敗率（負けと引き分けの割合。件数全体が分母）",
    "mean_win_plies": "寄せ手数（勝った記録の平均手数）",
    "mean_nodes": "1件あたりの平均探索ノード数",
    "mean_time_ms": "1件あたりの平均探索時間（ミリ秒）"
  }
} */
struct AttackMetrics {
    std::size_t n_records = 0;
    std::size_t win_count = 0;
    std::size_t loss_count = 0;
    std::size_t draw_count = 0;
    std::size_t unknown_count = 0;
    std::size_t known_win_count = 0;
    std::size_t known_win_win_count = 0;
    std::size_t known_win_unknown_count = 0;
    std::optional<double> win_conversion_rate;
    std::optional<Interval> win_conversion_ci95;
    std::optional<double> mate_detection_rate;
    std::optional<double> mate_accuracy;
    std::optional<double> false_proof_rate;
    std::optional<double> attack_failure_rate;
    std::optional<double> mean_win_plies;
    std::optional<double> mean_nodes;
    std::optional<double> mean_time_ms;
};

/* {
  "責務": "攻撃性能の記録の列から AttackMetrics を集計する",
  "処理": [
    "各記録の値の範囲を検査する",
    "結果ごとに件数と寄せ手数を数える",
    "勝ちが確認された局面を分母にして勝ち切り率と信頼区間を求める",
    "詰みの真偽が確認できた記録から詰み発見率・詰み正答率・誤証明率を求める",
    "探索ノード数と時間の平均を求める"
  ],
  "引数": {
    "records": "攻撃性能の記録の列（空でもよい）"
  },
  "戻り値": "集計結果 AttackMetrics",
  "副作用": "なし",
  "エラー": "plies や nodes が負、time_ms が負または非有限の場合は invalid_argument",
  "補足": ["空の列は件数 0 と、すべて nullopt の結果を返す", "unknown の結果は勝ち切り率の分子に入れず、known_win_unknown_count で別に数える"]
} */
[[nodiscard]] AttackMetrics compute_attack_metrics(std::span<const AttackRecord> records);

/* {
  "責務": "成功数と試行数から 95% Wilson 信頼区間を求める",
  "処理": ["試行数 0 は nullopt を返す", "成功数が試行数を超えるなら例外を送出する", "Wilson のスコア区間を [0, 1] に収めて返す"],
  "引数": {
    "successes": "成功数（試行数以下）",
    "trials": "試行数"
  },
  "戻り値": "下限と上限の Interval。試行数 0 のときは nullopt",
  "副作用": "なし",
  "エラー": "成功数が試行数を超える場合は invalid_argument",
  "補足": ["z は 1.959963984540054（両側 95%）を使う"]
} */
[[nodiscard]] std::optional<Interval> wilson_interval_95(std::size_t successes, std::size_t trials);

} // namespace kadoka::attack_metrics
