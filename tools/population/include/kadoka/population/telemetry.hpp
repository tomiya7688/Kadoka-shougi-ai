#pragma once

// {
//   責務: [個体数の telemetry（盤上・持ち駒・合計・相手・増減）を記録し、対局の列から失敗分類と要約を求める],
//   依存: [kadoka_shogi_population（個体数・捕獲分析）, kadoka_shogi_alpha_beta（駒価値の差）, kadoka_shogi_core（局面）]
// }

#include "kadoka/population/capture_analysis.hpp"
#include "kadoka/population/population.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace kadoka::population {

// 失敗分類の閾値。すべて #325 仮の値。実測後に設計書の既定値の節で見直す。
inline constexpr int kCollapseDropPieces = 3; // 1手で手番側の個体数が減った数がこの値以上で崩壊
inline constexpr int kHoardingMinHand = 6;    // 持ち駒がこの数以上の状態が続くと退化の候補
inline constexpr std::size_t kHoardingWindow = 20;   // 退化と判定する連続手数
inline constexpr std::size_t kStagnationWindow = 30; // 捕獲が無いまま続くと停滞と判定する手数
inline constexpr int kAheadMarginPieces = 2; // 個体数がこの数以上多い状態を「個体数で先行」とする
inline constexpr int kValueBlindnessMaterial = 1000; // 駒価値の差がこの値以上の不足で価値の盲目を疑う（飛の価値）

/* {
  "責務": "PopulationTelemetry: 1局面（または1手の前後）の個体数の記録を保持する",
  "フィールド": {
    "board_own_count": "盤上の自駒の数（玉を除く）",
    "hand_own_count": "持ち駒の数",
    "total_own_population": "自軍の個体数（盤上と持ち駒の和。二重計上しない）",
    "opponent_population": "相手の個体数",
    "population_delta": "1手の前後の自軍の個体数の増減（局面だけの記録では 0）"
  },
  "補足": "board と hand は別々に記録し、打ちは hand から board への移動として delta は 0 になる"
} */
struct PopulationTelemetry {
    int board_own_count{0};
    int hand_own_count{0};
    int total_own_population{0};
    int opponent_population{0};
    int population_delta{0};

    friend bool operator==(const PopulationTelemetry&, const PopulationTelemetry&) = default;
};

/* {
  "責務": "TraceStep: 手番側の1手分の対局記録（個体数・駒価値・捕獲・玉の危険）を保持する",
  "フィールド": {
    "telemetry": "着手前の個体数の記録",
    "material_margin": "着手前の駒価値の差（手番側の視点、MaterialEvaluator の値）",
    "captured_by_own": "この手で相手の駒を取ったか",
    "own_king_in_check": "着手前に手番側の玉が王手されているか"
  },
  "補足": "1つの trace には1人の手番側の手だけを並べる"
} */
struct TraceStep {
    PopulationTelemetry telemetry{};
    int material_margin{0};
    bool captured_by_own{false};
    bool own_king_in_check{false};
};

/* {
  "責務": "make_telemetry: 局面1つの個体数の記録を作る",
  "処理": ["1: 手番側と相手側の個体数を数える", "2: 増減は 0 として記録する"],
  "引数": {"position": "記録する局面（変更しない）"},
  "戻り値": "個体数の記録",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] PopulationTelemetry make_telemetry(const shogi::Position& position);

/* {
  "責務": "make_trace_step: 着手前の局面と（任意の）着手から、1手分の対局記録を作る",
  "処理": ["1: 着手前の個体数を記録する", "2: 着手があれば捕獲と個体数の増減を分析する", "3: 駒価値の差と玉の王手を記録する"],
  "引数": {"before": "着手前の局面（変更しない）", "move": "指す手。空なら局面だけを記録する"},
  "戻り値": "1手分の対局記録",
  "副作用": "なし",
  "エラー": "着手が合法手でない場合は std::invalid_argument"
} */
[[nodiscard]] TraceStep make_trace_step(const shogi::Position& before, const std::optional<shogi::Move>& move);

/* {
  "責務": "FailureKind: 酒酔いアメーバの失敗の分類（Issue #325 の失敗分類の8種）",
  "処理": ["1: 種類ごとに対局記録の列から判定する"],
  "補足": "名前は failure_kind_name で返す"
} */
enum class FailureKind {
    DrunkCapture,
    PopulationCollapse,
    BadTrade,
    KingNeglect,
    Hoarding,
    FalseGrowth,
    ValueBlindness,
    GrowthStagnation,
};

/* {
  "責務": "failure_kind_name: 失敗分類の名前（DRUNK_CAPTURE など）を返す",
  "処理": ["1: 種類から名前を選ぶ"],
  "引数": {"kind": "失敗分類"},
  "戻り値": "英大文字の名前",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view failure_kind_name(FailureKind kind);

/* {
  "責務": "classify_failures: 1人の手番側の対局記録の列から、該当する失敗分類を列挙する",
  "処理": ["1: 個体数・捕獲・玉の危険・駒価値を順に読む", "2: 各分類の条件を判定する", "3: 種類の順に重複なく並べる"],
  "引数": {"trace": "1人の手番側の手の記録（時系列順）"},
  "戻り値": "該当する失敗分類（重複なし、列挙順）",
  "副作用": "なし",
  "エラー": "なし。空の列は空の結果"
} */
[[nodiscard]] std::vector<FailureKind> classify_failures(const std::vector<TraceStep>& trace);

/* {
  "責務": "PopulationSummary: 1人の手番側の対局記録の要約（Issue #325 の固有の指標の一部）を保持する",
  "フィールド": {
    "average_own_population": "各手の前の自軍の個体数の平均",
    "peak_own_population": "自軍の個体数の最大",
    "final_own_population": "最後の記録の自軍の個体数（着手前）",
    "final_population_advantage": "最後の記録の個体数の差（自軍 − 相手）",
    "captures": "捕獲の手の数",
    "retained_after_capture_ratio": "捕獲の手のうち、次の記録で自軍の個体数が捕獲前より減らなかった割合（捕獲が無ければ 0）",
    "population_gained_per_100_moves": "100手あたりの自軍の個体数の増減（最初の記録から最後の記録まで）"
  }
} */
struct PopulationSummary {
    double average_own_population{0.0};
    int peak_own_population{0};
    int final_own_population{0};
    int final_population_advantage{0};
    int captures{0};
    double retained_after_capture_ratio{0.0};
    double population_gained_per_100_moves{0.0};
};

/* {
  "責務": "summarize_trace: 1人の手番側の対局記録の列から要約を求める",
  "処理": ["1: 平均・最大・最後の値を求める", "2: 捕獲の数と取り返されなかった割合を数える", "3: 100手あたりの増減を求める"],
  "引数": {"trace": "1人の手番側の手の記録（時系列順、1件以上）"},
  "戻り値": "要約",
  "副作用": "なし",
  "エラー": "空の列は std::invalid_argument"
} */
[[nodiscard]] PopulationSummary summarize_trace(const std::vector<TraceStep>& trace);

/* {
  "責務": "is_lost_while_population_ahead: 個体数で先行しながら負けた対局かを判定する（失敗の可視化）",
  "処理": ["1: 先行（個体数の差が kAheadMarginPieces 以上）の記録が1つでもあるか調べる", "2: 負けと先行が両方あれば真とする"],
  "引数": {"trace": "1人の手番側の手の記録（時系列順）", "own_lost": "この手番側が負けたか"},
  "戻り値": "個体数で先行しながら負けたら true",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] bool is_lost_while_population_ahead(const std::vector<TraceStep>& trace, bool own_lost);

} // namespace kadoka::population
