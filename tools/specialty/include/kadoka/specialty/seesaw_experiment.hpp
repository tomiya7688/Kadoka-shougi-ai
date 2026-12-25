#pragma once

/*
{
  "責務": [
    "シーソーの対局実験（mirror-match・anti-symmetry exploiter対局・ベンチマーク）と #323 overlay 用のJSONを提供する"
  ],
  "依存": [
    "seesaw_policy（着手選択）",
    "seesaw_symmetry（対称度）",
    "kadoka_shogi_core（終局判定・USI）"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/specialty/seesaw_policy.hpp"
#include "kadoka/specialty/seesaw_symmetry.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "ExploitTactic": "相手（崩す側）の1手の戦術的な性質を表す（観測用ラベル）"
  },
  "処理": [
    "Check: 王手",
    "Promotion: 成り",
    "Capture: 駒を取る",
    "Drop: 持駒を打つ",
    "OneWing: 1・2・3筋または7・8・9筋への手（上の性質が無いもの）",
    "Quiet: 上のどれにも当たらない手"
  ],
  "副作用": [],
  "エラー": []
}
*/
enum class ExploitTactic : std::uint8_t {
    Quiet,
    OneWing,
    Check,
    Promotion,
    Capture,
    Drop,
};

/*
{
  "責務": {
    "classify_exploit_tactic": "合法手1手を ExploitTactic に分類する（Check > Promotion > Capture > Drop > OneWing > Quiet の順で最初に当たるもの）"
  },
  "処理": [
    "手後の局面で相手が王手されているか調べる",
    "成り・取る・打つの有無を Move と盤面から調べる",
    "着手先の筋が片翼（1-3筋、7-9筋）か調べる"
  ],
  "引数": {
    "position": "手番側の局面（手前）",
    "move": "分類する合法手"
  },
  "戻り値": {
    "tactic": "分類結果"
  },
  "副作用": [],
  "エラー": {
    "なし": "合法手であることは呼び出し側の責任"
  }
}
*/
[[nodiscard]] ExploitTactic classify_exploit_tactic(const shogi::Position& position, const shogi::Move& move);

/*
{
  "責務": {
    "exploit_tactic_name": "ExploitTactic を軌跡へ書く英小文字の名前へ変換する"
  },
  "処理": ["enum 値を固定名へ対応付ける"],
  "引数": {
    "tactic": "変換する分類"
  },
  "戻り値": {
    "name": "分類名（quiet・one_wing・check・promotion・capture・drop のいずれか）"
  },
  "副作用": [],
  "エラー": []
}
*/
[[nodiscard]] std::string_view exploit_tactic_name(ExploitTactic tactic) noexcept;

/*
{
  "責務": {
    "MatchTrace": "1局の対称性の軌跡と各手の記録を表す"
  },
  "フィールド": {
    "start_total": "開始局面の合成値",
    "totals": "各手後の合成値",
    "repair_gains": "各手の RepairGain（手前→手後の合成値の差）",
    "exploiter_plies": "各手が相手（崩す側）の手か",
    "usi_moves": "各手の USI 表記",
    "exploit_tactics": "各手の分類名（シーソーの手は seesaw、相手の手は ExploitTactic の名前）",
    "seesaw_moves": "シーソーが指した手数",
    "center_file_moves": "シーソーの手のうち5筋へ動かした数",
    "stop_reason": "終了理由（max_plies・terminal・no_legal_moves）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct MatchTrace {
    double start_total{0.0};
    std::vector<double> totals{};
    std::vector<double> repair_gains{};
    std::vector<bool> exploiter_plies{};
    std::vector<std::string> usi_moves{};
    std::vector<std::string> exploit_tactics{};
    int seesaw_moves{0};
    int center_file_moves{0};
    std::string stop_reason{};
};

/*
{
  "責務": {
    "play_seesaw_match": "両側を同じ（または別の）シーソー設定で指す対局（mirror-match）を行う"
  },
  "処理": [
    "1: 手番側の設定で着手を選ぶ",
    "2: 終局・合法手なしなら止める",
    "3: 軌跡に合成値と RepairGain を記録する",
    "4: max_plies まで繰り返す"
  ],
  "引数": {
    "start": "開始局面",
    "max_plies": "最大手数（0以上）",
    "black": "先手の設定",
    "white": "後手の設定"
  },
  "戻り値": [
    "対局の軌跡"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定が不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] MatchTrace play_seesaw_match(const shogi::Position& start, int max_plies, const SeesawPolicyConfig& black,
                                           const SeesawPolicyConfig& white);

/*
{
  "責務": {
    "play_exploiter_match": "シーソーと anti-symmetry exploiter（相手が対称性を崩す手を選ぶ）の対局を行う"
  },
  "処理": [
    "1: seesaw_color の手番では seesaw の設定で選ぶ",
    "2: 相手の手番では select_anti_symmetry_move で崩す手を選ぶ",
    "3: 軌跡に記録し、終局・合法手なしで止める"
  ],
  "引数": {
    "start": "開始局面",
    "max_plies": "最大手数（0以上）",
    "seesaw": "シーソーの設定",
    "seesaw_color": "シーソーの色",
    "exploiter_weights": "相手が崩す際に測る成分の重み"
  },
  "戻り値": [
    "対局の軌跡"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定や重みが不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] MatchTrace play_exploiter_match(const shogi::Position& start, int max_plies,
                                              const SeesawPolicyConfig& seesaw, shogi::Color seesaw_color,
                                              const SymmetryWeights& exploiter_weights);

/*
{
  "責務": {
    "SeesawBenchmark": "複数局面での対称性ベンチマークの集計を表す"
  },
  "フィールド": {
    "samples": "局面数",
    "average_symmetry": "全手後の合成値の平均",
    "average_repair_gain_after_exploiter": "相手の崩し直後のシーソーの RepairGain の平均",
    "average_residual_asymmetry": "全手後の残存非対称度の平均",
    "center_file_move_rate": "シーソーの手に占める5筋の手の割合",
    "mean_recovery_plies": "相手の崩しから合成値が崩し前の水準へ戻るまでの手数の平均（戻らなければ残り手数）",
    "exploiter_forcing_rate": "相手の手のうち王手・成り・取る手の割合",
    "trajectory_diversity": "全局の手（USI）のうち異なる手の割合（手の多様性）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct SeesawBenchmark {
    int samples{0};
    double average_symmetry{0.0};
    double average_repair_gain_after_exploiter{0.0};
    double average_residual_asymmetry{0.0};
    double center_file_move_rate{0.0};
    double mean_recovery_plies{0.0};
    double exploiter_forcing_rate{0.0};
    double trajectory_diversity{0.0};
};

/*
{
  "責務": {
    "run_seesaw_benchmark": "複数局面でシーソー対 exploiter の対局を行い、ベンチマーク指標を集計する"
  },
  "処理": [
    "1: 各局面で play_exploiter_match（シーソーは先手）を行う",
    "2: 軌跡から各指標を集計する",
    "3: 局面数で平均する"
  ],
  "引数": {
    "starts": "開始局面の列",
    "plies": "1局の最大手数",
    "seesaw": "シーソーの設定",
    "exploiter_weights": "相手の崩す重み"
  },
  "戻り値": [
    "集計結果（局面が無ければ samples は 0）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定や重みが不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] SeesawBenchmark run_seesaw_benchmark(const std::vector<shogi::Position>& starts, int plies,
                                                   const SeesawPolicyConfig& seesaw,
                                                   const SymmetryWeights& exploiter_weights);

/*
{
  "責務": {
    "aggregate_seesaw_traces": "対局の軌跡の列からベンチマーク指標を集計する（対局に依存しない純粋な集計）"
  },
  "処理": [
    "1: 各軌跡の配列の長さが手数と一致するかを検査する",
    "2: 全手の合成値・残存非対称度・RepairGain・分類ラベル・USI を順に数える",
    "3: 相手の崩し直後の RepairGain・崩しからの回復手数・中央の手の数を数える",
    "4: 件数の割合（0件なら0）と平均を求める"
  ],
  "引数": {
    "traces": "対局の軌跡の列（各局面1件）"
  },
  "戻り値": [
    "集計結果（軌跡が無ければ samples は 0 で他の指標も 0）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "軌跡の配列の長さが totals と一致しなければ invalid_argument"
  ]
}
*/
[[nodiscard]] SeesawBenchmark aggregate_seesaw_traces(const std::vector<MatchTrace>& traces);

/*
{
  "責務": {
    "build_symmetry_overlay_json": "#323 League GUI の盤面 overlay 用に、左右のマス対応と各種指標を JSON 文字列にする"
  },
  "処理": [
    "1: 81マスの左右対応（駒・一致フラグ）を並べる",
    "2: 成分・RepairGain・残存非対称度を書く",
    "3: 最も対称な手（選んだ手）・一般最善手・最も非対称にする手（相手視点）を書く"
  ],
  "引数": {
    "position": "手番側の局面",
    "choice": "シーソーの選択結果",
    "general_best": "一般AIの最善手（無ければ nullopt）",
    "weights": "成分の重み"
  },
  "戻り値": [
    "JSON 文字列（キーは英小文字・数字・_）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] std::string build_symmetry_overlay_json(const shogi::Position& position, const SeesawChoice& choice,
                                                      const std::optional<shogi::Move>& general_best,
                                                      const SymmetryWeights& weights);

} // namespace kadoka::specialty::seesaw
