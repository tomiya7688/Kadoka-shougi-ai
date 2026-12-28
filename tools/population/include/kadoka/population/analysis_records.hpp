#pragma once

// {
//   責務: [個体の出入り（捕獲・打ち）の追跡、TrainingRecord 行の作成、League 指標（rating の入力・勝率・先行からの勝ち転換・組み合わせ別）を提供する（#325 段13・Identity Tracking・Dataset・League 指標）],
//   依存: [kadoka_shogi_population（捕獲分析・個体数・telemetry）, kadoka_shogi_core]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::population {

/* {
  "責務": "PieceEventKind: 個体の出入りの種類",
  "補足": "Captured は相手の駒が手番側の持ち駒になること、Deployed は持ち駒を盤へ打つこと"
} */
enum class PieceEventKind : std::uint8_t {
    Captured,
    Deployed,
};

/* {
  "責務": "PopulationEvent: 1手で起きた個体の出入りを保持する（Identity Tracking の分析用の記録）",
  "フィールド": {"ply": "手数", "kind": "出入りの種類", "piece": "駒の種類（成りは外す前の種類）"}
} */
struct PopulationEvent {
    std::uint32_t ply{0};
    PieceEventKind kind{PieceEventKind::Captured};
    shogi::PieceType piece{shogi::PieceType::None};

    friend bool operator==(const PopulationEvent&, const PopulationEvent&) = default;
};

/* {
  "責務": "lifecycle_events: 合法手1手による個体の出入りを列挙する",
  "処理": ["1: 行き先に相手の駒があれば Captured を作る", "2: 打ちなら Deployed を作る", "3: それ以外は作らない"],
  "引数": {"position": "着手前の局面（変更しない）", "move": "合法手"},
  "戻り値": "出入りの列（高々1件）",
  "副作用": "なし",
  "エラー": "着手が合法でなければ std::invalid_argument（analyze_move と同じ）"
} */
[[nodiscard]] std::vector<PopulationEvent> lifecycle_events(const shogi::Position& position, const shogi::Move& move);

/* {
  "責務": "PopulationTrainingRecord: 学習用の1局面の記録（TrainingRecord へ保存する項目）を保持する",
  "フィールド": {
    "ply": "手数",
    "own_population_before": "着手前の自軍の個体数",
    "candidate_population_delta": "候補手による自軍の個体数の増減",
    "capture_chain_prediction": "捕獲連鎖の長さの予測（手番側から数えた値）",
    "retained_population_after_n": "N手後に残っている自軍の個体数（N は #325 仮の値 4）",
    "objective_score": "個体数評価の値（手番側の視点）",
    "population_label": "1行ごとの識別子（学習データの同定に使う）"
  }
} */
struct PopulationTrainingRecord {
    std::uint32_t ply{0};
    int own_population_before{0};
    int candidate_population_delta{0};
    int capture_chain_prediction{0};
    int retained_population_after_n{0};
    int objective_score{0};
    std::string population_label{};
};

/* {
  "責務": "training_record_json_line: 学習記録を1行の JSON（JSON Lines）にする",
  "処理": ["1: 項目を固定順に並べる", "2: 数値と文字列を JSON の書式で出す"],
  "引数": {"record": "学習記録"},
  "戻り値": "1行の JSON 文字列（改行を含まない）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string training_record_json_line(const PopulationTrainingRecord& record);

/* {
  "責務": "GameRecord: 1対局の結果（対象の公式AIの視点）と先行の有無を保持する（League 指標の入力）",
  "フィールド": {
    "participant": "対象の参加者の identity",
    "opponent": "相手の identity",
    "outcome": "対象の視点の結果（1 勝ち、0 引き分け、-1 負け）",
    "ever_ahead": "対局中に個体数で先行したか",
    "average_advantage": "各手の個体数の差（対象の視点）の平均",
    "last_advantage": "最後の個体数の差（対象の視点）"
  }
} */
struct GameRecord {
    std::string participant;
    std::string opponent;
    int outcome{0};
    bool ever_ahead{false};
    double average_advantage{0.0};
    int last_advantage{0};
};

/* {
  "責務": "LeagueMetrics: 対局群の指標（勝率・先行からの勝ち転換・先行しての敗北・平均の差）を保持する",
  "フィールド": {
    "games": "対局数", "wins": "勝ち数", "draws": "引き分け数", "losses": "負け数",
    "win_rate": "勝ち（引き分けは0.5）の割合",
    "average_advantage": "対局の平均の個体数の差",
    "ahead_games": "先行した対局数",
    "lead_conversion": "先行した対局のうち勝った割合（先行が無ければ空）",
    "lost_while_ahead": "先行しながら負けた対局数"
  }
} */
struct LeagueMetrics {
    int games{0};
    int wins{0};
    int draws{0};
    int losses{0};
    double win_rate{0.0};
    double average_advantage{0.0};
    int ahead_games{0};
    std::optional<double> lead_conversion{};
    int lost_while_ahead{0};
};

/* {
  "責務": "compute_league_metrics: 対局群から指標を求める",
  "処理": ["1: 勝ち・引き分け・負けを数える", "2: 勝率と平均の差を求める", "3: 先行した対局の勝ち転換と先行しての敗北を数える"],
  "引数": {"games": "対局記録の列"},
  "戻り値": "指標（対局が無ければ数値は0で、勝ち転換は空）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] LeagueMetrics compute_league_metrics(const std::vector<GameRecord>& games);

/* {
  "責務": "matchup_matrix: 参加者の組（対象と相手）ごとに指標を求める",
  "処理": ["1: 対局を (参加者, 相手) の組で分ける", "2: 組ごとに compute_league_metrics を使う"],
  "引数": {"games": "対局記録の列"},
  "戻り値": "(参加者, 相手) から指標への対応",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::map<std::pair<std::string, std::string>, LeagueMetrics>
matchup_matrix(const std::vector<GameRecord>& games);

/* {
  "責務": "subject_turn_count: 手数 plies の対局で、対象の陣営が指した手数（手番数）を返す",
  "処理": ["1: 先手は奇数手目を指すので (plies + 1) / 2 を返す", "2: 後手は偶数手目を指すので plies / 2 を返す"],
  "引数": {"plies": "指した手数（0以上）", "subject_is_black": "対象が先手か"},
  "戻り値": "対象の手番数（平均の割る数に使う）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] int subject_turn_count(int plies, bool subject_is_black);

/* {
  "責務": "SacrificeSample: 1回の自駒の損失（相手の捕獲）と、その前後の自軍の個体数を保持する（捨て駒の利得の入力）",
  "フィールド": {"lost_piece": "失った駒の種類", "population_before": "損失の前の自軍の個体数", "population_after": "N手後の自軍の個体数"}
} */
struct SacrificeSample {
    shogi::PieceType lost_piece{shogi::PieceType::None};
    int population_before{0};
    int population_after{0};
};

/* {
  "責務": "sacrifice_roi_by_piece: 失った駒の種類ごとに、個体数の変化の平均（捨て駒の利得）を求める",
  "処理": ["1: 種類ごとに（後 − 前）を集計する", "2: 件数で割って平均にする"],
  "引数": {"samples": "損失の記録の列"},
  "戻り値": "種類から平均の変化への対応（記録が無い種類は含まない）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::map<shogi::PieceType, double> sacrifice_roi_by_piece(const std::vector<SacrificeSample>& samples);

} // namespace kadoka::population
