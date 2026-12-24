#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "GameEnd: 生成した1局の停止理由を識別する。正常終局・予算打切り・異常を区別する",
  "補足": "予算打切りは引分として数えない（#500）。値の順序は保存形式の一部なので変更しない"
} */
enum class GameEnd : std::uint8_t {
    normal,
    budget_cut,
    abnormal,
};

/* {
  "責務": "GeneratedGameSummary: 生成済みの1局について品質レポートに必要な要約を保持する",
  "フィールド": {
    "job_key": "生成ジョブの一意キー（重複判定に使う）",
    "config_index": "league_configs 上の先手側参加者の添字（参加者別の対局数はこの添字で数える）",
    "legal_replay": "全着手を合法手として再生できたか",
    "end": "停止理由",
    "cell_keys": "局面descriptorを粗く離散化した cell のキー（局面ごとに1件）",
    "cpu_micros": "対局に使った CPU 時間（マイクロ秒）"
  },
  "補足": "cell_keys は厳密な局面履歴 key とは別物で、希少性の集計にだけ使う（#500）"
} */
struct GeneratedGameSummary {
    std::string job_key;
    std::size_t config_index = 0;
    bool legal_replay = false;
    GameEnd end = GameEnd::abnormal;
    std::vector<std::string> cell_keys;
    std::uint64_t cpu_micros = 0;
};

/* {
  "責務": "GenerationQualityReport: 生成全体の合法性・停止理由・重複・局面 cell の多様性・CPU 費用を保持する",
  "フィールド": {
    "game_count": "重複を除いた対局数",
    "legal_game_count": "合法に再生できた対局数",
    "normal_end_count": "正常終局の対局数",
    "budget_cut_count": "予算打切りの対局数（引分に含めない）",
    "abnormal_end_count": "異常終了の対局数",
    "duplicate_job_count": "同じ job_key が再度現れて除外した件数",
    "games_per_config": "参加者添字ごとの対局数（config_count の長さ）",
    "position_count": "全局面数（重複を除いた対局の cell_keys の総数）",
    "unique_cell_count": "現れた cell の種類数",
    "repeated_cell_rate": "局面のうち既出の cell に当たった割合",
    "cell_entropy_bits": "cell の出現頻度の Shannon エントロピー（bit）",
    "total_cpu_micros": "全対局の CPU 時間の合計（マイクロ秒）",
    "cpu_micros_per_unique_cell": "新しい cell 1種類あたりの CPU 時間（マイクロ秒）"
  },
  "補足": "率と平均は分母が0の時に0とする。値は報告用で、採否の判定はしない（#500）"
} */
struct GenerationQualityReport {
    std::size_t game_count = 0;
    std::size_t legal_game_count = 0;
    std::size_t normal_end_count = 0;
    std::size_t budget_cut_count = 0;
    std::size_t abnormal_end_count = 0;
    std::size_t duplicate_job_count = 0;
    std::vector<std::size_t> games_per_config;
    std::size_t position_count = 0;
    std::size_t unique_cell_count = 0;
    double repeated_cell_rate = 0.0;
    double cell_entropy_bits = 0.0;
    std::uint64_t total_cpu_micros = 0;
    double cpu_micros_per_unique_cell = 0.0;
};

/* {
  "責務": "compute_generation_quality: 生成済みの対局要約から品質・多様性・速度のレポートを作る",
  "引数": "games: 生成済みの対局要約（生成順） / config_count: league_configs の件数",
  "戻り値": "重複 job_key を除いた集計結果",
  "処理": "同じ job_key の2件目以降を除外し、合法性・停止理由・参加者別件数を数える。cell の出現頻度から反復率とエントロピーを計算し、CPU 時間を新規 cell で割る",
  "補足": "job_key が空、cell_key が空、config_index が config_count 以上の入力は std::invalid_argument。空入力は全て0のレポートを返す（#500）"
} */
[[nodiscard]] GenerationQualityReport compute_generation_quality(const std::vector<GeneratedGameSummary>& games,
                                                                 std::size_t config_count);

} // namespace kadoka::datagen
