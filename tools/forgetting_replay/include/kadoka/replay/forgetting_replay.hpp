#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::replay {

/* {
  "責務": {"AuditRecord": "過去sampleを1回監査した結果を保持する"},
  "フィールド": {
    "audit_epoch": "監査した学習epoch。同じsampleの履歴内で一意で、古い順に並べる",
    "source_id": "元データの出所（dataset・revisionなど）。空は不可",
    "loss": "監査時の損失。0以上の有限値",
    "value_error": "value出力の誤差。0以上の有限値",
    "policy_loss": "policy出力の損失。0以上の有限値",
    "confidence": "監査時の信頼度。有限な0から1",
    "margin": "教師手と次善手の評価差。有限値で、correct_margin以上なら正解とみなす"
  }
} */
struct AuditRecord {
    std::uint64_t audit_epoch = 0;
    std::string source_id;
    double loss = 0.0;
    double value_error = 0.0;
    double policy_loss = 0.0;
    double confidence = 0.0;
    double margin = 0.0;
};

/* {
  "責務": {"SampleAuditHistory": "1つのsampleの監査履歴をまとめる"},
  "フィールド": {
    "sample_id": "sampleの識別子。空は不可で、入力全体で重複させない",
    "records": "監査結果の一覧。順序は問わず、計算時にaudit_epochの昇順へ並べる"
  }
} */
struct SampleAuditHistory {
    std::string sample_id;
    std::vector<AuditRecord> records;
};

/* {
  "責務": {"ForgettingReplayPolicy": "正解の判定と、悪化とみなす下限を設定する"},
  "フィールド": {
    "correct_margin": "正解とみなすmarginの下限。既定0は教師手が次善手以上であることを意味する",
    "min_regression": "過去最良からの低下量がこの値を超えた正解sampleを悪化とみなす。0以上の有限値"
  }
} */
struct ForgettingReplayPolicy {
    double correct_margin = 0.0;
    double min_regression = 0.0;
};

/* {
  "責務": {"ForgettingState": "sampleの忘却状態を分類する"},
  "フィールド": {
    "never_correct": "一度も正解していない。単純なhard exampleであり、replayの対象外",
    "stable": "正解のまま、過去最良からの低下が下限以内",
    "regressed": "現在は正解だが、過去最良から下限を超えて低下した",
    "forgotten": "以前は正解していたが、現在は不正解。最優先のreplay対象"
  }
} */
enum class ForgettingState : std::uint8_t { never_correct, stable, regressed, forgotten };

/* {
  "責務": {"SampleForgettingMetrics": "1つのsampleの忘却指標と分類を保持する"},
  "フィールド": {
    "sample_id": "対象sampleの識別子",
    "audit_count": "監査回数",
    "forgetting_event_count": "連続する監査で正解から不正解へ変わった回数",
    "historical_best_margin": "現在の監査より前の監査での最大margin。監査が1回以下なら現在値と同じ",
    "current_margin": "最新の監査のmargin。監査が無い場合は0",
    "current_regression": "historical_best_marginから現在marginを引いた値を0未満にしない下限",
    "source_diversity": "監査に現れた異なるsource_idの数",
    "state": "ForgettingState による分類",
    "replay_eligible": "forgottenまたはregressedならtrue"
  }
} */
struct SampleForgettingMetrics {
    std::string sample_id;
    std::size_t audit_count = 0;
    std::size_t forgetting_event_count = 0;
    double historical_best_margin = 0.0;
    double current_margin = 0.0;
    double current_regression = 0.0;
    std::size_t source_diversity = 0;
    ForgettingState state = ForgettingState::never_correct;
    bool replay_eligible = false;
};

/* {
  "責務": {"ForgettingReplayRequest": "選択する最大件数を名前付きで指定する"},
  "フィールド": {
    "count": "返す最大件数。対象が足りなければ対象の全件を返す"
  }
} */
struct ForgettingReplayRequest {
    std::size_t count = 0;
};

/* {
  "責務": {"ForgettingReplayChoice": "選ばれたsampleを入力の位置と指標に結び付ける"},
  "フィールド": {
    "history_index": "入力spanの位置",
    "metrics": "選択時点の指標と分類"
  }
} */
struct ForgettingReplayChoice {
    std::size_t history_index = 0;
    SampleForgettingMetrics metrics;
};

/* {
  "責務": {"compute_forgetting_metrics": "1つのsampleの監査履歴から忘却指標と分類を算出する"},
  "処理": [
    "1: policyを検証する",
    "2: 監査を検証し、audit_epochの昇順へ並べる",
    "3: 正解判定から連続する正解→不正解の遷移数を数える",
    "4: 直前までの最大marginと最新marginから低下量を求める",
    "5: 正解の有無と低下量からForgettingStateを決める"
  ],
  "引数": {
    "history": "1つのsampleの監査履歴",
    "policy": "正解判定と悪化の下限"
  },
  "戻り値": {"metrics": "忘却指標と分類"},
  "エラー": {
    "invalid_argument": "sample_idが空、source_idが空、数値が非有限または範囲外、audit_epochが重複する場合"
  },
  "副作用": {"入力": "変更しない"}
} */
[[nodiscard]] SampleForgettingMetrics compute_forgetting_metrics(const SampleAuditHistory& history,
                                                                 const ForgettingReplayPolicy& policy = {});

/* {
  "責務": {"select_forgetting_replay": "忘れかけたsampleを優先して再学習の対象を選ぶ"},
  "処理": [
    "1: policyとsample_idの重複を検証する",
    "2: 各sampleの指標を算出する",
    "3: replay_eligibleのsampleだけを残す",
    "4: forgotten、低下量、遷移数、source多様性、sample_idの順に並べる",
    "5: 先頭からcount件を返す"
  ],
  "引数": {
    "histories": "監査履歴の一覧。並べ替えても結果は同じ",
    "request": "返す最大件数",
    "policy": "正解判定と悪化の下限"
  },
  "戻り値": {"choices": "優先順の選択結果。対象が無ければ空"},
  "エラー": {
    "invalid_argument": "sample_idの重複、または監査の検証に失敗した場合"
  },
  "副作用": {"入力": "変更しない"},
  "補足": [
    "単純なhard exampleは never_correct として除外し、replayの対象にしない",
    "source多様性は指標と同順位の決め手に使う。source単位の割当quotaは未実装（依存: 複数sourceの監査データ）"
  ]
} */
[[nodiscard]] std::vector<ForgettingReplayChoice>
select_forgetting_replay(std::span<const SampleAuditHistory> histories, const ForgettingReplayRequest& request,
                         const ForgettingReplayPolicy& policy = {});

/* {
  "責務": {"AuditSchedule": "過去sampleを監査するepochの開始位置と間隔を保持する"},
  "フィールド": {
    "first_epoch": "最初に監査するepoch。既定0（#271）",
    "interval_epochs": "監査の間隔（epoch数）。1以上。既定5は監査の計算量と忘却の検出遅れを両立する仮の値（#271）"
  }
} */
struct AuditSchedule {
    std::uint64_t first_epoch = 0;
    std::uint64_t interval_epochs = 5;
};

/* {
  "責務": {"is_audit_epoch": "指定epochが監査の対象かを判定する"},
  "処理": [
    "1: interval_epochsが1以上かを確かめる",
    "2: epochがfirst_epoch以上で、first_epochからの差がinterval_epochsの倍数かを判定する"
  ],
  "引数": {
    "epoch": "判定する学習epoch",
    "schedule": "監査の開始位置と間隔"
  },
  "戻り値": {"is_audit": "監査するepochならtrue"},
  "エラー": {
    "invalid_argument": "interval_epochsが0の場合"
  },
  "副作用": {"入力": "変更しない"},
  "補足": ["監査の実行や結果の保存は学習ループ側の依存で、本関数は判定のみを行う"]
} */
[[nodiscard]] bool is_audit_epoch(std::uint64_t epoch, const AuditSchedule& schedule = {});

/* 優先replayの既定投入比率。バッチに占める忘れかけた局面の割合（#271 仮の値。学習結果による調整は未実施）。 */
inline constexpr double kDefaultReplayRatio = 0.1;

/* {
  "責務": {"compute_replay_quota": "1バッチのうち忘れかけた局面に割り当てる件数を求める"},
  "処理": [
    "1: ratioが有限で0以上1以下かを確かめる",
    "2: batch_sizeにratioを掛けた値を切り捨て、batch_sizeを超えないようにする"
  ],
  "引数": {
    "batch_size": "1バッチの件数",
    "ratio": "忘れかけた局面の割合。0以上1以下。既定は kDefaultReplayRatio（#271）"
  },
  "戻り値": {"quota": "割り当て件数。0以上batch_size以下"},
  "エラー": {
    "invalid_argument": "ratioが非有限、または0未満か1を超える場合"
  },
  "副作用": {"入力": "変更しない"},
  "補足": [
    "切り捨てを選ぶ理由: 切り上げると小さいバッチで忘れかけた局面が大半を占めるため（退けた案）",
    "件数の固定値を選ばない理由: バッチ幅が変わると比率が崩れるため（退けた案）"
  ]
} */
[[nodiscard]] std::size_t compute_replay_quota(std::size_t batch_size, double ratio = kDefaultReplayRatio);

} /* namespace kadoka::replay */
