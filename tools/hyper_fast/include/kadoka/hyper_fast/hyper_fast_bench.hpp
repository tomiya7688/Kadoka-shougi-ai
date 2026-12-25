#pragma once

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/hyper_fast/hyper_fast.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::shogi::hyper_fast::bench {

/*
{
  "責務": { "TeacherEntry": "ベンチ局面 1 件と、teacher の全合法手の評価値" },
  "フィールド": {
    "position": "局面",
    "moves": "正本の合法手",
    "scores": "手ごとの teacher の評価値（手番側視点、cp。詰みは 30000）",
    "best_score": "最大の評価値",
    "mate_available": "1 手詰めがある（best_score が 30000 以上）"
  }
}
*/
struct TeacherEntry {
    Position position;
    std::vector<Move> moves;
    std::vector<int> scores;
    int best_score{0};
    bool mate_available{false};
};

/*
{
  "責務": { "Choice": "ベンチ対象が 1 局面で選んだ手と計測値" },
  "フィールド": { "move": "選んだ手", "latency_ns": "所要時間", "probes": "probe 数（無ければ 0）", "best_changes": "best の交代回数（無ければ 0）" }
}
*/
struct Choice {
    Move move{};
    std::uint64_t latency_ns{0};
    std::uint64_t probes{0};
    std::uint32_t best_changes{0};
};

using Chooser = std::function<Choice(const Position&)>;

/*
{
  "責務": { "QualityMetrics": "ある予算での品質と遅延の指標" },
  "フィールド": {
    "positions": "局面数",
    "top1": "teacher best 一致率",
    "top3": "teacher Top-3 包含率",
    "mean_regret_cp": "cp regret の平均（1 局面あたり上限 2000）",
    "blunder_rate": "regret が 300cp 以上の割合",
    "mate_miss_rate": "1 手詰めがある局面で外した割合（該当無しは 0）",
    "mate_positions": "1 手詰めがある局面数",
    "p50_ms": "遅延の中央値",
    "p95_ms": "遅延の 95 パーセンタイル",
    "p99_ms": "遅延の 99 パーセンタイル",
    "probes_per_sec": "probe/秒",
    "best_churn": "best の平均交代回数"
  }
}
*/
struct QualityMetrics {
    std::size_t positions{0};
    double top1{0};
    double top3{0};
    double mean_regret_cp{0};
    double blunder_rate{0};
    double mate_miss_rate{0};
    std::size_t mate_positions{0};
    double p50_ms{0};
    double p95_ms{0};
    double p99_ms{0};
    double probes_per_sec{0};
    double best_churn{0};
};

/*
{
  "責務": { "generate_positions": "seed から決定的に、開始局面からのランダム対局で多様な局面を作る" },
  "引数": { "seed": "乱数の種", "count": "作る局面数", "min_ply": "最小手数", "max_ply": "最大手数" },
  "戻り値": { "positions": "終端でない局面の列" }
}
*/
[[nodiscard]] std::vector<Position> generate_positions(std::uint64_t seed, std::size_t count, unsigned min_ply,
                                                       unsigned max_ply);

/*
{
  "責務": { "make_teacher_entry": "各合法手の後を αβ（玉安全評価）で読んで teacher の評価値を作る" },
  "引数": { "position": "局面", "child_depth": "着手後の探索深さ" },
  "戻り値": { "entry": "teacher の全手評価" }
}
*/
[[nodiscard]] TeacherEntry make_teacher_entry(const Position& position, int child_depth);

/*
{
  "責務": { "measure_quality": "選び手を全局面へ当てて、品質と遅延の指標を集計する" },
  "引数": { "entries": "teacher 付き局面", "chooser": "手の選び手" },
  "戻り値": { "metrics": "指標" }
}
*/
[[nodiscard]] QualityMetrics measure_quality(const std::vector<TeacherEntry>& entries, const Chooser& chooser);

/*
{
  "責務": { "initial_topk_recall": "cheap scan 直後の上位 K に teacher best が入る割合を求める" },
  "引数": { "runner": "実行器", "entries": "teacher 付き局面", "k": "上位の件数（最大 HF_TOPN）" },
  "戻り値": { "recall": "0..1" }
}
*/
[[nodiscard]] double initial_topk_recall(HyperFastRunner& runner, const std::vector<TeacherEntry>& entries,
                                         std::size_t k);

/*
{
  "責務": { "make_hyper_fast_chooser": "Hyper Fast を選び手にする（時間か work unit の予算つき）" },
  "引数": { "runner": "実行器（寿命は呼び出し側）", "limits": "探索の上限" },
  "戻り値": { "chooser": "選び手" }
}
*/
[[nodiscard]] Chooser make_hyper_fast_chooser(HyperFastRunner& runner, SearchLimits limits);

/*
{
  "責務": { "make_alpha_beta_chooser": "時間制限つきの αβ（#206 に最も近い既存の古典探索）を比較対象にする" },
  "引数": { "time_limit_ms": "時間上限（ミリ秒）", "max_depth": "深さの上限" },
  "戻り値": { "chooser": "選び手" }
}
*/
[[nodiscard]] Chooser make_alpha_beta_chooser(std::int64_t time_limit_ms, int max_depth);

/*
{
  "責務": { "make_greedy_chooser": "1 手先の駒得だけで選ぶ 1-ply greedy を比較対象にする" },
  "戻り値": { "chooser": "選び手" }
}
*/
[[nodiscard]] Chooser make_greedy_chooser();

/*
{
  "責務": { "make_random_chooser": "seed 付きの一様ランダムな合法手を比較対象にする" },
  "引数": { "seed": "乱数の種" },
  "戻り値": { "chooser": "選び手" }
}
*/
[[nodiscard]] Chooser make_random_chooser(std::uint64_t seed);

/*
{
  "責務": { "TuneOptions": "offline 学習（tiny 重みの座標降下）の設定" },
  "フィールド": { "work_units": "学習時の固定 work unit", "rounds": "座標降下の周回数", "steps": "試す重みの増減幅" }
}
*/
struct TuneOptions {
    std::uint64_t work_units{160};
    int rounds{2};
    std::vector<int> steps{-8, -4, 4, 8};
};

/*
{
  "責務": { "TuneResult": "offline 学習の結果" },
  "フィールド": { "params": "学習後の重み", "before_regret": "学習前の平均 regret", "after_regret": "学習後の平均 regret", "evaluations": "目的関数の評価回数" }
}
*/
struct TuneResult {
    hf_params params{};
    double before_regret{0};
    double after_regret{0};
    std::size_t evaluations{0};
};

/*
{
  "責務": { "tune_params": "teacher の評価値に対する平均 regret が下がるよう、重みを座標降下で offline 調整する（対局中の online learning はしない）" },
  "引数": { "entries": "学習用の teacher 付き局面", "base": "出発点の重み", "options": "設定" },
  "戻り値": { "result": "学習後の重みと前後の regret" }
}
*/
[[nodiscard]] TuneResult tune_params(const std::vector<TeacherEntry>& entries, const hf_params& base,
                                     const TuneOptions& options);

/*
{
  "責務": { "mean_regret_at_work": "固定 work unit での平均 regret を求める（重みを指定できる）" },
  "引数": { "entries": "teacher 付き局面", "params": "重み", "work_units": "固定 work unit" },
  "戻り値": { "regret": "平均 regret（cp）" }
}
*/
[[nodiscard]] double mean_regret_at_work(const std::vector<TeacherEntry>& entries, const hf_params& params,
                                         std::uint64_t work_units);

} // namespace kadoka::shogi::hyper_fast::bench
