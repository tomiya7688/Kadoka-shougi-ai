#pragma once

#include "kadoka/best/manifest.hpp"
#include "kadoka/league/rating_store.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::best {

// 公式モデル昇格ゲートが出力する決定の文書形式名です。
inline constexpr std::string_view kChampionGateDecisionFormat = "kadoka.champion_gate_decision";

// 決定文書の版です。この版以外は読み込みを拒否します。
inline constexpr int kChampionGateDecisionVersion = 1;

// 決定履歴の文書形式名です。
inline constexpr std::string_view kChampionGateHistoryFormat = "kadoka.champion_gate_history";

// 決定履歴の版です。この版以外は読み込みを拒否します。
inline constexpr int kChampionGateHistoryVersion = 1;

/*
{
  "責務": {
    "GateDecisionKind": "昇格ゲートの最終決定を識別する"
  }
}
*/
enum class GateDecisionKind {
    promote,
    keep_champion,
    needs_more_games,
};

/*
{
  "責務": {
    "PromotionRule": "得点率とレーティング差のどちらを昇格条件にするかを表す"
  }
}
*/
enum class PromotionRule {
    score_rate,
    rating_margin,
    score_rate_and_rating_margin,
    score_rate_or_rating_margin,
};

/*
{
  "責務": {
    "MetricDirection": "安全指標の良い方向を表す"
  }
}
*/
enum class MetricDirection {
    higher_is_better,
    lower_is_better,
};

/*
{
  "責務": {
    "CriterionKind": "判定項目の種類を識別する"
  }
}
*/
enum class CriterionKind {
    champion_min_games,
    candidate_min_games,
    score_rate,
    rating_margin,
    safety_metric,
};

/*
{
  "責務": {
    "GateIssueCode": "入力検証で見つかった問題の種類を識別する"
  }
}
*/
enum class GateIssueCode {
    empty_identifier,
    invalid_identifier,
    non_finite_value,
    out_of_range,
    inconsistent_counts,
    duplicate_metric,
    same_model,
};

/*
{
  "責務": {
    "GateIssue": "入力検証の問題を機械可読な形で保持する"
  },
  "フィールド": {
    "code": "問題の種類 / field: 問題のある項目の経路 / message: 人間向けの説明"
  }
}
*/
struct GateIssue {
    GateIssueCode code = GateIssueCode::empty_identifier;
    std::string field;
    std::string message;
};

/*
{
  "責務": {
    "EvaluationSummary": "1モデルの評価結果の集計と任意の安全指標を保持する"
  },
  "フィールド": {
    "model": "モデルのID・version / games・wins・losses・draws: 対局数の内訳 / rating: Glicko rating / metrics: 安全指標名から値への対応（任意）"
  }
}
*/
struct EvaluationSummary {
    ArtifactReference model;
    std::uint64_t games = 0;
    std::uint64_t wins = 0;
    std::uint64_t losses = 0;
    std::uint64_t draws = 0;
    double rating = 1500.0;
    std::map<std::string, double> metrics;
};

/*
{
  "責務": {
    "MatchOutcome": "評価対象モデルの視点に直した1局の結果を保持する"
  },
  "フィールド": {
    "model_played_black": "評価対象が先手だったか / result: 先手視点の対局結果"
  }
}
*/
struct MatchOutcome {
    bool model_played_black = true;
    league::GameResult result = league::GameResult::draw;
};

/*
{
  "責務": {
    "SafetyMetricRule": "安全指標の良い方向と許容する悪化幅を保持する"
  },
  "フィールド": {
    "metric": "指標名 / direction: 良い方向 / max_regression: 許容する悪化幅（0以上）"
  }
}
*/
struct SafetyMetricRule {
    std::string metric;
    MetricDirection direction = MetricDirection::lower_is_better;
    double max_regression = 0.0;
};

/*
{
  "責務": {
    "GateThresholds": "昇格ゲートの数値的な下限・上限を保持する"
  },
  "フィールド": {
    "min_games_champion・min_games_candidate": "判定に必要な最少対局数（既定値は各100局。1以上でなければ検証で拒否） / min_score_rate: 候補の得点率の下限（0以上1以下、既定値は0.5） / min_rating_margin: 候補と公式の rating 差の下限（既定値は0） / safety_rules: 悪化を禁止する安全指標の一覧（既定値は空）",
    "既定値の根拠": "対局数100局は、得点率0.5の標本比率の標準誤差が約0.05となる規模です。得点率0.5は候補が公式と同等以上であることを求めます。rating 差0は公式を下回る候補を昇格させないことを意味します。"
  }
}
*/
struct GateThresholds {
    std::uint64_t min_games_champion = 100;  // 仮の値（Issue #50で仕様確認）
    std::uint64_t min_games_candidate = 100; // 仮の値（Issue #50で仕様確認）
    double min_score_rate = 0.5;
    double min_rating_margin = 0.0;
    std::vector<SafetyMetricRule> safety_rules;
};

/*
{
  "責務": {
    "GatePolicy": "昇格条件の組み合わせ方と安全指標欠落時の扱いを保持する"
  },
  "フィールド": {
    "rule": "得点率と rating 差の組み合わせ / require_safety_metrics: 安全指標の欠落を不合格にするか"
  }
}
*/
struct GatePolicy {
    PromotionRule rule = PromotionRule::score_rate_and_rating_margin;
    bool require_safety_metrics = true;
};

/*
{
  "責務": {
    "GateInput": "昇格ゲートへの入力一式を保持する"
  },
  "フィールド": {
    "champion": "公式モデルの評価 / candidate: 候補モデルの評価 / thresholds: 数値条件 / policy: 条件の組み合わせ"
  }
}
*/
struct GateInput {
    EvaluationSummary champion;
    EvaluationSummary candidate;
    GateThresholds thresholds;
    GatePolicy policy;
};

/*
{
  "責務": {
    "CriterionResult": "1つの判定項目の合否、実測値、閾値、理由を保持する"
  },
  "フィールド": {
    "name": "判定項目の名前 / kind: 項目の種類 / passed: 合否 / measured: 実測値（測れない時は空） / threshold: 閾値 / comparison: 比較記号 / reason: 合否の理由"
  }
}
*/
struct CriterionResult {
    std::string name;
    CriterionKind kind = CriterionKind::score_rate;
    bool passed = false;
    std::optional<double> measured;
    double threshold = 0.0;
    std::string comparison;
    std::string reason;
};

/*
{
  "責務": {
    "GateDecision": "昇格ゲートの決定と、その根拠となる入力・判定項目を保持する"
  },
  "フィールド": {
    "format・version": "文書の形式と版 / decision: 最終決定 / primary_passed: 昇格条件の合否 / safety_passed: 安全指標の合否 / games_sufficient: 対局数の充足 / champion・candidate: 入力評価 / thresholds・policy: 入力条件 / criteria: 判定項目の一覧"
  }
}
*/
struct GateDecision {
    std::string format = std::string(kChampionGateDecisionFormat);
    int version = kChampionGateDecisionVersion;
    GateDecisionKind decision = GateDecisionKind::keep_champion;
    bool primary_passed = false;
    bool safety_passed = false;
    bool games_sufficient = false;
    EvaluationSummary champion;
    EvaluationSummary candidate;
    GateThresholds thresholds;
    GatePolicy policy;
    std::vector<CriterionResult> criteria;
};

/*
{
  "責務": {
    "GateEvaluation": "入力検証の結果と、検証に通った場合の決定をまとめて返す"
  },
  "フィールド": {
    "issues": "検証で見つかった問題の一覧（空なら決定が有効） / decision: 検証に通った時の決定"
  }
}
*/
struct GateEvaluation {
    std::vector<GateIssue> issues;
    std::optional<GateDecision> decision;
};

/*
{
  "責務": {
    "ChampionGateHistory": "昇格ゲートの決定を追記専用の履歴として保持する"
  },
  "フィールド": {
    "entries_": "決定の履歴（追加順。sequenceは1始まりの添字）"
  }
}
*/
class ChampionGateHistory {
  public:
    /*
    {
      "責務": {
        "append": "決定を履歴の末尾へ追加する"
      },
      "引数": {
        "decision": "追加する決定"
      },
      "戻り値": [
        "追加した決定のsequence（1始まり）"
      ],
      "副作用": [
        "履歴に1件増える（拒否時は履歴を変更しない）"
      ],
      "エラー": {
        "std": ":invalid_argument: 入力検証に失敗する、または入力から再計算した決定と一致しない決定"
      }
    }
    */
    std::uint64_t append(GateDecision decision);

    /*
    {
      "責務": {
        "entries": "追加順の決定履歴を参照する"
      },
      "戻り値": [
        "追記専用の決定一覧"
      ]
    }
    */
    [[nodiscard]] const std::vector<GateDecision>& entries() const noexcept;

    /*
    {
      "責務": {
        "latest": "最新の決定を参照する"
      },
      "戻り値": [
        "最新の決定、履歴が空ならnullptr"
      ]
    }
    */
    [[nodiscard]] const GateDecision* latest() const noexcept;

  private:
    std::vector<GateDecision> entries_;
};

/*
{
  "責務": {
    "decision_kind_name": "決定種別を文書用の文字列へ変換する"
  },
  "引数": {
    "kind": "変換する決定種別"
  },
  "戻り値": [
    "promote / keep_champion / needs_more_games"
  ],
  "処理": [
    "1: 各enum値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view decision_kind_name(GateDecisionKind kind) noexcept;

/*
{
  "責務": {
    "promotion_rule_name": "昇格ルールを文書用の文字列へ変換する"
  },
  "引数": {
    "rule": "変換する昇格ルール"
  },
  "戻り値": [
    "ルール名"
  ],
  "処理": [
    "1: 各enum値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view promotion_rule_name(PromotionRule rule) noexcept;

/*
{
  "責務": {
    "metric_direction_name": "指標の良い方向を文書用の文字列へ変換する"
  },
  "引数": {
    "direction": "変換する方向"
  },
  "戻り値": [
    "higher_is_better または lower_is_better"
  ],
  "処理": [
    "1: 各enum値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view metric_direction_name(MetricDirection direction) noexcept;

/*
{
  "責務": {
    "criterion_kind_name": "判定項目の種類を文書用の文字列へ変換する"
  },
  "引数": {
    "kind": "変換する種類"
  },
  "戻り値": [
    "種類名"
  ],
  "処理": [
    "1: 各enum値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view criterion_kind_name(CriterionKind kind) noexcept;

/*
{
  "責務": {
    "score_rate": "評価の得点率（勝ち1、引き分け0.5、負け0）を計算する"
  },
  "引数": {
    "summary": "集計済みの評価結果"
  },
  "戻り値": [
    "(wins + 0.5 * draws) / games。対局数が0なら0.0"
  ],
  "処理": [
    "1: 勝ちと引き分けの半分を合計する",
    "2: 対局数で割る"
  ]
}
*/
[[nodiscard]] double score_rate(const EvaluationSummary& summary);

/*
{
  "責務": {
    "tally_match_results": "評価対象視点の対局結果を勝敗・引き分けの集計へ変換する"
  },
  "引数": {
    "model": "評価対象モデル",
    "outcomes": "対局結果の一覧",
    "rating": "評価時点のrating",
    "metrics": "安全指標の値（任意）"
  },
  "戻り値": [
    "対局数と内訳を集計したEvaluationSummary"
  ],
  "処理": [
    "1: 先手・後手の視点を評価対象の勝敗へ変換する",
    "2: 勝ち・負け・引き分けを数える"
  ]
}
*/
[[nodiscard]] EvaluationSummary tally_match_results(const ArtifactReference& model,
                                                    const std::vector<MatchOutcome>& outcomes, double rating,
                                                    const std::map<std::string, double>& metrics = {});

/*
{
  "責務": {
    "validate_gate_input": "昇格ゲートの入力を検査し、問題を構造化して返す"
  },
  "引数": {
    "input": "検査する入力"
  },
  "戻り値": [
    "問題の一覧。空なら入力は有効"
  ],
  "処理": [
    "1: 識別子の空・制御文字を検査する",
    "2: 数値の有限性と範囲を検査する（対局数の下限は1以上）",
    "3: 対局数の内訳の整合を検査する",
    "4: 同一モデルの比較と安全指標の重複を検査する"
  ]
}
*/
[[nodiscard]] std::vector<GateIssue> validate_gate_input(const GateInput& input);

/*
{
  "責務": {
    "evaluate_champion_gate": "候補を公式モデルと比較し、昇格・据え置き・追加対局を決定する"
  },
  "引数": {
    "input": "公式と候補の評価、閾値、方針"
  },
  "戻り値": [
    "入力検証の問題、または問題がない時の決定"
  ],
  "処理": [
    "1: 入力を検証し問題があれば返す",
    "2: 対局数の充足を判定する",
    "3: 得点率と rating 差を判定する",
    "4: 安全指標の悪化を判定する",
    "5: 対局数不足なら追加対局、昇格条件と安全指標が揃えば昇格、それ以外は据え置き"
  ],
  "補足": [
    "同じ入力には常に同じ決定を返す。浮動小数点は比較演算だけに使う"
  ]
}
*/
[[nodiscard]] GateEvaluation evaluate_champion_gate(const GateInput& input);

/*
{
  "責務": {
    "serialize_champion_gate_decision": "決定をkadoka.champion_gate_decision v1のJSONへ変換する"
  },
  "引数": {
    "decision": "保存する決定"
  },
  "戻り値": [
    "固定順のJSON文書"
  ],
  "エラー": {
    "std": ":invalid_argument: 入力検証に失敗する決定、または非有限値を含む決定"
  }
}
*/
[[nodiscard]] std::string serialize_champion_gate_decision(const GateDecision& decision);

/*
{
  "責務": {
    "deserialize_champion_gate_decision": "JSONから決定を復元し、形式・版・内容を検証する"
  },
  "引数": {
    "json": "読み込むJSON文書"
  },
  "戻り値": [
    "復元した決定"
  ],
  "エラー": {
    "std": ":runtime_error: JSON構文・形式名・未対応の版・未知の値・型の不一致・内容の不正"
  }
}
*/
[[nodiscard]] GateDecision deserialize_champion_gate_decision(std::string_view json);

/*
{
  "責務": {
    "serialize_champion_gate_history": "決定履歴をkadoka.champion_gate_history v1のJSONへ変換する"
  },
  "引数": {
    "history": "保存する履歴"
  },
  "戻り値": [
    "entriesに決定を追加順で並べたJSON文書"
  ],
  "エラー": {
    "std": ":invalid_argument: 履歴内の決定が保存できない場合"
  }
}
*/
[[nodiscard]] std::string serialize_champion_gate_history(const ChampionGateHistory& history);

/*
{
  "責務": {
    "deserialize_champion_gate_history": "履歴JSONを復元し、各決定を個別に検証する"
  },
  "引数": {
    "json": "読み込む履歴JSON"
  },
  "戻り値": [
    "復元した履歴"
  ],
  "エラー": {
    "std": ":runtime_error: 形式名・版・各決定の検証に失敗した場合"
  }
}
*/
[[nodiscard]] ChampionGateHistory deserialize_champion_gate_history(std::string_view json);

/*
{
  "責務": {
    "save_champion_gate_history": "決定履歴をkadoka.champion_gate_history v1のファイルとして保存する（Issue #50）"
  },
  "引数": {
    "history": "保存する履歴",
    "path": "保存先のファイルパス。同じフォルダに一時ファイルを作り、完成後に置き換える"
  },
  "処理": [
    "1: serialize_champion_gate_history で文書を作る（失敗時はファイルに触れない）",
    "2: detail::replace_file_durably で一時ファイルへ書き込み、fsync する",
    "3: 一時ファイルを保存先へ置き換える"
  ],
  "副作用": [
    "保存先のファイルを新しい内容で置き換える",
    "失敗時は一時ファイルを削除し、既存の保存先は変更しない"
  ],
  "エラー": {
    "std": ":invalid_argument: 履歴内の決定が保存できない場合（serialize_champion_gate_history と同じ）",
    "std::runtime_error": "一時ファイルの作成・書き込み・置き換えに失敗した場合",
    "補足": "置き換え後のフォルダの fsync は可能な環境だけで行います（Issue #50）"
  }
}
*/
void save_champion_gate_history(const ChampionGateHistory& history, const std::filesystem::path& path);

/*
{
  "責務": {
    "load_champion_gate_history": "保存済みの履歴ファイルを読み込み、deserialize_champion_gate_history で検証して復元する（Issue #50）"
  },
  "引数": {
    "path": "読み込むファイルのパス"
  },
  "戻り値": [
    "復元した履歴"
  ],
  "処理": [
    "1: ファイルをバイト列として読み込む",
    "2: deserialize_champion_gate_history で形式・版・各決定を検証する"
  ],
  "エラー": {
    "std::runtime_error": "ファイルを開けない、読み込みに失敗した、または文書の検証に失敗した場合",
    "補足": "ファイルが無い時は例外になります。空の履歴から始めるかは呼び出し側が std::filesystem::exists で決めます"
  }
}
*/
[[nodiscard]] ChampionGateHistory load_champion_gate_history(const std::filesystem::path& path);

namespace detail {

/*
{
  "責務": {
    "replace_file_durably": "内容を同じフォルダの一時ファイルへ書いて永続化し、保存先を置き換える（Issue #50）"
  },
  "引数": {
    "path": "保存先のファイルパス",
    "content": "書き込むバイト列"
  },
  "処理": [
    "1: path に .tmp を付けた一時ファイルへ全バイトを書き込む",
    "2: POSIX は fsync、Windows は _commit で内容を確定する",
    "3: 一時ファイルを保存先へ rename する",
    "4: POSIX は親フォルダも fsync する（置き換え済みのため失敗は例外にしない）"
  ],
  "副作用": ["失敗時は一時ファイルを削除し、既存の保存先は変更しない"],
  "エラー": {
    "std::runtime_error": "一時ファイルの作成・書き込み・永続化・置き換えの失敗"
  }
}
*/
void replace_file_durably(const std::filesystem::path& path, std::string_view content);

} // namespace detail

} // namespace kadoka::best
