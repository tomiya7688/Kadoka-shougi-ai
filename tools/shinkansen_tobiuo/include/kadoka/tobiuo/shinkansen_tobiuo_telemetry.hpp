#pragma once

// {
//   責務: [新幹線トビウオの計測: 消費の記録・集計と、失敗類型の自動分類（Issue #327）],
//   依存: [kadoka_shogi_shinkansen_tobiuo]
// }

#include "kadoka/engine.hpp"
#include "kadoka/tobiuo/shinkansen_tobiuo.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::tobiuo {

/*
{
  "責務": { "ThinkSample": "任意の Engine の 1 回の探索の消費（相手側の時系列にも使う）" },
  "フィールド": {
    "nodes": "Engine が報告したノード数",
    "micros": "経過時間（マイクロ秒）",
    "depth": "Engine が報告した深さ",
    "timed_out": "時間制限を超えたか"
  }
}
*/
struct ThinkSample {
    std::uint64_t nodes = 0;
    std::int64_t micros = 0;
    unsigned depth = 0;
    bool timed_out = false;
};

/*
{
  "責務": { "RecordingEngine": "別の Engine を包み、探索ごとの消費を記録する。着手は変えない" },
  "フィールド": {
    "inner_": "包む Engine（寿命は呼び出し側が保証する）",
    "samples_": "古い順の消費の記録"
  },
  "補足": ["#326 など任意の相手を同じ形で測れる"]
}
*/
class RecordingEngine final : public shogi::Engine {
  public:
    // {
    //   "責務": { "RecordingEngine": "包む Engine を受け取る" },
    //   "引数": { "inner": "包む Engine" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    explicit RecordingEngine(shogi::Engine& inner);

    // {
    //   "責務": { "name": "包んだ Engine の名前を返す" },
    //   "戻り値": { "name": "名前" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   "責務": { "search": "包んだ Engine で探索し、消費を記録する" },
    //   "引数": { "position": "局面", "limits": "制限" },
    //   "戻り値": { "result": "包んだ Engine の結果そのまま" },
    //   "副作用": { "samples_": "1 件増える" },
    //   "エラー": { "例外": "包んだ Engine の例外をそのまま伝える" }
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   "責務": { "history_aware": "包んだ Engine が履歴を使うかを返す" },
    //   "戻り値": { "aware": "包んだ Engine の値" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] bool history_aware() const override;

    // {
    //   "責務": { "search": "履歴つきの要求を包んだ Engine へ渡し、消費を記録する" },
    //   "引数": { "request": "局面・制限・履歴" },
    //   "戻り値": { "result": "包んだ Engine の結果そのまま" },
    //   "副作用": { "samples_": "1 件増える" },
    //   "エラー": { "例外": "包んだ Engine の例外をそのまま伝える" }
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    // {
    //   "責務": { "respond_to_mutual_impasse_offer": "持将棋の合意の応答を包んだ Engine へ任せる" },
    //   "引数": { "position": "局面" },
    //   "戻り値": { "response": "包んだ Engine の応答" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] shogi::MutualImpasseResponse
    respond_to_mutual_impasse_offer(const shogi::Position& position) override;

    // {
    //   "責務": { "samples": "消費の記録を返す" },
    //   "戻り値": { "samples": "古い順の記録" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] const std::vector<ThinkSample>& samples() const;

  private:
    shogi::Engine& inner_;
    std::vector<ThinkSample> samples_{};
};

/*
{
  "責務": { "SelfComputeMetrics": "1 個体の消費の集計" },
  "フィールド": {
    "moves": "探索の回数",
    "average_micros": "平均の思考時間",
    "p95_micros": "95 パーセント点の思考時間",
    "average_nodes": "手あたりのノード数",
    "average_depth": "平均の深さ",
    "fast_exit_rate": "先読みで即指しした割合",
    "bank_remaining": "終局時の ComputeBank の残高",
    "critical_nodes": "臨界局面で使ったノード数",
    "timeouts": "時間超過の回数",
    "total_micros": "思考時間の合計"
  }
}
*/
struct SelfComputeMetrics {
    std::size_t moves = 0;
    double average_micros = 0.0;
    std::int64_t p95_micros = 0;
    double average_nodes = 0.0;
    double average_depth = 0.0;
    double fast_exit_rate = 0.0;
    std::uint64_t bank_remaining = 0;
    std::uint64_t critical_nodes = 0;
    std::size_t timeouts = 0;
    std::int64_t total_micros = 0;
};

// {
//   責務: [summarize_self_compute: 消費と判断の記録を集計する],
//   引数: [think: 消費の記録] [trace: 判断の記録（無ければ空）],
//   戻り値: [metrics: 集計。記録が無い項目は 0],
//   処理: [1: 平均と 95 パーセント点（最近順位法）を求める] [2: 即指し率・臨界の投資・残高を求める]
// }
[[nodiscard]] SelfComputeMetrics summarize_self_compute(const std::vector<ThinkSample>& think,
                                                        const std::vector<MoveTrace>& trace);

// {
//   責務: [strength_per_cpu_second: 得点を自分の思考秒で割る（strength per compute）],
//   引数: [score: 対局の得点] [metrics: 消費の集計],
//   戻り値: [value: 秒あたりの得点。思考時間が 0 なら 0],
//   処理: [1: 秒に換算して割る]
// }
[[nodiscard]] double strength_per_cpu_second(double score, const SelfComputeMetrics& metrics);

// 対局を片側から見た勝敗
enum class SelfOutcome : std::uint8_t { Win, Loss, Draw };

/*
{
  "責務": { "FailureThresholds": "失敗の分類の閾値を保持する" },
  "フィールド": {
    "fast_loss_ratio": "負けた対局で、使ったノード数が基準予算のこの割合未満なら FAST_LOSS（#327 仮）",
    "winning_cp": "勝勢とみなす値（#327 仮）",
    "maze_shocks": "勝てなかった対局で、衝撃がこの回数以上なら MAZE_CAPTURED（#327 仮）"
  }
}
*/
struct FailureThresholds {
    double fast_loss_ratio = 0.5; // #327 仮
    int winning_cp = 500;         // #327 仮
    std::size_t maze_shocks = 2;  // #327 仮
};

/*
{
  "責務": { "classify_tobiuo_failures": "1 局の判断の記録と勝敗から、失敗類型を付ける" },
  "処理": [
    "類型ごとの条件（設計書の表）を記録の順に調べる",
    "同じ類型は 1 回だけ返す"
  ],
  "引数": {
    "trace": "1 局の判断の記録",
    "outcome": "この個体の勝敗",
    "config": "警報・候補幅・即指しの閾値を持つ設定",
    "thresholds": "分類の閾値",
    "reference_width": "別の探索設定で同じ局面を測った平均候補幅（無ければ ENGINE_SPECIFIC_OVERFIT は判定しない）"
  },
  "戻り値": { "failures": "該当した類型（列挙の順）" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::vector<TobiuoFailure> classify_tobiuo_failures(const std::vector<MoveTrace>& trace,
                                                                  SelfOutcome outcome, const TobiuoConfig& config = {},
                                                                  const FailureThresholds& thresholds = {},
                                                                  std::optional<double> reference_width = {});

} // namespace kadoka::tobiuo
