#ifndef KADOKA_DATASET_LEAGUE_DIVERSITY_METRICS_HPP
#define KADOKA_DATASET_LEAGUE_DIVERSITY_METRICS_HPP

#include "kadoka/best/participant_registry.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dataset {

// スキーマ名。serialize/deserializeの識別子として使い、他形式の文書を拒否する。
inline constexpr std::string_view kLeagueDiversitySchemaName = "kadoka.league_diversity_metrics";

// 対応するスキーマ版。これ以外の版は読み込みを拒否する。
inline constexpr std::uint32_t kLeagueDiversitySchemaVersion = 1;

/*
{
  "責務": {
    "LeagueOutcomeCounts": "1参加者が得た勝ち・引き分け・負けの件数を保持する"
  },
  "フィールド": {
    "wins": "勝ちの件数",
    "draws": "引き分けの件数",
    "losses": "負けの件数"
  }
}
*/
struct LeagueOutcomeCounts {
    std::uint64_t wins = 0;
    std::uint64_t draws = 0;
    std::uint64_t losses = 0;
};

/*
{
  "責務": {
    "LeagueContributionRecord": "データセットプールへ寄与した1参加者分の入力記録を保持する"
  },
  "フィールド": {
    "participant": "寄与した参加者ID（best::ParticipantIdのvalue）",
    "family": "参加者の系統名。全記録で省略するか、全記録で指定する",
    "sample_count": "この参加者が寄与したサンプル数",
    "outcomes": "任意の対局結果件数。省略可"
  },
  "補足": [
    "family未指定の記録が含まれる場合は家系別内訳を作らない",
    "family指定と未指定が混在する入力はinvalid_argumentで拒否する"
  ]
}
*/
struct LeagueContributionRecord {
    best::ParticipantId participant;
    std::optional<std::string> family;
    std::uint64_t sample_count = 0;
    std::optional<LeagueOutcomeCounts> outcomes;
};

/*
{
  "責務": {
    "LeagueDiversityOptions": "多様性指標の計算条件を保持する"
  },
  "フィールド": {
    "max_share_threshold": "単一参加者の寄与率に対する警告閾値。0より大きく1以下でなければならない"
  },
  "補足": [
    "既定値0.5は、1参加者がプールの半分を超えたときに警告する設定を表す",
    "警告判定は max_share > max_share_threshold の厳密な比較で行う"
  ]
}
*/
struct LeagueDiversityOptions {
    double max_share_threshold = 0.5;
};

/*
{
  "責務": {
    "ParticipantContribution": "参加者ごとの寄与量と寄与率を保持する"
  },
  "フィールド": {
    "participant_id": "参加者ID",
    "family": "系統名。入力に系統が無い場合は省略",
    "sample_count": "寄与したサンプル数",
    "share": "全体に占める寄与率（0以上1以下）"
  }
}
*/
struct ParticipantContribution {
    std::string participant_id;
    std::optional<std::string> family;
    std::uint64_t sample_count = 0;
    double share = 0.0;
};

/*
{
  "責務": {
    "FamilyContribution": "系統ごとの参加者数・寄与量・寄与率を保持する"
  },
  "フィールド": {
    "family": "系統名",
    "participant_count": "その系統に属する参加者数",
    "sample_count": "その系統の寄与サンプル数の合計",
    "share": "全体に占める寄与率"
  }
}
*/
struct FamilyContribution {
    std::string family;
    std::uint32_t participant_count = 0;
    std::uint64_t sample_count = 0;
    double share = 0.0;
};

/*
{
  "責務": {
    "LeagueOutcomeSummary": "対局結果件数をプール全体で集計した結果を保持する"
  },
  "フィールド": {
    "wins/draws/losses": "結果件数の合計",
    "reported_participants": "結果件数を報告した参加者数",
    "entropy_nats": "勝ち・引き分け・負けの分布のShannonエントロピー（自然対数）"
  },
  "補足": [
    "件数の合計が0の場合、entropy_natsは0とする"
  ]
}
*/
struct LeagueOutcomeSummary {
    std::uint64_t wins = 0;
    std::uint64_t draws = 0;
    std::uint64_t losses = 0;
    std::uint32_t reported_participants = 0;
    double entropy_nats = 0.0;
};

/*
{
  "責務": {
    "LeagueDiversityMetrics": "データセットプールの多様性指標と内訳を保持する"
  },
  "フィールド": {
    "total_samples": "全参加者のサンプル数の合計（1以上）",
    "participant_count": "入力記録の参加者数（サンプル0の参加者も含む）",
    "effective_participants": "有効参加者数。逆Simpson指数 1 / sum(share^2)",
    "entropy_nats": "参加者寄与率のShannonエントロピー（自然対数）",
    "normalized_entropy": "entropy_nats / ln(participant_count)。参加者1名のとき0",
    "max_share": "最大の寄与率",
    "max_share_participant_id": "最大寄与率の参加者ID。同率なら参加者ID順で先のもの",
    "max_share_threshold": "警告閾値",
    "max_share_warning": "max_shareが閾値を超えたときtrue",
    "participants": "参加者ID順の寄与一覧",
    "effective_families": "系統の有効数。系統情報が無ければ省略",
    "families": "系統名順の系統別内訳。系統情報が無ければ空",
    "outcomes": "対局結果の集計。1件も結果が無ければ省略"
  }
}
*/
struct LeagueDiversityMetrics {
    std::uint64_t total_samples = 0;
    std::uint32_t participant_count = 0;
    double effective_participants = 0.0;
    double entropy_nats = 0.0;
    double normalized_entropy = 0.0;
    double max_share = 0.0;
    std::string max_share_participant_id;
    double max_share_threshold = 0.5;
    bool max_share_warning = false;
    std::vector<ParticipantContribution> participants;
    std::optional<double> effective_families;
    std::vector<FamilyContribution> families;
    std::optional<LeagueOutcomeSummary> outcomes;
};

/*
{
  "責務": {
    "compute_league_diversity_metrics": "参加者の寄与記録からデータセットプールの多様性指標を純粋関数として計算する"
  },
  "処理": [
    "入力と条件を検証する",
    "参加者IDの昇順に寄与率を計算する",
    "有効参加者数、エントロピー、正規化エントロピーを計算する",
    "最大寄与率と警告判定を行う",
    "系統が指定されていれば系統別内訳を作る",
    "結果件数が1つでもあれば対局結果の集計を作る"
  ],
  "引数": {
    "records": "参加者ごとの寄与記録。空であってはならない",
    "options": "計算条件"
  },
  "戻り値": {
    "metrics": "計算済みの多様性指標"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "記録が空、参加者IDが空または重複、系統の指定が混在・空、総サンプル数が0、オーバーフロー、閾値が範囲外"
  }
}
*/
[[nodiscard]] LeagueDiversityMetrics compute_league_diversity_metrics(std::span<const LeagueContributionRecord> records,
                                                                      const LeagueDiversityOptions& options = {});

/*
{
  "責務": {
    "serialize_league_diversity_metrics": "多様性指標を決定的なJSON文書へ変換する"
  },
  "処理": [
    "キー順を固定して出力する",
    "小数は小数点以下6桁へ四捨五入する（半数は0から遠い方へ丸める）",
    "文字列はJSONの規則に従ってエスケープする"
  ],
  "引数": {
    "metrics": "出力する指標"
  },
  "戻り値": {
    "json": "schemaとversionを含むUTF-8のJSON文字列"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "小数値が有限でない、または出力範囲を超える"
  }
}
*/
[[nodiscard]] std::string serialize_league_diversity_metrics(const LeagueDiversityMetrics& metrics);

/*
{
  "責務": {
    "deserialize_league_diversity_metrics": "schemaとversionを検証してJSON文書から多様性指標を復元する"
  },
  "処理": [
    "JSONを厳密に構文解析する",
    "schemaがkadoka.league_diversity_metricsであることを確認する",
    "versionが対応版（1）であることを確認する",
    "各フィールドの型と存在を確認して値を復元する"
  ],
  "引数": {
    "json": "読み込む文書"
  },
  "戻り値": {
    "metrics": "復元した多様性指標"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "JSON構文エラー、schemaの不一致、未知のversion、必須フィールドの欠落や型違い"
  }
}
*/
[[nodiscard]] LeagueDiversityMetrics deserialize_league_diversity_metrics(std::string_view json);

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_LEAGUE_DIVERSITY_METRICS_HPP
