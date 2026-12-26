#pragma once

#include "kadoka/datagen/game_record.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "LeagueQualityReport: 生成局の集合から、停止理由・結果・安全状態・開始由来・重複の件数と率を保持する",
  "フィールド": {
    "game_count": "検査を通過した生成局の数",
    "normal_end_count": "正常終局の数",
    "budget_cutoff_count": "予算打切りの数（引分に数えない）",
    "abnormal_count": "異常停止の数（引分に数えない）",
    "unobserved_count": "結果が未観測の局の数",
    "draw_count": "引分の局の数（正常終局のみ）",
    "duplicate_job_count": "job_key が既出の局の数（重複排除の確認用）",
    "move_count": "全局の手数の合計",
    "unsafe_move_count": "採用手が dangerous または proven_loss だった手の数",
    "unchecked_move_count": "採用手が unchecked（未検査）だった手の数",
    "initial_start_count": "初期局面から始まった局の数",
    "opening_start_count": "合法 prefix から始まった局の数",
    "archive_start_count": "archive 分岐から始まった局の数",
    "normal_end_rate": "normal_end_count / game_count（0件なら0）",
    "duplicate_rate": "duplicate_job_count / game_count（0件なら0）",
    "unsafe_move_rate": "unsafe_move_count / move_count（0手なら0）",
    "cpu_measured_game_count": "cpu_seconds を計測済みの局の数",
    "cpu_measured_move_count": "計測済みの局に含まれる手数の合計（局面数に相当）",
    "total_cpu_seconds": "計測済みの局の CPU 時間の合計（秒）",
    "cpu_seconds_per_move": "total_cpu_seconds / cpu_measured_move_count（0手なら0）"
  },
  "補足": "速度は計測済みの局だけで求め、未計測の局を0秒として混ぜない（#500）。品質の判定元別の集計は未実装（#500）"
} */
struct LeagueQualityReport {
    std::size_t game_count = 0;
    std::size_t normal_end_count = 0;
    std::size_t budget_cutoff_count = 0;
    std::size_t abnormal_count = 0;
    std::size_t unobserved_count = 0;
    std::size_t draw_count = 0;
    std::size_t duplicate_job_count = 0;
    std::size_t move_count = 0;
    std::size_t unsafe_move_count = 0;
    std::size_t unchecked_move_count = 0;
    std::size_t initial_start_count = 0;
    std::size_t opening_start_count = 0;
    std::size_t archive_start_count = 0;
    double normal_end_rate = 0.0;
    double duplicate_rate = 0.0;
    double unsafe_move_rate = 0.0;
    std::size_t cpu_measured_game_count = 0;
    std::size_t cpu_measured_move_count = 0;
    double total_cpu_seconds = 0.0;
    double cpu_seconds_per_move = 0.0;
};

/* {
  "責務": "summarize_league_quality: 生成局の集合から品質レポート（停止理由・結果・安全・開始由来・重複）を作る",
  "引数": "records: 生成局の記録の列（順序は問わない）",
  "戻り値": "LeagueQualityReport。空の入力では全件数と率が0",
  "処理": "各記録を validate_game_record で検査してから、停止理由・結果・手ごとの安全状態・開始由来を数える。job_key の既出を重複として数える",
  "補足": "不正な記録は std::invalid_argument を送出し、集計しない。率は分母が0なら0を返す（#500）"
} */
[[nodiscard]] LeagueQualityReport summarize_league_quality(const std::vector<GameRecord>& records);

/* {
  "責務": "cell_entropy_bits: 局面cellの出現列からShannonエントロピー（bit）を計算し、多様性の指標にする",
  "引数": "cells: 各局面が属する cell のキーの列（空文字も1つの cell として数える）",
  "戻り値": "エントロピー（0以上、log2の単位）。空の列や単一cellのみなら0",
  "処理": "キーごとの件数を数え、p = 件数 / 総数 として -Σ p log2 p を計算する",
  "補足": "cell の定義（進行度・駒差などの離散化）は呼び出し側の責務。rare cell の増分は同一 snapshot の比較で行う（#500）"
} */
[[nodiscard]] double cell_entropy_bits(const std::vector<std::string>& cells);

} // namespace kadoka::datagen
