#pragma once

/* {
  "責務": "ブザービーターの対局実行・指標（Buzzer vs 相手の benchmark）と Terminal Dashboard を提供する。相手（カタツムリ #344 など）は着手関数で接続する",
  "依存": ["termination_search", "kadoka_shogi_core"]
} */

#include "kadoka/specialty/termination_search.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::specialty {

/* {
  "責務": "TerminationPlayer: 対局者の接続口",
  "引数": ["history: 開始局面から現局面までの列"],
  "戻り値": "合法手"
} */
using TerminationPlayer = std::function<shogi::Move(std::span<const shogi::Position> history)>;

/* {
  "責務": "make_buzzer_player: ブザービーターの対局者を作る",
  "引数": ["preset: プリセット", "config: 終局性の設定", "search: 探索予算", "evaluator: 勝敗評価（空なら駒割り）"],
  "戻り値": "対局者",
  "エラー": "呼出し時に合法手が無ければ std::logic_error"
} */
[[nodiscard]] TerminationPlayer make_buzzer_player(TerminationPreset preset, TerminationConfig config,
                                                   TerminationSearchConfig search, OutcomeEvaluator evaluator = {});

/* {
  "責務": "make_random_player: seed で再現できる一様ランダムの対局者を作る（benchmark の Random）",
  "引数": ["seed: 乱数の種"],
  "戻り値": "対局者",
  "エラー": "呼出し時に合法手が無ければ std::logic_error"
} */
[[nodiscard]] TerminationPlayer make_random_player(std::uint64_t seed);

/* {
  "責務": "TerminationGame: 1局の記録（remaining plies telemetry の元）",
  "フィールド": {
    "plies": "指した手数",
    "reason": "終了理由。手数上限の打切りは Ongoing（正常終局ではない）",
    "winner": "勝った色（引分け・打切りは空）",
    "usi_moves": "指し手",
    "remaining": "ルール上の終了の時だけの各局面の実際の残り手数",
    "self_destruct_moves": "色ごと（先手・後手）の、指した直後に相手へ即詰みを許した手数",
    "missed_terminal_moves": "色ごとの、即終局の手があるのに選ばなかった手数",
    "moves_by_color": "色ごとの着手数"
  }
} */
struct TerminationGame {
    std::uint32_t plies{0};
    TerminalReason reason{TerminalReason::Ongoing};
    std::optional<shogi::Color> winner{};
    std::vector<std::string> usi_moves{};
    std::vector<RemainingPliesRecord> remaining{};
    std::array<std::uint32_t, 2> self_destruct_moves{};
    std::array<std::uint32_t, 2> missed_terminal_moves{};
    std::array<std::uint32_t, 2> moves_by_color{};
};

/* {
  "責務": "play_termination_game: 1局を指し、Core の終局・千日手で止める",
  "引数": ["start: 開始局面", "black: 先手", "white: 後手", "max_plies: 打切り手数（1以上）"],
  "戻り値": "対局の記録",
  "エラー": "max_plies が0、対局者が空、非合法手は std::invalid_argument"
} */
[[nodiscard]] TerminationGame play_termination_game(const shogi::Position& start, const TerminationPlayer& black,
                                                    const TerminationPlayer& white, std::uint32_t max_plies);

/* {
  "責務": "TerminationMetrics: 片側の対局群の指標",
  "フィールド": {
    "games": "局数",
    "censored": "手数上限で打切った局数",
    "length": "全局の手数の平均と中央値（打切りは上限値なので下限値）",
    "within16": "16手以内にルール上の終了をした割合",
    "within32": "32手以内にルール上の終了をした割合",
    "win_rate": "勝率",
    "loss_rate": "敗率",
    "draw_rate": "引分け率（打切りを含まない）",
    "self_destruction_rate": "自分の着手のうち即詰みを許した割合",
    "missed_immediate_terminal": "即終局を逃した手の総数"
  }
} */
struct TerminationMetrics {
    std::size_t games{0};
    std::size_t censored{0};
    GameLengthSummary length{};
    double within16{0.0};
    double within32{0.0};
    double win_rate{0.0};
    double loss_rate{0.0};
    double draw_rate{0.0};
    double self_destruction_rate{0.0};
    std::uint32_t missed_immediate_terminal{0};
};

/* {
  "責務": "TerminationBenchmark: 同じ相手・開始局面・色での候補と基準の比較",
  "フィールド": {
    "candidate": "候補（Buzzer）の指標",
    "baseline": "基準の指標",
    "termination_gain": "基準の平均手数 - 候補の平均手数（正なら終局が早まった）",
    "earlier": "is_earlier_termination の判定"
  }
} */
struct TerminationBenchmark {
    TerminationMetrics candidate{};
    TerminationMetrics baseline{};
    double termination_gain{0.0};
    bool earlier{false};
};

/* {
  "責務": "run_termination_benchmark: 各開始局面で先後を入れ替え、候補対相手と基準対相手を指して比べる",
  "引数": ["openings: 開始局面（空でない）", "candidate: 候補", "baseline: 基準", "opponent: 相手（例: カタツムリ）", "max_plies: 打切り手数"],
  "戻り値": "比較結果",
  "エラー": "開始局面が空、対局の入力が不正なら std::invalid_argument"
} */
[[nodiscard]] TerminationBenchmark run_termination_benchmark(std::span<const shogi::Position> openings,
                                                             const TerminationPlayer& candidate,
                                                             const TerminationPlayer& baseline,
                                                             const TerminationPlayer& opponent,
                                                             std::uint32_t max_plies);

/* {
  "責務": "termination_dashboard_json: #405 の Buzzer Terminal Dashboard の項目を JSON にする（#323 の GUI が描画する接続口）",
  "引数": ["decision: 1手の決定（selected が必要）", "actual_remaining: 対局後の実際の残り手数（対局中は空）"],
  "戻り値": "JSON 文字列（読んでいない horizon は null）",
  "エラー": "selected が無い、範囲外なら std::invalid_argument"
} */
[[nodiscard]] std::string termination_dashboard_json(const TerminationDecision& decision,
                                                     std::optional<std::uint32_t> actual_remaining);

/* {
  "責務": "termination_dashboard_html: #323 の GUI が無くても見られる単独の HTML の表にする",
  "引数": ["decision: 1手の決定", "actual_remaining: 実際の残り手数"],
  "戻り値": "HTML 文書",
  "エラー": "termination_dashboard_json と同じ"
} */
[[nodiscard]] std::string termination_dashboard_html(const TerminationDecision& decision,
                                                     std::optional<std::uint32_t> actual_remaining);

} /* namespace kadoka::specialty */
