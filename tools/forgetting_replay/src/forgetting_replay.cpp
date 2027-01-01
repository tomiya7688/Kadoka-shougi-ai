#include "kadoka/replay/forgetting_replay.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>

namespace kadoka::replay {
namespace {

/* {
  "責務": {"require_finite": "数値が有限であることを検証する"},
  "処理": ["1: 有限性を確かめ、違反ならinvalid_argumentを送出する"],
  "引数": {
    "value": "検査する値",
    "name": "エラーに含める項目名"
  },
  "戻り値": {},
  "エラー": {"invalid_argument": "値が無限大またはNaNの場合"}
} */
void require_finite(const double value, const std::string_view name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " must be finite");
}

/* {
  "責務": {"require_non_negative": "有限で0以上の数値であることを検証する"},
  "処理": ["1: 有限性と符号を確かめ、違反ならinvalid_argumentを送出する"],
  "引数": {
    "value": "検査する値",
    "name": "エラーに含める項目名"
  },
  "戻り値": {},
  "エラー": {"invalid_argument": "値が有限でない、または負の場合"}
} */
void require_non_negative(const double value, const std::string_view name) {
    require_finite(value, name);
    if (value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be non-negative");
}

/* {
  "責務": {"validate_policy": "正解判定と悪化の下限が有効な値かを検証する"},
  "処理": ["1: correct_marginの有限性を確かめる", "2: min_regressionが有限で0以上かを確かめる"],
  "引数": {"policy": "検証する設定"},
  "戻り値": {},
  "エラー": {"invalid_argument": "どちらかの値が無効な場合"}
} */
void validate_policy(const ForgettingReplayPolicy& policy) {
    require_finite(policy.correct_margin, "correct_margin");
    require_non_negative(policy.min_regression, "min_regression");
}

/* {
  "責務": {"validate_record": "監査1件の値が仕様の範囲内かを検証する"},
  "処理": [
    "1: source_idが空でないかを確かめる",
    "2: loss・value_error・policy_lossが有限で0以上かを確かめる",
    "3: confidenceが有限な0から1かを確かめる",
    "4: marginが有限かを確かめる"
  ],
  "引数": {"record": "検証する監査結果"},
  "戻り値": {},
  "エラー": {"invalid_argument": "いずれかの値が仕様外の場合"}
} */
void validate_record(const AuditRecord& record) {
    if (record.source_id.empty())
        throw std::invalid_argument("audit record requires source_id");
    require_non_negative(record.loss, "loss");
    require_non_negative(record.value_error, "value_error");
    require_non_negative(record.policy_loss, "policy_loss");
    require_finite(record.confidence, "confidence");
    if (record.confidence < 0.0 || record.confidence > 1.0)
        throw std::invalid_argument("confidence must be within [0, 1]");
    require_finite(record.margin, "margin");
}

/* {
  "責務": {"ordered_records": "sampleの監査を検証し、audit_epochの昇順に並べた写しを返す"},
  "処理": [
    "1: sample_idが空でないかを確かめる",
    "2: 各監査結果を検証する",
    "3: audit_epochの昇順へ並べる",
    "4: 隣り合う監査でepochが重複していないかを確かめる"
  ],
  "引数": {"history": "検証する監査履歴"},
  "戻り値": {"records": "audit_epochの昇順に並んだ監査結果の写し"},
  "エラー": {"invalid_argument": "sample_idが空、監査が不正、またはepochが重複する場合"}
} */
std::vector<AuditRecord> ordered_records(const SampleAuditHistory& history) {
    if (history.sample_id.empty())
        throw std::invalid_argument("sample history requires sample_id");
    for (const auto& record : history.records)
        validate_record(record);
    auto records = history.records;
    /* 入力の並びに依存せず、epochの昇順で遷移を数えるために並べ替える。 */
    std::sort(records.begin(), records.end(),
              [](const AuditRecord& lhs, const AuditRecord& rhs) { return lhs.audit_epoch < rhs.audit_epoch; });
    for (std::size_t i = 1; i < records.size(); ++i) {
        if (records[i - 1].audit_epoch == records[i].audit_epoch)
            throw std::invalid_argument("audit_epoch must be unique within a sample");
    }
    return records;
}

/* {
  "責務": {"rank_state": "忘却状態を優先順位の数値へ変換する。大きいほど先に選ぶ"},
  "処理": ["1: forgottenを最上位、regressedを次点、それ以外を対象外として返す"],
  "引数": {"state": "忘却状態"},
  "戻り値": {"rank": "優先順位。対象外は0"},
  "エラー": {}
} */
int rank_state(const ForgettingState state) {
    switch (state) {
    case ForgettingState::forgotten:
        return 2;
    case ForgettingState::regressed:
        return 1;
    case ForgettingState::never_correct:
    case ForgettingState::stable:
        return 0;
    }
    return 0;
}

} /* namespace */

SampleForgettingMetrics compute_forgetting_metrics(const SampleAuditHistory& history,
                                                   const ForgettingReplayPolicy& policy) {
    validate_policy(policy);
    const auto records = ordered_records(history);

    SampleForgettingMetrics metrics;
    metrics.sample_id = history.sample_id;
    metrics.audit_count = records.size();
    if (records.empty()) {
        /* 監査が無いsampleは正解の履歴も無いため、対象外として扱う。 */
        return metrics;
    }

    std::set<std::string> sources;
    bool ever_correct = false;
    bool previous_correct = false;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const bool correct = records[i].margin >= policy.correct_margin;
        /* 正解から不正解へ変わった時だけ忘却の1回として数える。 */
        if (i > 0 && previous_correct && !correct)
            ++metrics.forgetting_event_count;
        ever_correct = ever_correct || correct;
        previous_correct = correct;
        sources.insert(records[i].source_id);
    }
    metrics.source_diversity = sources.size();

    metrics.current_margin = records.back().margin;
    if (records.size() == 1) {
        /* 比較対象の過去監査が無いため、最良値は現在値と同じにする。 */
        metrics.historical_best_margin = metrics.current_margin;
    } else {
        /* 最新の1件を除いた過去監査の最大marginを最良値とする。 */
        double best = records.front().margin;
        for (std::size_t i = 1; i + 1 < records.size(); ++i)
            best = std::max(best, records[i].margin);
        metrics.historical_best_margin = best;
    }
    metrics.current_regression = std::max(0.0, metrics.historical_best_margin - metrics.current_margin);

    const bool currently_correct = metrics.current_margin >= policy.correct_margin;
    if (!ever_correct) {
        metrics.state = ForgettingState::never_correct;
    } else if (!currently_correct) {
        metrics.state = ForgettingState::forgotten;
    } else if (metrics.current_regression > policy.min_regression) {
        metrics.state = ForgettingState::regressed;
    } else {
        metrics.state = ForgettingState::stable;
    }
    metrics.replay_eligible =
        metrics.state == ForgettingState::forgotten || metrics.state == ForgettingState::regressed;
    return metrics;
}

std::vector<ForgettingReplayChoice> select_forgetting_replay(std::span<const SampleAuditHistory> histories,
                                                             const ForgettingReplayRequest& request,
                                                             const ForgettingReplayPolicy& policy) {
    validate_policy(policy);
    std::set<std::string> seen_ids;
    std::vector<ForgettingReplayChoice> eligible;
    for (std::size_t index = 0; index < histories.size(); ++index) {
        const auto& history = histories[index];
        if (!seen_ids.insert(history.sample_id).second)
            throw std::invalid_argument("sample_id must be unique across histories");
        auto metrics = compute_forgetting_metrics(history, policy);
        if (metrics.replay_eligible)
            eligible.push_back(ForgettingReplayChoice{index, std::move(metrics)});
    }

    /* 同じ入力集合なら入力順に関係なく同じ順序になるよう、最後はsample_idで決める。 */
    std::sort(eligible.begin(), eligible.end(),
              [](const ForgettingReplayChoice& lhs, const ForgettingReplayChoice& rhs) {
                  const auto& a = lhs.metrics;
                  const auto& b = rhs.metrics;
                  const auto lhs_key = std::make_tuple(rank_state(a.state), a.current_regression,
                                                       a.forgetting_event_count, a.source_diversity);
                  const auto rhs_key = std::make_tuple(rank_state(b.state), b.current_regression,
                                                       b.forgetting_event_count, b.source_diversity);
                  /* 指標は大きい順、sample_idだけは昇順にする。 */
                  if (lhs_key != rhs_key)
                      return lhs_key > rhs_key;
                  return a.sample_id < b.sample_id;
              });
    if (eligible.size() > request.count)
        eligible.resize(request.count);
    return eligible;
}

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
bool is_audit_epoch(const std::uint64_t epoch, const AuditSchedule& schedule) {
    if (schedule.interval_epochs == 0)
        throw std::invalid_argument("interval_epochs must be at least 1");
    if (epoch < schedule.first_epoch)
        return false;
    return (epoch - schedule.first_epoch) % schedule.interval_epochs == 0;
}

/* {
  "責務": {"compute_replay_quota": "1バッチのうち忘れかけた局面に割り当てる件数を求める"},
  "処理": [
    "1: ratioが有限で0以上1以下かを確かめる",
    "2: batch_sizeにratioを掛けた値を切り捨て、batch_sizeを超えないようにする"
  ],
  "引数": {
    "batch_size": "1バッチの件数",
    "ratio": "忘れかけた局面の割合。0以上1以下"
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
std::size_t compute_replay_quota(const std::size_t batch_size, const double ratio) {
    require_finite(ratio, "ratio");
    if (ratio < 0.0 || ratio > 1.0)
        throw std::invalid_argument("ratio must be within [0, 1]");
    /* 切り捨てた値は0以上batch_size以下に収まる。 */
    return static_cast<std::size_t>(std::floor(static_cast<double>(batch_size) * ratio));
}

} /* namespace kadoka::replay */
