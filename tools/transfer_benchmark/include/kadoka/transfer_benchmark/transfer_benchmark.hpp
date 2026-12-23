#pragma once

/* {
  "責務": {
    "TransferBenchmark": "ゲーム横断の手法移植評価の型（実験manifest・試行記録・ゲーム別集計・レビュー下書き）と、Adapter の口（インターフェース）、純粋な検証・集計・初期マトリクスの計画を提供する（#214）"
  },
  "依存": [
    "標準ライブラリのみ"
  ],
  "補足": [
    "ゲーム固有の Adapter は本モジュールに含めない。実装は各ゲームの Adapter が揃った後に TransferAdapter を実装する",
    "rating・score はゲーム間で直接比較しない。集計は必ずゲーム単位で行う"
  ]
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::transfer_benchmark {

/* {
  "責務": {
    "TechniqueFamily": "評価対象の手法の系統を表す（#214 の初期マトリクスの行）"
  },
  "値": {
    "AlphaBeta": "Alpha-Beta 探索",
    "Mcts": "モンテカルロ木探索",
    "TdValue": "TD学習による価値関数",
    "UncertaintyRouting": "不確実性に基づく振り分け",
    "BeamValue": "ビーム探索と価値関数",
    "OpponentModeling": "対戦相手のモデル化"
  }
} */
enum class TechniqueFamily {
    AlphaBeta,
    Mcts,
    TdValue,
    UncertaintyRouting,
    BeamValue,
    OpponentModeling,
};

/* {
  "責務": {
    "Arm": "比較の腕を表す。baseline は手法なし、technique_added は手法ありで、計算予算は両方で同じにする"
  },
  "値": {
    "Baseline": "手法を加えない基準",
    "TechniqueAdded": "移植する手法を加えた側"
  }
} */
enum class Arm {
    Baseline,
    TechniqueAdded,
};

/* {
  "責務": {
    "TrialOutcome": "1試行の結果の種類。失敗した試行も記録として残し、除外しない"
  },
  "値": {
    "Completed": "得点が得られた試行",
    "Failed": "Adapter の失敗・時間切れ・予算超過などで得点が得られなかった試行"
  }
} */
enum class TrialOutcome {
    Completed,
    Failed,
};

/* {
  "責務": {
    "ComputeBudget": "1試行に許す計算資源の上限を表す"
  },
  "フィールド": {
    "unit": "資源の単位（例: nodes, playouts, ms）。空文字は不可",
    "amount": "上限値。0は不可"
  }
} */
struct ComputeBudget {
    std::string unit;
    std::uint64_t amount = 0;
};

/* {
  "責務": {
    "ExperimentManifest": "1つのゲーム・1つの手法の移植実験の条件を固定する。再現に必要な seed・config・version・予算を含む"
  },
  "フィールド": {
    "experiment_id": "実験の識別子。空文字は不可",
    "game_id": "対象ゲーム（例: shougi, chess, othello, mahjong, tetris）。空文字は不可",
    "technique": "評価する手法の系統",
    "config_id": "設定の識別子。空文字は不可",
    "config_version": "設定の版。空文字は不可",
    "budget": "両方の腕に同じ値で適用する計算予算",
    "seeds": "使う seed の一覧。空は不可、重複は不可",
    "score_unit": "ゲーム固有の得点の単位。空文字は不可。ゲーム間で直接比べないための表示に使う"
  }
} */
struct ExperimentManifest {
    std::string experiment_id;
    std::string game_id;
    TechniqueFamily technique = TechniqueFamily::AlphaBeta;
    std::string config_id;
    std::string config_version;
    ComputeBudget budget;
    std::vector<std::uint64_t> seeds;
    std::string score_unit;
};

/* {
  "責務": {
    "TrialRecord": "1試行（seed と腕の組）の結果を表す。結果 schema の1行に対応する"
  },
  "フィールド": {
    "experiment_id": "対応する実験の識別子",
    "game_id": "対象ゲーム",
    "seed": "使った seed",
    "arm": "baseline か technique_added か",
    "outcome": "Completed か Failed か",
    "score": "Completed のときの得点（有限値）。Failed のときは無視する",
    "compute_used": "使った計算資源の量（予算単位）",
    "failure_reason": "Failed のときの理由。Completed のときは空文字"
  }
} */
struct TrialRecord {
    std::string experiment_id;
    std::string game_id;
    std::uint64_t seed = 0;
    Arm arm = Arm::Baseline;
    TrialOutcome outcome = TrialOutcome::Completed;
    double score = 0.0;
    std::uint64_t compute_used = 0;
    std::string failure_reason;
};

/* {
  "責務": {
    "PairedDifference": "同じ seed の baseline と technique_added の得点差を表す"
  },
  "フィールド": {
    "seed": "対応する seed",
    "compared": "両方の腕が Completed で差を計算できたか",
    "difference": "technique_added から baseline を引いた差（compared が真のときのみ有効）",
    "failed": "どちらかの腕が Failed か"
  }
} */
struct PairedDifference {
    std::uint64_t seed = 0;
    bool compared = false;
    double difference = 0.0;
    bool failed = false;
};

/* {
  "責務": {
    "GameSummary": "1ゲーム・1手法の集計結果を表す。ゲーム間で直接比べる値ではない"
  },
  "フィールド": {
    "game_id": "対象ゲーム",
    "technique": "評価した手法",
    "score_unit": "得点の単位",
    "budget": "両腕に適用した計算予算",
    "pairs_total": "manifest の seed 数",
    "pairs_compared": "両腕が Completed で比較できた seed 数",
    "failed_pairs": "どちらかの腕が Failed だった seed 数（除外せず数える）",
    "failure_rate": "failed_pairs / pairs_total",
    "mean_difference": "比較できた差の平均。比較数が0なら空",
    "standard_error": "差の標準誤差（標本標準偏差 / √n）。比較数が2未満なら空",
    "win_rate": "差が正になった割合。比較数が0なら空"
  }
} */
struct GameSummary {
    std::string game_id;
    TechniqueFamily technique = TechniqueFamily::AlphaBeta;
    std::string score_unit;
    ComputeBudget budget;
    std::size_t pairs_total = 0;
    std::size_t pairs_compared = 0;
    std::size_t failed_pairs = 0;
    double failure_rate = 0.0;
    std::optional<double> mean_difference;
    std::optional<double> standard_error;
    std::optional<double> win_rate;
};

/* {
  "責務": {
    "DecisionPolicy": "ゲーム単位の判断（採用・不採用・保留）の閾値を表す。閾値はレビューで変えられる"
  },
  "フィールド": {
    "min_pairs": "判断に必要な比較済み seed 数の下限",
    "max_failure_rate": "判断を許す失敗率の上限（0以上1以下）",
    "z_threshold": "平均差が標準誤差の何倍以上なら有意とみなすか（0より大きい有限値）"
  }
} */
struct DecisionPolicy {
    std::size_t min_pairs = 30;    /* 仮の値（#214） */
    double max_failure_rate = 0.2; /* 仮の値（#214） */
    double z_threshold = 2.0;      /* 仮の値（#214） */
};

/* {
  "責務": {
    "Decision": "ゲーム単位の判断の下書き。人がレビューで最終決定する"
  },
  "値": {
    "Adopt": "このゲームで効果が有意に正",
    "Reject": "このゲームで効果が有意に負",
    "Hold": "判断材料が不足、または有意でない"
  }
} */
enum class Decision {
    Adopt,
    Reject,
    Hold,
};

/* {
  "責務": {
    "ReviewRecordDraft": "#77 の横展開 Review 記録への下書き。適用可能性・制約・ライセンスは人が埋める"
  },
  "フィールド": {
    "technique": "評価した手法",
    "game_id": "対象ゲーム",
    "expected_benefit": "測定された効果の要約文（数値を含む）",
    "cost": "計算予算と失敗率の要約文",
    "decision": "下書きの判断",
    "decision_reason": "判断の根拠の要約文",
    "pending_fields": "人が埋めるまで空にできない項目名の一覧"
  }
} */
struct ReviewRecordDraft {
    std::string technique;
    std::string game_id;
    std::string expected_benefit;
    std::string cost;
    Decision decision = Decision::Hold;
    std::string decision_reason;
    std::vector<std::string> pending_fields;
};

/* {
  "責務": {
    "MatrixCell": "初期マトリクスの1セル（手法と対象ゲームの組）を表す"
  },
  "フィールド": {
    "technique": "手法の系統",
    "game_id": "対象ゲーム",
    "blocked_by": "実行を待つ前提（Adapter が無いゲームの game_id）。実行可能なら空文字"
  }
} */
struct MatrixCell {
    TechniqueFamily technique = TechniqueFamily::AlphaBeta;
    std::string game_id;
    std::string blocked_by;
};

/* {
  "責務": {
    "MatrixPlan": "利用可能なゲームに基づき、初期マトリクスを実行可能なセルと待ちのセルに分けた計画を表す"
  },
  "フィールド": {
    "runnable": "Adapter が揃っていて実行できるセル",
    "blocked": "前提の Adapter が無く、待つ必要があるセル"
  }
} */
struct MatrixPlan {
    std::vector<MatrixCell> runnable;
    std::vector<MatrixCell> blocked;
};

/* {
  "責務": {
    "TransferAdapter": "ゲームごとの Adapter が実装する口。1試行を実行し、TrialRecord を返す。本モジュールは実装を持たない"
  },
  "関数": {
    "game_id": "対象ゲームの識別子を返す",
    "run_trial": "manifest・seed・腕を受け取り、1試行の結果を返す。失敗は例外ではなく Failed の TrialRecord として返す"
  }
} */
class TransferAdapter {
  public:
    virtual ~TransferAdapter() = default;
    virtual std::string game_id() const = 0;
    virtual TrialRecord run_trial(const ExperimentManifest& manifest, std::uint64_t seed, Arm arm) = 0;
};

/* {
  "責務": {
    "to_string": "手法の系統を結果 schema に書く名前へ変換する",
    "引数": { "technique": "手法の系統" },
    "戻り値": "英小文字の名前（例: alpha_beta）"
  }
} */
std::string to_string(TechniqueFamily technique);

/* {
  "責務": {
    "to_string": "腕を結果 schema に書く名前へ変換する",
    "引数": { "arm": "腕" },
    "戻り値": "baseline または technique_added"
  }
} */
std::string to_string(Arm arm);

/* {
  "責務": {
    "initial_matrix": "#214 の初期マトリクス（手法 × 対象ゲーム）を返す",
    "処理": [ "Alpha-Beta: Shougi, Chess, Othello", "MCTS: Shougi, Othello, Chess, Mahjong", "TD/Value と Uncertainty routing: 全5ゲームの候補", "Beam+Value: Tetris", "Opponent modeling: Mahjong" ],
    "戻り値": "初期マトリクスのセルの一覧（blocked_by は空）"
  }
} */
std::vector<MatrixCell> initial_matrix();

/* {
  "責務": {
    "plan_matrix": "セルを、利用可能なゲームの Adapter で実行できるかで分ける。Adapter が無いゲームのセルは待ちとして残す",
    "引数": {
      "cells": "計画するセルの一覧",
      "available_games": "Adapter が揃っている game_id の一覧"
    },
    "戻り値": "実行可能なセルと待ちのセル",
    "補足": "Issue 番号の言及だけでは依存とみなさない。前提の有無は available_games で判断する"
  }
} */
MatrixPlan plan_matrix(const std::vector<MatrixCell>& cells, const std::vector<std::string>& available_games);

/* {
  "責務": {
    "validate_manifest": "実験 manifest の必須項目と値の範囲を検査する",
    "引数": { "manifest": "検査する manifest" },
    "戻り値": "なし",
    "エラー": [ "必須文字列が空、予算が0、seed が空か重複のとき std::invalid_argument を送出する" ]
  }
} */
void validate_manifest(const ExperimentManifest& manifest);

/* {
  "責務": {
    "validate_trial": "試行記録が manifest と整合するかを検査する",
    "引数": {
      "manifest": "対応する manifest",
      "record": "検査する試行記録"
    },
    "戻り値": "なし",
    "エラー": [
      "experiment_id・game_id が一致しないとき、seed が manifest に無いとき",
      "Completed で score が有限値でないとき、Failed で failure_reason が空のとき",
      "compute_used が予算の amount を超えるとき std::invalid_argument を送出する"
    ]
  }
} */
void validate_trial(const ExperimentManifest& manifest, const TrialRecord& record);

/* {
  "責務": {
    "paired_differences": "seed ごとに baseline と technique_added の得点差を作る。欠損は失敗として記録されている前提で、欠損があれば例外にする",
    "引数": {
      "manifest": "対応する manifest（検査済みであること）",
      "records": "全試行の記録"
    },
    "戻り値": "manifest の seed 順の PairedDifference の一覧",
    "エラー": [ "試行の検査に失敗したとき、同じ seed と腕の重複があるとき、腕の記録が欠けるときは std::invalid_argument を送出する" ]
  }
} */
std::vector<PairedDifference> paired_differences(const ExperimentManifest& manifest,
                                                 const std::vector<TrialRecord>& records);

/* {
  "責務": {
    "summarize": "1ゲーム・1手法の集計（失敗数、平均差、標準誤差、勝率）を作る",
    "引数": {
      "manifest": "対応する manifest",
      "records": "全試行の記録"
    },
    "戻り値": "ゲーム単位の集計",
    "補足": "失敗した seed は除外せず failed_pairs として数える。ゲーム間の平均は作らない"
  }
} */
GameSummary summarize(const ExperimentManifest& manifest, const std::vector<TrialRecord>& records);

/* {
  "責務": {
    "suggest_decision": "集計と閾値から判断の下書きを決める。失敗率が高い・比較数が少ないときは保留にする",
    "引数": {
      "summary": "ゲーム単位の集計",
      "policy": "判断の閾値"
    },
    "戻り値": "下書きの判断",
    "補足": "閾値の既定値は仮の値（#214）"
  }
} */
Decision suggest_decision(const GameSummary& summary, const DecisionPolicy& policy);

/* {
  "責務": {
    "make_review_draft": "集計から #77 の Review 記録の下書きを作る。適用可能性・制約・ライセンスは pending_fields に残す",
    "引数": {
      "summary": "ゲーム単位の集計",
      "policy": "判断の閾値"
    },
    "戻り値": "Review 記録の下書き"
  }
} */
ReviewRecordDraft make_review_draft(const GameSummary& summary, const DecisionPolicy& policy);

} // namespace kadoka::transfer_benchmark
