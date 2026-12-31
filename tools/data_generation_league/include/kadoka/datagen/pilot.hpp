#pragma once

#include "kadoka/datagen/generation_game.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "MoveVerdict: 生成者の評価を使わない独立検査の判定を識別する",
  "補足": "判定元の名前は independent_reply_v1。浅い検査なので ok は安全の証明ではない"
} */
enum class MoveVerdict : std::uint8_t { ok, material_blunder, allows_mate };

/* {
  "責務": "judge_move: 1手を、生成者と独立した浅い検査で判定する",
  "引数": "before: 着手前の局面 / move: 合法手",
  "戻り値": "相手に1手詰めがあれば allows_mate、相手の駒取りと取り返しで駒差が3歩以上下がれば material_blunder、他は ok",
  "処理": "着手後の相手の全合法手を調べ、駒取りは同じ升への最善の取り返しまで読む。自分の手が詰みなら ok",
  "補足": "3歩の基準は仮値（#500）。全参加者と対照へ同じ基準を使う"
} */
[[nodiscard]] MoveVerdict judge_move(const shogi::Position& before, const shogi::Move& move);

/* {
  "責務": "PilotMetrics: pilot の1群（リーグまたは対照）の品質・多様性・速度を軸ごとに保持する",
  "フィールド": {
    "games": "局数",
    "moves": "手数の合計",
    "replayed_games": "指し手列を合法に再生できた局数",
    "abnormal_games": "異常停止の局数",
    "budget_cutoff_games": "手数の予算で打ち切った局数",
    "duplicate_games": "指し手列が既出の局数",
    "endgame_games": "終盤の手数（80手、仮値 #500）に達した局数",
    "unique_positions": "手数を除いた非重複の着手前局面の数",
    "useful_positions": "非重複局面のうち、そこで指した手が ok だった数",
    "material_blunders": "material_blunder の手数",
    "allowed_mates": "allows_mate の手数",
    "cell_entropy": "cell のエントロピー（bit）",
    "cpu_seconds": "対局の CPU 時間の合計（独立検査の時間は含まない）"
  },
  "補足": "単一の点数へまとめない（#500）"
} */
struct PilotMetrics {
    std::size_t games = 0;
    std::size_t moves = 0;
    std::size_t replayed_games = 0;
    std::size_t abnormal_games = 0;
    std::size_t budget_cutoff_games = 0;
    std::size_t duplicate_games = 0;
    std::size_t endgame_games = 0;
    std::size_t unique_positions = 0;
    std::size_t useful_positions = 0;
    std::size_t material_blunders = 0;
    std::size_t allowed_mates = 0;
    double cell_entropy = 0.0;
    double cpu_seconds = 0.0;
};

/* {
  "責務": "measure_pilot: 生成局の列から PilotMetrics を作る",
  "引数": "games: 平手初期局面から始まる生成局の列",
  "戻り値": "軸ごとの指標。空の入力は全て0",
  "処理": "指し手列を合法再生しながら、重複・局面・独立検査・終盤到達・CPU 時間を数える。再生できない局は replayed_games に数えない"
} */
[[nodiscard]] PilotMetrics measure_pilot(const std::vector<GeneratedGame>& games);

/* {
  "責務": "PilotThresholds: pilot の合否に使う閾値を保持する",
  "フィールド": {
    "min_games": "判定に必要な各群の最少局数",
    "max_duplicate_rate": "リーグの重複局率の上限",
    "max_bad_move_ratio": "一様ランダム対照に対する、リーグの悪手率の比の上限",
    "min_entropy_ratio": "一様ランダム対照に対する、cell エントロピーの比の下限",
    "min_useful_ratio": "決定論対照に対する、有用局面/CPU時間の比の下限"
  },
  "補足": "pilot の実行前に決めた初期値（#500）。実測と根拠は設計書の生成ジョブと品質に書く"
} */
struct PilotThresholds {
    std::size_t min_games = 20;       // 仮値 #500
    double max_duplicate_rate = 0.05; // 仮値 #500
    double max_bad_move_ratio = 0.7;  // 仮値 #500
    double min_entropy_ratio = 0.8;   // 仮値 #500
    double min_useful_ratio = 1.0;    // 仮値 #500
};

/* {
  "責務": "ThresholdCheck: 閾値1件の判定結果を保持する",
  "フィールド": {
    "name": "軸の名前",
    "value": "実測値",
    "limit": "閾値",
    "passed": "合格なら true"
  }
} */
struct ThresholdCheck {
    std::string name;
    double value = 0.0;
    double limit = 0.0;
    bool passed = false;
};

/* {
  "責務": "judge_pilot: リーグ群を一様ランダム対照・決定論対照と比べ、閾値の合否を返す",
  "引数": "league: リーグ群 / uniform: 一様ランダム対照 / greedy: balanced 決定論対照 / thresholds: 閾値",
  "戻り値": "標本数、再生率、異常停止、重複、悪手率、多様性、有用局面/CPU時間の順の判定",
  "処理": "軸ごとに独立に判定する。分母が0の比は不合格にする"
} */
[[nodiscard]] std::vector<ThresholdCheck> judge_pilot(const PilotMetrics& league, const PilotMetrics& uniform,
                                                      const PilotMetrics& greedy, const PilotThresholds& thresholds);

/* {
  "責務": "allocate_games: 各 family の最低 quota を確保し、残りを不足の大きさに比例して配分する",
  "引数": "deficits: family ごとの不足の大きさ（0以上） / total: 配分する局数 / min_quota: family ごとの最低局数",
  "戻り値": "deficits と同じ順の局数。総和は total",
  "処理": "最低 quota の後、残りを比例配分し、端数は大きい順（同じなら先頭）に1局ずつ足す。不足が全て0なら均等",
  "エラー": "family が無い、不足が負か非有限、total が最低 quota の合計未満は std::invalid_argument"
} */
[[nodiscard]] std::vector<std::size_t> allocate_games(const std::vector<double>& deficits, std::size_t total,
                                                      std::size_t min_quota);

/* {
  "責務": "GroupContribution: family や選択プリセットなどの1グループが、生成した局面へどれだけ寄与したかを保持する",
  "フィールド": {
    "group": "グループ名",
    "games": "グループの参加者が加わった局数",
    "moves": "グループの参加者が指した、合法に再生できた手数",
    "material_blunders": "そのうち material_blunder の手数",
    "allowed_mates": "そのうち allows_mate の手数",
    "useful_positions": "グループが ok の手を指した非重複局面の数",
    "exclusive_useful_positions": "useful_positions のうち、他のグループが供給していない局面の数（除外すると失う数）",
    "game_cpu_seconds": "グループが加わった局の CPU 時間の合計（相手の分も含む）"
  },
  "補足": "CPU 時間は局単位でしか測らないため、相手の分を分けられない（#500）。単一の点数へまとめない"
} */
struct GroupContribution {
    std::string group;
    std::size_t games = 0;
    std::size_t moves = 0;
    std::size_t material_blunders = 0;
    std::size_t allowed_mates = 0;
    std::size_t useful_positions = 0;
    std::size_t exclusive_useful_positions = 0;
    double game_cpu_seconds = 0.0;
};

/* {
  "責務": "measure_contributions: 生成局の列から、グループ別の寄与（leave-one-group-out の失う局面を含む）を測る",
  "引数": "games: 平手初期局面から始まる生成局の列 / group_of: 参加者 ID からグループ名への対応",
  "戻り値": "グループ名の昇順に並べた GroupContribution の列。局が無ければ空",
  "処理": "各局を合法再生し、手番の参加者のグループへ手数と独立検査の判定を加える。局面を供給したグループが1つだけなら固有の局面に数える",
  "エラー": "group_of に無い参加者 ID を含む局は std::invalid_argument",
  "補足": "既にある棋譜からグループを除く集計で、除外した配分での再対局ではない（#500）"
} */
[[nodiscard]] std::vector<GroupContribution> measure_contributions(const std::vector<GeneratedGame>& games,
                                                                   const std::map<std::string, std::string>& group_of);

} // namespace kadoka::datagen
