#pragma once

/*
{
  "責務": "酒酔いアメーバの対局記録から、手番ごとの個体数記録を作り、失敗類型の自動判定と詳細 telemetry を求める",
  "依存": ["kadoka_shogi_core（局面・合法手・王手判定）", "kadoka_shogi_alpha_beta（駒価値の MaterialEvaluator）", "kadoka_shogi_sakeyoi_amoeba（個体数の集計）"]
}
*/

#include "kadoka/amoeba/amoeba_engine.hpp"
#include "kadoka/amoeba/population.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::amoeba {

/*
{
  "責務": { "SideResult": "1局の結果を、分析対象の側から見た結果として表す" },
  "値": {
    "Unfinished": "未決着（手数上限や不正手などで結果が確定しない）",
    "Win": "分析対象の側の勝ち",
    "Loss": "分析対象の側の負け",
    "Draw": "引き分け（千日手などを含む）"
  }
}
*/
enum class SideResult : std::uint8_t {
    Unfinished,
    Win,
    Loss,
    Draw,
};

/*
{
  "責務": { "MoveRecord": "分析対象の側の1手番について、手の前後の個体数と安全性の観測値を保持する" },
  "フィールド": {
    "own_before": "手番の直前の自軍の個体数（盤上と持ち駒の和）",
    "enemy_before": "手番の直前の相手の個体数",
    "own_after": "相手の応手の後の自軍の個体数。応手が無い終局では自分の手の後の値",
    "enemy_after": "相手の応手の後の相手の個体数。応手が無い終局では自分の手の後の値",
    "own_hand": "own_after の時点の自軍の持ち駒の数",
    "own_board": "own_after の時点の自軍の盤上の駒数（玉を除く）",
    "captured": "この手が相手の駒を取る捕獲なら true",
    "king_in_danger": "own_after の時点で自軍の玉が王手されているなら true",
    "material_delta": "own_after の時点の駒価値の差（自軍視点、MaterialEvaluator の百点単位）"
  },
  "補足": ["配列は手番の時系列順に並べる", "個体数の差は own_after - enemy_after で求める"]
}
*/
struct MoveRecord {
    int own_before = 0;
    int enemy_before = 0;
    int own_after = 0;
    int enemy_after = 0;
    int own_hand = 0;
    int own_board = 0;
    bool captured = false;
    bool king_in_danger = false;
    int material_delta = 0;
};

/*
{
  "責務": { "FailureThresholds": "失敗類型の自動判定と telemetry の閾値を保持する" },
  "フィールド": {
    "collapse_drop": "1手で自軍の個体数がこの数以上減ると個体数急減とする。暫定値 #325",
    "min_chain_length": "連続した捕獲がこの数以上なら捕獲連鎖とみなす。暫定値 #325",
    "hoard_min_hand": "持ち駒の数がこの数以上の手番を、持ち駒の偏りの候補とする。暫定値 #325",
    "hoard_min_records": "持ち駒の偏りの候補がこの数以上で Hoarding とする。暫定値 #325",
    "value_blind_points": "個体数で勝る手番で駒価値がこの点数以上負けていれば VALUE_BLINDNESS とする（100点=歩）。暫定値 #325",
    "stagnation_min_moves": "この手数以上指して捕獲が1回も無ければ GROWTH_STAGNATION とする。暫定値 #325"
  },
  "補足": ["閾値は Issue #325 の既存値。変えた時は判定結果が変わるため、比較の条件に含める"]
}
*/
struct FailureThresholds {
    int collapse_drop = 3;         // 暫定値 #325
    int min_chain_length = 2;      // 暫定値 #325
    int hoard_min_hand = 4;        // 暫定値 #325
    int hoard_min_records = 5;     // 暫定値 #325
    int value_blind_points = 800;  // 暫定値 #325
    int stagnation_min_moves = 40; // 暫定値 #325
};

/*
{
  "責務": { "judge_failures": "手番の記録から、該当する失敗類型を自動判定する" },
  "処理": [
    "1手で個体数が collapse_drop 以上減れば POPULATION_COLLAPSE",
    "捕獲後に自軍の個体数が捕獲前より少なければ DRUNK_CAPTURE",
    "連続捕獲（min_chain_length 以上）の後に個体数の差が連続前より悪ければ BAD_TRADE",
    "負けた局で玉が王手された手番があれば KING_NEGLECT",
    "持ち駒が多い手番が hoard_min_records 以上かつ過半なら HOARDING",
    "一時的に増えた個体数が2手以内に元へ戻れば FALSE_GROWTH",
    "個体数で勝る手番で駒価値が value_blind_points 以上負けていれば VALUE_BLINDNESS",
    "捕獲が1回も無く stagnation_min_moves 以上指していれば GROWTH_STAGNATION"
  ],
  "引数": {
    "records": "手番の時系列順の記録",
    "result": "分析対象の側から見た結果",
    "thresholds": "判定の閾値"
  },
  "戻り値": { "kinds": "該当する失敗類型（重複なし、列挙順）" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "空の記録は空の結果を返す" }
}
*/
[[nodiscard]] std::vector<FailureKind> judge_failures(std::span<const MoveRecord> records, SideResult result,
                                                      const FailureThresholds& thresholds = {});

/*
{
  "責務": { "SideTelemetry": "1局の分析対象の側について、個体数・捕獲・保有・持ち駒・勝敗の詳細 telemetry を保持する" },
  "フィールド": {
    "moves": "分析した手番数",
    "captures": "捕獲した手番数",
    "retained_captures": "捕獲後の相手の応手の後も個体数が捕獲前より増えたままの捕獲数",
    "capture_retention": "retained_captures / captures（捕獲が無ければ 0）",
    "max_capture_chain": "連続した捕獲の最長数",
    "own_peak": "個体数の最大値（own_after の最大）",
    "own_final": "最後の手番の own_after",
    "population_gain_per_100": "100手あたりの個体数の増減（記録が無ければ 0）",
    "hand_ratio_average": "持ち駒の割合（own_hand / 個体数）の平均（個体数0の手番は除く）",
    "hoarding_moves": "持ち駒が偏っていた手番の数（閾値は FailureThresholds）",
    "sacrifice_moves": "個体数が減った手番の数（犠牲）",
    "sacrifice_recovered": "犠牲の後の2手番以内に個体数が犠牲前の水準へ戻った数",
    "sacrifice_recovery_rate": "sacrifice_recovered / sacrifice_moves（犠牲が無ければ 0）",
    "ahead_at_end": "最後の手番で自軍の個体数が相手より多かったか",
    "lost_while_ahead": "個体数で勝っていた状態で負けた（個体数リードの取りこぼし）",
    "result": "分析対象の側から見た結果"
  }
}
*/
struct SideTelemetry {
    int moves = 0;
    int captures = 0;
    int retained_captures = 0;
    double capture_retention = 0.0;
    int max_capture_chain = 0;
    int own_peak = 0;
    int own_final = 0;
    double population_gain_per_100 = 0.0;
    double hand_ratio_average = 0.0;
    int hoarding_moves = 0;
    int sacrifice_moves = 0;
    int sacrifice_recovered = 0;
    double sacrifice_recovery_rate = 0.0;
    bool ahead_at_end = false;
    bool lost_while_ahead = false;
    SideResult result = SideResult::Unfinished;
};

/*
{
  "責務": { "summarize_side": "手番の記録から詳細 telemetry を求める" },
  "処理": [
    "捕獲・連続捕獲・保有の割合・持ち駒の偏りを数える",
    "犠牲の後2手番以内の回復を数える",
    "最後の手番の個体数の差から、個体数リードの有無と取りこぼしを求める"
  ],
  "引数": {
    "records": "手番の時系列順の記録",
    "result": "分析対象の側から見た結果",
    "thresholds": "閾値（持ち駒の偏りの判定に使う）"
  },
  "戻り値": { "telemetry": "詳細 telemetry" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "空の記録は既定値を返す" }
}
*/
[[nodiscard]] SideTelemetry summarize_side(std::span<const MoveRecord> records, SideResult result,
                                           const FailureThresholds& thresholds = {});

/*
{
  "責務": { "replay_side": "開始局面と指し手の列を再生し、指定した側の手番ごとの記録を作る" },
  "処理": [
    "開始局面から指し手を順に適用し、各局面を保持する",
    "指定した側が手番の各局面について、捕獲の有無・個体数・応手後の状態を求める",
    "応手が無い最後の手番は自分の手の後の局面を使う"
  ],
  "引数": {
    "initial": "開始局面（変更しない）",
    "moves": "受理された指し手の列",
    "side": "記録する側"
  },
  "戻り値": { "records": "その側の手番ごとの記録（時系列順）" },
  "副作用": { "なし": "局面は複製して使う" },
  "エラー": { "なし": "指し手が不正な局面では合法性を検査しない（呼び出し側が受理済みの列を渡す）" }
}
*/
[[nodiscard]] std::vector<MoveRecord> replay_side(const shogi::Position& initial, std::span<const shogi::Move> moves,
                                                  shogi::Color side);

} // namespace kadoka::amoeba
