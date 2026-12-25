#ifndef KADOKA_DATASET_PAIRWISE_BEHAVIOR_METRICS_HPP
#define KADOKA_DATASET_PAIRWISE_BEHAVIOR_METRICS_HPP

#include "kadoka/best/participant_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dataset {

// スキーマ名。対局内容の一致度レポートの識別子として使う。
inline constexpr std::string_view kPairwiseBehaviorSchemaName = "kadoka.league_pairwise_behavior";

// 対応するスキーマ版。
inline constexpr std::uint32_t kPairwiseBehaviorSchemaVersion = 1;

/*
{
  "責務": {
    "BehaviorPosition": "1参加者が1局面で示した指し手と評価値を保持する"
  },
  "フィールド": {
    "position_id": "局面ID。全参加者で同じ集合を用いる",
    "chosen_move": "選んだ指し手。意味を解釈しない不透明な文字列",
    "top_k_moves": "上位k手。順位順に並べ、長さは全局面で同じ、重複は不可",
    "evaluation": "評価値。有限な値でなければならない"
  },
  "補足": [
    "指し手の表現（USI文字列など）は呼び出し側が決め、本モジュールは同一性だけを見る"
  ]
}
*/
struct BehaviorPosition {
    std::string position_id;
    std::string chosen_move;
    std::vector<std::string> top_k_moves;
    double evaluation = 0.0;
};

/*
{
  "責務": {
    "ParticipantBehavior": "1参加者分の局面別の挙動を保持する"
  },
  "フィールド": {
    "participant": "参加者ID（best::ParticipantIdのvalue）",
    "positions": "局面ごとの挙動。全参加者で局面IDの集合が一致しなければならない"
  }
}
*/
struct ParticipantBehavior {
    best::ParticipantId participant;
    std::vector<BehaviorPosition> positions;
};

/*
{
  "責務": {
    "PairwiseBehaviorMetrics": "参加者2名の対局内容の一致度を保持する"
  },
  "フィールド": {
    "first_participant_id": "組の先頭の参加者ID（参加者ID順で小さい方）",
    "second_participant_id": "組の後の参加者ID",
    "move_agreement": "同じ指し手を選んだ局面の割合（0以上1以下）",
    "top_k_overlap": "各局面の上位k手の重なり |A∩B| / k の平均（0以上1以下）",
    "eval_correlation": "局面ごとの評価値のPearson相関（-1以上1以下）。定義できない時は省略"
  },
  "補足": [
    "eval_correlationは局面数が2未満、または片方の評価値が全局面で同一の時は定義できないため省略する",
    "閾値による判定（収束の警告など）は本構造体に含めない"
  ]
}
*/
struct PairwiseBehaviorMetrics {
    std::string first_participant_id;
    std::string second_participant_id;
    double move_agreement = 0.0;
    double top_k_overlap = 0.0;
    std::optional<double> eval_correlation;
};

/*
{
  "責務": {
    "PairwiseBehaviorReport": "全参加者の組ごとの一致度と計算条件を保持する"
  },
  "フィールド": {
    "top_k": "上位手の個数k",
    "position_count": "比較した局面数",
    "pairs": "参加者ID順で作った全組（i<j）の一致度"
  }
}
*/
struct PairwiseBehaviorReport {
    std::size_t top_k = 0;
    std::size_t position_count = 0;
    std::vector<PairwiseBehaviorMetrics> pairs;
};

/*
{
  "責務": {
    "compute_pairwise_behavior_report": "参加者の局面別挙動から全組の一致度（指し手一致・上位k重なり・評価相関）を計算する"
  },
  "引数": {
    "participants": "2名以上の参加者の挙動。入力順は結果に影響しない"
  },
  "戻り値": "参加者ID順・局面数・組ごとの一致度を含むレポート",
  "処理": [
    "参加者ID（空・重複を拒否）と局面（空・ID重複・指し手の空・評価値の非有限・上位手の長さ不一致や重複を拒否）を検査する",
    "全参加者の局面IDの集合が一致しない入力を拒否する",
    "局面IDの昇順に揃え、参加者ID順の全組（i<j）について3指標を計算する",
    "評価相関は、局面数が2未満、または片方の評価値が全局面で同一なら省略する"
  ],
  "エラー": {
    "invalid_argument": "参加者が2名未満、入力が上記の検査に違反するとき、または評価値の範囲が大きく相関の計算が溢れるとき"
  },
  "副作用": "なし（入力を変更しない）"
}
*/
[[nodiscard]] PairwiseBehaviorReport
compute_pairwise_behavior_report(std::span<const ParticipantBehavior> participants);

/*
{
  "責務": {
    "serialize_pairwise_behavior_report": "レポートを固定キー順・小数6桁の決定的なJSON文字列へ変換する"
  },
  "引数": {
    "report": "直列化するレポート"
  },
  "戻り値": "kadoka.league_pairwise_behavior version 1 のJSON文字列。欠損の評価相関はnull",
  "処理": [
    "キー順を固定し、小数は printf の %.6f で丸める（二進数の値に従う丸め）",
    "文字列は JSON の規則に従ってエスケープする"
  ],
  "エラー": {
    "invalid_argument": "指標の数値が非有限のとき（構造体を直接組み立てた場合のみ起こる）"
  }
}
*/
[[nodiscard]] std::string serialize_pairwise_behavior_report(const PairwiseBehaviorReport& report);

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_PAIRWISE_BEHAVIOR_METRICS_HPP
