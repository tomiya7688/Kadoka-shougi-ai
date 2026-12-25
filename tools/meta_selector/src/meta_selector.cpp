#include "kadoka/meta_selector/meta_selector.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::meta_selector {
namespace {

/*
{
  "責務": {
    "is_valid_unit_interval": "値が0以上1以下の有限値かを確かめる"
  },
  "引数": {
    "value": "確かめる値"
  },
  "戻り値": {
    "valid": "範囲内の有限値なら true"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool is_valid_unit_interval(double value) {
    /* NaN は比較が偽になるため、有限性と範囲を両方確かめる */
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": {
    "is_cancelled": "取消しの合図が立っているかを確かめる"
  },
  "引数": {
    "cancel": "取消しの合図（空なら取消しなし）"
  },
  "戻り値": {
    "cancelled": "合図が立っていれば true"
  },
  "副作用": {
    "なし": "合図は読むだけで変えない"
  }
}
*/
bool is_cancelled(const std::shared_ptr<const std::atomic<bool>>& cancel) {
    /* 合図が無い設定は取消しされない */
    return cancel && cancel->load();
}

/*
{
  "責務": {
    "elapsed_since": "開始時刻からの経過を求める。時計が戻った場合は0とみなす"
  },
  "引数": {
    "now": "現在の時刻",
    "start": "開始時刻"
  },
  "戻り値": {
    "elapsed": "経過時間（0以上）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::chrono::milliseconds elapsed_since(std::chrono::milliseconds now, std::chrono::milliseconds start) {
    const std::chrono::milliseconds elapsed = now - start;
    return elapsed < std::chrono::milliseconds{0} ? std::chrono::milliseconds{0} : elapsed;
}

/*
{
  "責務": {
    "matches": "ルールの条件を文脈が満たすかを判定する"
  },
  "処理": [
    "1: 対象のゲームと局面の区分を確かめる",
    "2: 合法手数の範囲を確かめる",
    "3: 確信度の範囲を確かめる（確信度が無いときは範囲の指定があれば不一致）"
  ],
  "引数": {
    "rule": "判定するルール",
    "context": "判断の文脈"
  },
  "戻り値": {
    "matched": "すべての指定条件を満たせば true"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool matches(const RouteRule& rule, const DecisionContext& context) {
    /* 空の指定は条件なしとして扱う */
    if (!rule.game.empty() && rule.game != context.game) {
        return false;
    }
    if (!rule.situation.empty() && rule.situation != context.situation) {
        return false;
    }
    if (rule.min_legal_move_count && context.legal_move_count < *rule.min_legal_move_count) {
        return false;
    }
    if (rule.max_legal_move_count && context.legal_move_count > *rule.max_legal_move_count) {
        return false;
    }
    const bool confidence_bounded = rule.min_confidence.has_value() || rule.max_confidence.has_value();
    if (confidence_bounded) {
        /* 確信度が分からない文脈は、確信度の範囲を満たしたとはみなさない */
        if (!context.confidence) {
            return false;
        }
        if (rule.min_confidence && *context.confidence < *rule.min_confidence) {
            return false;
        }
        if (rule.max_confidence && *context.confidence > *rule.max_confidence) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": {
    "validate_route_rule": "1つのルールが仕様に合うかを検査し、不正なら例外を投げる"
  },
  "処理": [
    "1: Strategyの名前が空でないかを確かめる",
    "2: 確信度の下限と上限が範囲内で、下限が上限以下かを確かめる",
    "3: 合法手数の下限が上限以下かを確かめる"
  ],
  "引数": {
    "rule": "検査するルール"
  },
  "副作用": {
    "なし": "ルールは変更しない"
  },
  "エラー": {
    "std::invalid_argument": "名前が空、確信度が範囲外、下限が上限を超える"
  }
}
*/
void validate_route_rule(const RouteRule& rule) {
    if (rule.strategy.empty()) {
        throw std::invalid_argument("ルールのStrategy名が空です");
    }
    if (rule.min_confidence && !is_valid_unit_interval(*rule.min_confidence)) {
        throw std::invalid_argument("確信度の下限は0以上1以下の有限値にしてください");
    }
    if (rule.max_confidence && !is_valid_unit_interval(*rule.max_confidence)) {
        throw std::invalid_argument("確信度の上限は0以上1以下の有限値にしてください");
    }
    if (rule.min_confidence && rule.max_confidence && *rule.min_confidence > *rule.max_confidence) {
        throw std::invalid_argument("確信度の下限が上限を超えています");
    }
    if (rule.min_legal_move_count && rule.max_legal_move_count &&
        *rule.min_legal_move_count > *rule.max_legal_move_count) {
        throw std::invalid_argument("合法手数の下限が上限を超えています");
    }
}

} /* namespace */

/*
{
  "責務": {
    "to_string": "予算の状態を安定した英字の文字列へ変換する"
  },
  "処理": [
    "1: 各状態の名前を返す",
    "2: 未知の値はunknownを返す"
  ],
  "引数": {
    "status": "変換する予算の状態"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::string_view to_string(BudgetStatus status) noexcept {
    switch (status) {
    case BudgetStatus::Available:
        return "available";
    case BudgetStatus::Cancelled:
        return "cancelled";
    case BudgetStatus::TimeExhausted:
        return "time_exhausted";
    case BudgetStatus::UnitsExhausted:
        return "units_exhausted";
    }
    return "unknown";
}

/*
{
  "責務": {
    "to_string": "選択理由を安定した英字の文字列へ変換する"
  },
  "処理": [
    "1: 各理由の名前を返す",
    "2: 未知の値はunknownを返す"
  ],
  "引数": {
    "reason": "変換する選択理由"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::string_view to_string(RouteReason reason) noexcept {
    switch (reason) {
    case RouteReason::RuleMatched:
        return "rule_matched";
    case RouteReason::NoRuleMatched:
        return "no_rule_matched";
    case RouteReason::Cancelled:
        return "cancelled";
    case RouteReason::TimeExhausted:
        return "time_exhausted";
    case RouteReason::UnitsExhausted:
        return "units_exhausted";
    }
    return "unknown";
}

/*
{
  "責務": {
    "validate_decision_context": "判断の文脈が仕様に合うかを検査し、不正なら例外を投げる"
  },
  "処理": [
    "1: gameが空でないかを確かめる",
    "2: confidenceが有ればNaN・無限大・範囲外を拒否する"
  ],
  "引数": {
    "context": "検査する文脈"
  },
  "副作用": {
    "なし": "文脈は変更しない"
  },
  "エラー": {
    "std::invalid_argument": "gameが空、またはconfidenceが不正"
  }
}
*/
void validate_decision_context(const DecisionContext& context) {
    if (context.game.empty()) {
        throw std::invalid_argument("ゲーム名が空です");
    }
    if (context.confidence && !is_valid_unit_interval(*context.confidence)) {
        throw std::invalid_argument("確信度は0以上1以下の有限値にしてください");
    }
}

/*
{
  "責務": {
    "validate_budget_contract": "予算の設定が仕様に合うかを検査し、不正なら例外を投げる"
  },
  "処理": [
    "1: 時間上限が負でないかを確かめる",
    "2: 計算量の上限が1以上かを確かめる"
  ],
  "引数": {
    "contract": "検査する予算の設定"
  },
  "副作用": {
    "なし": "設定は変更しない"
  },
  "エラー": {
    "std::invalid_argument": "時間上限が負、または計算量の上限が0"
  }
}
*/
void validate_budget_contract(const BudgetContract& contract) {
    if (contract.time_limit && *contract.time_limit < std::chrono::milliseconds{0}) {
        throw std::invalid_argument("時間上限は0以上にしてください");
    }
    if (contract.unit_limit && *contract.unit_limit == 0) {
        throw std::invalid_argument("計算量の上限は1以上にしてください");
    }
}

/*
{
  "責務": {
    "BudgetMeter()": "予算の設定と時計を受け取り、時計を1回読んで開始時刻を記録する"
  },
  "処理": [
    "1: 時計が空でないかを確かめる",
    "2: 設定を検査する",
    "3: 時計を1回読んで開始時刻にする"
  ],
  "引数": {
    "contract": "予算の設定",
    "clock": "注入された時計"
  },
  "副作用": {
    "clock": "生成時に1回呼ぶ"
  },
  "エラー": {
    "std::invalid_argument": "時計が空、または設定が不正"
  }
}
*/
BudgetMeter::BudgetMeter(BudgetContract contract, MillisecondClock clock)
    : contract_(std::move(contract)), clock_(std::move(clock)) {
    if (!clock_) {
        throw std::invalid_argument("時計が空です");
    }
    validate_budget_contract(contract_);
    start_ = clock_();
}

/*
{
  "責務": {
    "charge": "計算量の単位数を使用量に加える（上限を超えても飽和し、桁あふれしない）"
  },
  "処理": [
    "1: 残りの余地を求める",
    "2: 余地を超える分は加えず上限値に留める"
  ],
  "引数": {
    "units": "今回使った単位数"
  },
  "副作用": {
    "used_units": "加算する（飽和する）"
  }
}
*/
void BudgetMeter::charge(std::uint64_t units) noexcept {
    /* 桁あふれを避けるため、加える前に残りの余地と比べる */
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t room = kMax - used_units_;
    used_units_ = units > room ? kMax : used_units_ + units;
}

/*
{
  "責務": {
    "status": "現在の予算の状態を判定する"
  },
  "処理": [
    "1: 取消しの合図が立っていればCancelledを返す",
    "2: 時計を1回読み、経過が時間上限以上ならTimeExhaustedを返す",
    "3: 使用量が計算量の上限以上ならUnitsExhaustedを返す",
    "4: いずれでもなければAvailableを返す"
  ],
  "戻り値": {
    "status": "予算の状態"
  },
  "副作用": {
    "clock": "時間上限が有る場合に1回呼ぶ"
  }
}
*/
BudgetStatus BudgetMeter::status() const {
    /* 取消しは時間切れより優先する */
    if (is_cancelled(contract_.cancel)) {
        return BudgetStatus::Cancelled;
    }
    if (contract_.time_limit) {
        const std::chrono::milliseconds elapsed = elapsed_since(clock_(), start_);
        if (elapsed >= *contract_.time_limit) {
            return BudgetStatus::TimeExhausted;
        }
    }
    if (contract_.unit_limit && used_units_ >= *contract_.unit_limit) {
        return BudgetStatus::UnitsExhausted;
    }
    return BudgetStatus::Available;
}

/*
{
  "責務": {
    "StrategyRouter()": "ルールと代わりのStrategyの名前を受け取り、検査して作る"
  },
  "処理": [
    "1: 代わりの名前が空でないかを確かめる",
    "2: 各ルールを検査する"
  ],
  "引数": {
    "rules": "順序つきのルール",
    "fallback": "代わりのStrategyの名前（空不可）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "std::invalid_argument": "代わりの名前が空、ルールのStrategy名が空、確信度や合法手数の範囲が不正"
  }
}
*/
StrategyRouter::StrategyRouter(std::vector<RouteRule> rules, std::string fallback)
    : rules_(std::move(rules)), fallback_(std::move(fallback)) {
    if (fallback_.empty()) {
        throw std::invalid_argument("代わりのStrategy名が空です");
    }
    for (const RouteRule& rule : rules_) {
        validate_route_rule(rule);
    }
}

/*
{
  "責務": {
    "route": "文脈と予算の状態に応じて、使うStrategyの名前を選ぶ"
  },
  "処理": [
    "1: 文脈を検査する",
    "2: 予算の状態を判定し、取消し・時間切れ・計算量切れなら代わりを選ぶ",
    "3: ルールを先頭から見て最初に一致したものを選ぶ",
    "4: 一致が無ければ代わりを選ぶ"
  ],
  "引数": {
    "context": "判断の文脈",
    "meter": "予算の使用量と状態"
  },
  "戻り値": {
    "decision": "選ばれたStrategyの名前と理由"
  },
  "副作用": {
    "meter": "時計を1回読む（状態は変えない）"
  },
  "エラー": {
    "std::invalid_argument": "文脈が不正"
  }
}
*/
RouteDecision StrategyRouter::route(const DecisionContext& context, const BudgetMeter& meter) const {
    validate_decision_context(context);

    /* 予算切れと取消しは、ルールより先に代わりへ回す */
    switch (meter.status()) {
    case BudgetStatus::Cancelled:
        return RouteDecision{fallback_, RouteReason::Cancelled, std::nullopt};
    case BudgetStatus::TimeExhausted:
        return RouteDecision{fallback_, RouteReason::TimeExhausted, std::nullopt};
    case BudgetStatus::UnitsExhausted:
        return RouteDecision{fallback_, RouteReason::UnitsExhausted, std::nullopt};
    case BudgetStatus::Available:
        break;
    }

    /* 先頭から見て最初に一致したルールを採用する（順序は呼び出し側の決めた順） */
    for (std::size_t index = 0; index < rules_.size(); ++index) {
        if (matches(rules_[index], context)) {
            return RouteDecision{rules_[index].strategy, RouteReason::RuleMatched, index};
        }
    }
    return RouteDecision{fallback_, RouteReason::NoRuleMatched, std::nullopt};
}

} /* namespace kadoka::meta_selector */
