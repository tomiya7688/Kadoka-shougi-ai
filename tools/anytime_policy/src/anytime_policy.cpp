#include "kadoka/anytime_policy/anytime_policy.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::anytime_policy {

namespace {

using Micros = std::chrono::microseconds;

/* {
  "責務": "段階の評価値の列から最良の候補を選ぶ",
  "処理": [
    "評価値が有限でなければ例外にする",
    "厳密に大きい値だけで更新するため、同点は列の先頭が勝つ"
  ],
  "引数": {
    "scores": "候補手ごとの評価値の列"
  },
  "戻り値": "最良の候補。候補が無ければ nullopt",
  "副作用": "なし",
  "エラー": ["評価値が NaN または無限大なら invalid_argument"]
} */
std::optional<CandidateScore> best_of(const std::vector<CandidateScore>& scores) {
    std::optional<CandidateScore> best;
    for (const auto& candidate : scores) {
        if (!std::isfinite(candidate.score)) {
            throw std::invalid_argument("stage score must be finite");
        }
        if (!best || candidate.score > best->score) {
            best = candidate;
        }
    }
    return best;
}

/* {
  "責務": "時計関数を決める。空の指定なら steady_clock を使う",
  "処理": "指定があればそれを返し、無ければ steady_clock::now を返す",
  "引数": {
    "now": "注入された時計（空可）"
  },
  "戻り値": "使う時計関数",
  "副作用": "なし"
} */
ClockFn resolve_clock(const ClockFn& now) {
    if (now) {
        return now;
    }
    return [] { return std::chrono::steady_clock::now(); };
}

/* {
  "責務": "時間をマイクロ秒の整数へ丸める",
  "処理": "duration_cast で切り捨てる",
  "引数": {
    "duration": "変換する時間"
  },
  "戻り値": "マイクロ秒",
  "副作用": "なし"
} */
Micros to_micros(std::chrono::steady_clock::duration duration) {
    return std::chrono::duration_cast<Micros>(duration);
}

} /* namespace */

/* {
  "責務": "平滑化係数を検査して空の履歴で作る",
  "処理": "係数が 0 より大きく 1 以下かを確かめる（NaN は範囲外）",
  "引数": {"smoothing": "平滑化係数"},
  "副作用": "なし",
  "エラー": ["係数が範囲外なら invalid_argument"]
} */
AnytimeOrchestrator::AnytimeOrchestrator(double smoothing) : smoothing_(smoothing) {
    if (!(smoothing > 0.0 && smoothing <= 1.0)) {
        throw std::invalid_argument("smoothing must be in (0, 1]");
    }
}

/* {
  "責務": "段階を期限内に実行し、期限時点の best-known move を返す",
  "処理": [
    "段階ごとに、期限切れ・履歴の予測超過を確かめて省略する",
    "段階を実行し、実測時間を履歴の指数移動平均へ入れる",
    "完了した段階の最良を best-known とし、前と違えば順位反転を数える",
    "中断した段階の途中結果は Partial として保持し、その後の段階は実行しない",
    "期限超過の有無と全体時間を記録する"
  ],
  "引数": {
    "stages": "実行順の段階の列",
    "options": "期限と時計",
    "fallback": "既定手"
  },
  "戻り値": "期限時点の best-known move と記録",
  "副作用": "履歴と実行回数を更新する",
  "エラー": ["budget が負、段階の run が空、評価値が非有限なら invalid_argument"]
} */
AnytimeResult AnytimeOrchestrator::run(const std::vector<AnytimeStage>& stages, const AnytimeOptions& options,
                                       std::optional<std::size_t> fallback) {
    if (options.budget < Micros{0}) {
        throw std::invalid_argument("budget must be non-negative");
    }
    for (const auto& stage : stages) {
        if (!stage.run) {
            throw std::invalid_argument("stage run must not be empty");
        }
    }

    const ClockFn now = resolve_clock(options.now);
    const auto start = now();
    const auto deadline = start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(options.budget);
    const StageContext context{[&now, deadline] { return now() >= deadline; }};

    AnytimeResult result{std::nullopt, BestSource::Fallback, {}, 0, Micros{0}, false};
    std::optional<CandidateScore> completed_best;
    std::optional<CandidateScore> partial_best;

    for (const auto& stage : stages) {
        const auto before = now();
        if (before >= deadline) {
            result.stages.push_back({stage.name, StageStatus::SkippedExpired, Micros{0}, false});
            continue;
        }
        /* 履歴がある段階は、平均時間が残り時間を超えると予測されたら省略する。 */
        const auto found = histories_.find(stage.name);
        const auto remaining = to_micros(deadline - before).count();
        if (found != histories_.end() && found->second.runs > 0 &&
            found->second.ema_micros > static_cast<double>(remaining)) {
            result.stages.push_back({stage.name, StageStatus::SkippedPredicted, Micros{0}, false});
            continue;
        }

        StageOutput output = stage.run(context);
        const auto best = best_of(output.scores);
        const Micros elapsed = to_micros(now() - before);

        StageHistory& history = histories_[stage.name];
        const double measured = static_cast<double>(elapsed.count());
        history.ema_micros =
            history.runs == 0 ? measured : (1.0 - smoothing_) * history.ema_micros + smoothing_ * measured;
        history.runs += 1;

        if (!output.completed) {
            history.interruptions += 1;
            if (best) {
                partial_best = best;
            }
            result.stages.push_back({stage.name, StageStatus::Interrupted, elapsed, false});
            break;
        }

        bool changed = false;
        if (best) {
            changed = completed_best.has_value() && completed_best->move != best->move;
            completed_best = best;
        }
        if (changed) {
            result.reversals += 1;
            history.reversals += 1;
        }
        result.stages.push_back({stage.name, StageStatus::Completed, elapsed, changed});
    }

    if (completed_best) {
        result.move = completed_best->move;
        result.source = BestSource::Completed;
    } else if (partial_best) {
        result.move = partial_best->move;
        result.source = BestSource::Partial;
    } else {
        result.move = fallback;
        result.source = BestSource::Fallback;
    }

    const auto finished = now();
    result.elapsed = to_micros(finished - start);
    result.overran = finished > deadline;
    calls_ += 1;
    if (result.overran) {
        overrun_calls_ += 1;
    }
    return result;
}

/* {
  "責務": "段階名の履歴を返す",
  "引数": {"name": "段階名"},
  "戻り値": "履歴。まだ実行されていなければ nullopt",
  "副作用": "なし"
} */
std::optional<StageHistory> AnytimeOrchestrator::history(const std::string& name) const {
    const auto found = histories_.find(name);
    if (found == histories_.end()) {
        return std::nullopt;
    }
    return found->second;
}

/* {
  "責務": "期限超過率を返す",
  "処理": "期限超過した実行回数を実行回数で割る",
  "戻り値": "0から1の率。実行が無ければ 0",
  "副作用": "なし"
} */
double AnytimeOrchestrator::overrun_rate() const {
    if (calls_ == 0) {
        return 0.0;
    }
    return static_cast<double>(overrun_calls_) / static_cast<double>(calls_);
}

/* {
  "責務": "実行回数を返す",
  "戻り値": "run を呼んだ回数",
  "副作用": "なし"
} */
std::size_t AnytimeOrchestrator::calls() const noexcept {
    return calls_;
}

/* {
  "責務": "段階の状態を英字へ変換する",
  "引数": {"status": "変換する状態"},
  "戻り値": "英字の名前（未知の値は unknown）",
  "副作用": "なし"
} */
std::string_view to_string(StageStatus status) noexcept {
    switch (status) {
    case StageStatus::Completed:
        return "completed";
    case StageStatus::Interrupted:
        return "interrupted";
    case StageStatus::SkippedExpired:
        return "skipped_expired";
    case StageStatus::SkippedPredicted:
        return "skipped_predicted";
    }
    return "unknown";
}

/* {
  "責務": "best-known move の由来を英字へ変換する",
  "引数": {"source": "変換する由来"},
  "戻り値": "英字の名前（未知の値は unknown）",
  "副作用": "なし"
} */
std::string_view to_string(BestSource source) noexcept {
    switch (source) {
    case BestSource::Completed:
        return "completed";
    case BestSource::Partial:
        return "partial";
    case BestSource::Fallback:
        return "fallback";
    }
    return "unknown";
}

/* {
  "責務": {
    "to_string": "段階の種類を安定した英字の文字列へ変換する"
  },
  "引数": {
    "kind": "変換する段階の種類"
  },
  "戻り値": {
    "text": "英字の名前（未知の値は unknown）"
  }
} */
std::string_view to_string(StageKind kind) noexcept {
    switch (kind) {
    case StageKind::FastPolicy:
        return "fast_policy";
    case StageKind::CheapValueVerification:
        return "cheap_value_verification";
    case StageKind::CandidateExpansion:
        return "candidate_expansion";
    case StageKind::DeeperSearch:
        return "deeper_search";
    case StageKind::ReEvaluation:
        return "re_evaluation";
    }
    return "unknown";
}

/* {
  "責務": {
    "follows_reference_order": "段階の種類の列が、構成例の順に重複なく並んでいるかを判定する"
  },
  "処理": [
    "前の種類の順位より後ろの種類だけを許し、同じ種類や逆順が現れたら false を返す",
    "未知の値（範囲外の列挙値）は順位が定まらないため false を返す"
  ],
  "引数": {
    "kinds": "判定する段階の種類の列（実行順）"
  },
  "戻り値": {
    "ordered": "構成例の順に重複なく並んでいれば true"
  },
  "副作用": "なし"
} */
bool follows_reference_order(const std::vector<StageKind>& kinds) noexcept {
    // 構成例の順位。値の大小が実行順の大小に対応する
    auto rank = [](StageKind kind) noexcept -> int {
        switch (kind) {
        case StageKind::FastPolicy:
            return 0;
        case StageKind::CheapValueVerification:
            return 1;
        case StageKind::CandidateExpansion:
            return 2;
        case StageKind::DeeperSearch:
            return 3;
        case StageKind::ReEvaluation:
            return 4;
        }
        return -1;
    };
    int previous = -1;
    for (const StageKind kind : kinds) {
        const int current = rank(kind);
        if (current < 0 || current <= previous) {
            return false;
        }
        previous = current;
    }
    return true;
}

/* {
  "責務": "既定の予算帯（1ms、10ms、100ms、1s）を昇順で返す。値は Issue #256 の記載どおり",
  "戻り値": {"budgets": "昇順の予算の列"},
  "副作用": "なし"
} */
std::vector<std::chrono::microseconds> default_budget_bands() {
    return {
        std::chrono::microseconds{1000},
        std::chrono::microseconds{10000},
        std::chrono::microseconds{100000},
        std::chrono::microseconds{1000000},
    };
}

/* {
  "責務": "予算帯ごとに実行結果を集計する",
  "処理": [
    "予算と負の値を検査する",
    "budgets の各予算について、予算が一致する観測の期限超過・由来・順位反転を数える",
    "期限超過率は runs が0のとき0とする"
  ],
  "引数": {
    "observations": "実行ごとの予算と結果の列",
    "budgets": "集計する予算帯の列"
  },
  "戻り値": {"summaries": "budgets と同じ順の集計"},
  "副作用": "なし",
  "エラー": ["予算が負なら invalid_argument"]
} */
std::vector<BandSummary> summarize_by_band(const std::vector<BandObservation>& observations,
                                           const std::vector<Micros>& budgets) {
    for (const Micros budget : budgets) {
        if (budget < Micros{0}) {
            throw std::invalid_argument("budget band must not be negative");
        }
    }
    for (const BandObservation& observation : observations) {
        if (observation.budget < Micros{0}) {
            throw std::invalid_argument("observed budget must not be negative");
        }
    }

    std::vector<BandSummary> summaries;
    summaries.reserve(budgets.size());
    for (const Micros budget : budgets) {
        BandSummary summary{budget, 0, 0, 0.0, 0, 0, 0, 0};
        for (const BandObservation& observation : observations) {
            // 予算が一致しない観測は、この予算帯の集計に含めない
            if (observation.budget != budget) {
                continue;
            }
            ++summary.runs;
            const AnytimeResult& result = observation.result;
            if (result.overran) {
                ++summary.overrun_runs;
            }
            switch (result.source) {
            case BestSource::Completed:
                ++summary.completed_runs;
                break;
            case BestSource::Partial:
                ++summary.partial_runs;
                break;
            case BestSource::Fallback:
                ++summary.fallback_runs;
                break;
            }
            summary.reversals += result.reversals;
        }
        if (summary.runs > 0) {
            summary.overrun_rate = static_cast<double>(summary.overrun_runs) / static_cast<double>(summary.runs);
        }
        summaries.push_back(summary);
    }
    return summaries;
}

} /* namespace kadoka::anytime_policy */
