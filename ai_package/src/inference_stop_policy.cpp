#include "kadoka/ai_package/inference_stop_policy.hpp"

#include "kadoka/json/json_document.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

// JSONの入れ子の深さの上限。深すぎる入力で再帰が深くなるのを防ぐ。
constexpr std::size_t kMaxJsonDepth = 8;

// 解析するJSON文字列の上限（バイト）。これを超える入力は、構文を読む前に拒否する。
constexpr std::size_t kMaxPolicyJsonBytes = 1024 * 1024;

// 解析した JSON 値の種別。このスキーマで必要な型だけを持つ。
enum class JsonKind : std::uint8_t { Null, Bool, Number, String, Object };

/*
{
  "責務": {
    "JsonValue": "解析したJSON値を、キーの順序を保った木として保持する"
  },
  "フィールド": {
    "kind": "値の種別",
    "text": "文字列の中身、または数値の原文",
    "keys": "オブジェクトのキー",
    "items": "オブジェクトの値（keysと同じ順）"
  },
  "補足": [
    "vectorは不完全型を要素にできるため再帰的な木を表せる"
  ]
}
*/
struct JsonValue {
    JsonKind kind{JsonKind::Null};
    std::string text{};
    std::vector<std::string> keys{};
    std::vector<JsonValue> items{};
};

/*
{
  "責務": {
    "to_policy_value": "共通のJSON木を停止方針の読み取り用の値へ写す。配列は本仕様では不正とする"
  },
  "引数": {
    "node": "共通の解析器が作ったJSON木"
  },
  "戻り値": {
    "value": "同じ内容のJSON値"
  },
  "エラー": {
    "InferenceStopPolicyError": "配列を含む場合は InvalidField を投げる"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
JsonValue to_policy_value(const json::Node& node) {
    JsonValue value;
    switch (node.kind) {
    case json::Kind::Null:
        value.kind = JsonKind::Null;
        break;
    case json::Kind::Boolean:
        value.kind = JsonKind::Bool;
        value.text = node.boolean ? "true" : "false";
        break;
    case json::Kind::Number:
        value.kind = JsonKind::Number;
        value.text = node.text;
        break;
    case json::Kind::String:
        value.kind = JsonKind::String;
        value.text = node.text;
        break;
    case json::Kind::Array:
        // 配列はこのスキーマに無いため、型の不一致として拒否する。
        throw InferenceStopPolicyError(InferenceStopPolicyErrorCode::InvalidField, "", "配列は使えません");
    case json::Kind::Object:
        value.kind = JsonKind::Object;
        value.keys = node.keys;
        for (const json::Node& item : node.values) {
            value.items.push_back(to_policy_value(item));
        }
        break;
    }
    return value;
}

/*
{
  "責務": {
    "read_policy_document": "停止方針のJSON文書を共通の解析器で読み、停止方針の値の木を返す"
  },
  "引数": {
    "json": "解析する文字列（大きさの確認は呼び出し側で行う）"
  },
  "戻り値": {
    "value": "解析したJSON値"
  },
  "処理": [
    "入れ子は8まで、\\u は ASCII の範囲だけ受け付ける共通規則で読む",
    "構文の誤りは MalformedJson の例外へ写す"
  ],
  "エラー": {
    "InferenceStopPolicyError": "構文が不正、入れ子が深すぎる、キーが重複する（配列を含む場合は InvalidField）"
  }
}
*/
JsonValue read_policy_document(std::string_view json) {
    json::ParseOptions options;
    options.max_depth = kMaxJsonDepth;
    options.ascii_unicode_escapes_only = true;
    try {
        return to_policy_value(json::parse(json, options));
    } catch (const json::ParseError& error) {
        throw InferenceStopPolicyError(InferenceStopPolicyErrorCode::MalformedJson, "", error.message());
    }
}

/*
{
  "責務": {
    "make_error": "停止方針の例外を、コード・項目名・説明つきで作る"
  },
  "引数": {
    "code": "失敗コード",
    "field": "項目名",
    "message": "説明文"
  },
  "戻り値": {
    "error": "構造化された例外"
  }
}
*/
InferenceStopPolicyError make_error(InferenceStopPolicyErrorCode code, const std::string& field,
                                    const std::string& message) {
    return InferenceStopPolicyError(code, field, message);
}

/*
{
  "責務": {
    "find_member": "オブジェクトから指定キーの値を探す"
  },
  "処理": [
    "1: 種別がObjectでなければnullptrを返す",
    "2: キーが一致する値へのポインタを返す"
  ],
  "引数": {
    "object": "対象の値",
    "key": "探すキー"
  },
  "戻り値": {
    "value": "見つかった値（無ければnullptr）"
  }
}
*/
const JsonValue* find_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonKind::Object) {
        return nullptr;
    }
    for (std::size_t i = 0; i < object.keys.size(); ++i) {
        if (object.keys[i] == key) {
            return &object.items[i];
        }
    }
    return nullptr;
}

/*
{
  "責務": {
    "require_object": "値がオブジェクトであることを確かめ、違えばInvalidFieldを投げる"
  },
  "引数": {
    "value": "検査する値",
    "field": "項目名"
  },
  "エラー": {
    "InvalidField": "オブジェクトではない"
  }
}
*/
void require_object(const JsonValue& value, const std::string& field) {
    if (value.kind != JsonKind::Object) {
        throw make_error(InferenceStopPolicyErrorCode::InvalidField, field, "オブジェクトが必要です");
    }
}

/*
{
  "責務": {
    "reject_unknown_keys": "許可されていないキーがあればUnknownFieldを投げる"
  },
  "処理": [
    "1: 各キーが許可リストにあるかを調べる",
    "2: 無ければ接頭辞つきの項目名で拒否する"
  ],
  "引数": {
    "object": "検査するオブジェクト",
    "allowed": "許可するキー",
    "prefix": "項目名の接頭辞"
  },
  "エラー": {
    "UnknownField": "未知のキーがある"
  },
  "補足": [
    "未知の項目を黙って無視すると、書き間違いを見逃すため拒否する"
  ]
}
*/
void reject_unknown_keys(const JsonValue& object, const std::vector<std::string_view>& allowed,
                         const std::string& prefix) {
    for (const auto& key : object.keys) {
        bool ok = false;
        for (const auto& name : allowed) {
            ok = ok || key == name;
        }
        if (!ok) {
            throw make_error(InferenceStopPolicyErrorCode::UnknownField, prefix + key, "未知の項目です");
        }
    }
}

/*
{
  "責務": {
    "read_int64": "数値を、小数と指数を含まない64ビット整数として読む"
  },
  "処理": [
    "1: 種別がNumberで、小数点と指数記号が無いことを確かめる",
    "2: 64ビット整数へ変換し、失敗すれば拒否する"
  ],
  "引数": {
    "value": "読む値",
    "field": "項目名"
  },
  "戻り値": {
    "number": "読み取った整数"
  },
  "エラー": {
    "InvalidField": "整数でない、または範囲外"
  }
}
*/
std::int64_t read_int64(const JsonValue& value, const std::string& field) {
    if (value.kind != JsonKind::Number || value.text.find_first_of(".eE") != std::string::npos) {
        throw make_error(InferenceStopPolicyErrorCode::InvalidField, field, "整数が必要です");
    }
    std::int64_t number = 0;
    const char* last = value.text.data() + value.text.size();
    const auto result = std::from_chars(value.text.data(), last, number);
    if (result.ec != std::errc{} || result.ptr != last) {
        throw make_error(InferenceStopPolicyErrorCode::InvalidField, field, "整数の範囲を超えています");
    }
    return number;
}

/*
{
  "責務": {
    "read_double": "数値を浮動小数点数として読む"
  },
  "処理": [
    "1: 種別がNumberかを確かめる",
    "2: 原文を変換し、失敗すれば拒否する"
  ],
  "引数": {
    "value": "読む値",
    "field": "項目名"
  },
  "戻り値": {
    "number": "読み取った値"
  },
  "エラー": {
    "InvalidField": "数値でない、または変換できない"
  }
}
*/
double read_double(const JsonValue& value, const std::string& field) {
    double number = 0.0;
    const char* last = value.text.data() + value.text.size();
    if (value.kind != JsonKind::Number || std::from_chars(value.text.data(), last, number).ec != std::errc{}) {
        throw make_error(InferenceStopPolicyErrorCode::InvalidField, field, "数値が必要です");
    }
    return number;
}

} // namespace

// ---- 例外と文字列変換 ----

/*
{
  "責務": "停止方針の例外を、種別と項目名つきで作る",
  "処理": "例外文言に種別と項目名（無い場合は (no field)）を付けて基底へ渡し、種別と項目名を保持する",
  "引数": {
    "code": "失敗の種別",
    "field": "原因となった項目名",
    "message": "利用者向けの説明"
  },
  "副作用": "なし"
}
*/
InferenceStopPolicyError::InferenceStopPolicyError(InferenceStopPolicyErrorCode code, std::string field,
                                                   const std::string& message)
    : std::invalid_argument("[" + std::string(to_string(code)) + "] " +
                            (field.empty() ? std::string("(no field)") : field) + ": " + message),
      code_(code), field_(std::move(field)) {}

/*
{
  "責務": "停止種別を英字名へ変換する",
  "処理": "種別ごとの固定の英字名を返す",
  "引数": {
    "kind": "停止種別"
  },
  "戻り値": "英字名（例: time）"
}
*/
std::string_view to_string(StopKind kind) noexcept {
    // 種別ごとの英字名を返す。
    switch (kind) {
    case StopKind::None:
        return "none";
    case StopKind::Time:
        return "time";
    case StopKind::InferenceCount:
        return "inference_count";
    case StopKind::Confidence:
        return "confidence";
    case StopKind::Cancelled:
        return "cancelled";
    case StopKind::Convergence:
        return "convergence";
    }
    return "unknown";
}

/*
{
  "責務": "例外の種別を英字名へ変換する",
  "処理": "種別ごとの固定の英字名を返す",
  "引数": {
    "code": "例外の種別"
  },
  "戻り値": "英字名"
}
*/
std::string_view to_string(InferenceStopPolicyErrorCode code) noexcept {
    // 失敗コードごとの英字名を返す。
    switch (code) {
    case InferenceStopPolicyErrorCode::NegativeBudget:
        return "NegativeBudget";
    case InferenceStopPolicyErrorCode::NegativeMargin:
        return "NegativeMargin";
    case InferenceStopPolicyErrorCode::MarginExceedsBudget:
        return "MarginExceedsBudget";
    case InferenceStopPolicyErrorCode::BudgetAndDeadlineConflict:
        return "BudgetAndDeadlineConflict";
    case InferenceStopPolicyErrorCode::MissingTimeLimit:
        return "MissingTimeLimit";
    case InferenceStopPolicyErrorCode::ZeroInferenceLimit:
        return "ZeroInferenceLimit";
    case InferenceStopPolicyErrorCode::NaNConfidence:
        return "NaNConfidence";
    case InferenceStopPolicyErrorCode::ConfidenceOutOfRange:
        return "ConfidenceOutOfRange";
    case InferenceStopPolicyErrorCode::InvalidThreshold:
        return "InvalidThreshold";
    case InferenceStopPolicyErrorCode::ZeroConsecutiveChecks:
        return "ZeroConsecutiveChecks";
    case InferenceStopPolicyErrorCode::NoStopKindEnabled:
        return "NoStopKindEnabled";
    case InferenceStopPolicyErrorCode::NullClock:
        return "NullClock";
    case InferenceStopPolicyErrorCode::MalformedJson:
        return "MalformedJson";
    case InferenceStopPolicyErrorCode::SchemaMismatch:
        return "SchemaMismatch";
    case InferenceStopPolicyErrorCode::UnsupportedVersion:
        return "UnsupportedVersion";
    case InferenceStopPolicyErrorCode::UnknownField:
        return "UnknownField";
    case InferenceStopPolicyErrorCode::InvalidField:
        return "InvalidField";
    case InferenceStopPolicyErrorCode::InputTooLarge:
        return "InputTooLarge";
    }
    return "unknown";
}

// ---- StopDecision と時計 ----

/*
{
  "責務": "停止しないという判定を作る",
  "処理": "停止フラグを偽、種別なし、理由なしの既定値を返す",
  "戻り値": "停止しない判定",
  "副作用": "なし"
}
*/
StopDecision StopDecision::continue_decision() noexcept {
    // 停止フラグを偽、種別なし、理由なしの既定値を返す。
    return StopDecision{};
}

/*
{
  "責務": "停止するという判定を作る",
  "処理": "呼び出し側が与えた種別と理由をそのまま保持する",
  "引数": {
    "kind": "停止種別",
    "reason": "停止理由"
  },
  "戻り値": "停止する判定",
  "副作用": "なし"
}
*/
StopDecision StopDecision::stop_decision(StopKind kind, std::string reason) {
    // 呼び出し側が与えた種別と理由をそのまま保持する。
    StopDecision decision;
    decision.stop = true;
    decision.kind = kind;
    decision.reason = std::move(reason);
    return decision;
}

/*
{
  "責務": "単調時計のミリ秒値を返す時計を作る",
  "処理": "steady_clock の現在値をミリ秒へ変換して返す関数を作る",
  "戻り値": "ミリ秒を返す時計関数",
  "副作用": "なし"
}
*/
MillisecondClock steady_millisecond_clock() {
    // steady_clockの現在値をミリ秒へ変換して返す。
    return []() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch());
    };
}

// ---- 設定の検査 ----

// 時間の値（ms）の上限。約31年を超える予算や期限は受け付けない。
constexpr std::int64_t kMaxStopMilliseconds = 1'000'000'000'000LL;

/*
{
  "責務": "停止方針の設定を検査する",
  "処理": "有効な停止条件が無い設定、時間の値が範囲外の設定を拒否する",
  "引数": {
    "config": "検査する停止方針の設定"
  },
  "戻り値": "なし",
  "エラー": "不正な設定は InferenceStopPolicyError を投げる",
  "補足": "有効な停止条件が1つも無い設定は、決して止まらないので拒否する"
}
*/
void validate_stop_policy_config(const StopPolicyConfig& config) {
    // 有効な停止条件が1つも無い設定は、決して止まらないので拒否する。
    if (!config.time && !config.inference && !config.confidence) {
        throw make_error(InferenceStopPolicyErrorCode::NoStopKindEnabled, "",
                         "時間・推論回数・確信度のいずれかを有効にしてください");
    }

    if (config.time) {
        const auto& time = *config.time;
        if (time.budget && time.deadline) {
            throw make_error(InferenceStopPolicyErrorCode::BudgetAndDeadlineConflict, "time",
                             "budget_msとdeadline_msは同時に指定できません");
        }
        if (!time.budget && !time.deadline) {
            throw make_error(InferenceStopPolicyErrorCode::MissingTimeLimit, "time",
                             "budget_msかdeadline_msが必要です");
        }
        if (time.budget && time.budget->count() < 0) {
            throw make_error(InferenceStopPolicyErrorCode::NegativeBudget, "time.budget_ms",
                             "予算は0以上にしてください");
        }
        for (const auto& [field, value] : std::initializer_list<std::pair<const char*, std::chrono::milliseconds>>{
                 {"time.budget_ms", time.budget ? *time.budget : std::chrono::milliseconds{0}},
                 {"time.deadline_ms", time.deadline ? *time.deadline : std::chrono::milliseconds{0}},
                 {"time.margin_ms", time.margin}}) {
            if (value.count() > kMaxStopMilliseconds) {
                throw make_error(InferenceStopPolicyErrorCode::InvalidField, field, "時間の値が上限を超えています");
            }
        }
        if (time.margin.count() < 0) {
            throw make_error(InferenceStopPolicyErrorCode::NegativeMargin, "time.margin_ms",
                             "安全余裕は0以上にしてください");
        }
        if (time.budget && time.margin > *time.budget) {
            throw make_error(InferenceStopPolicyErrorCode::MarginExceedsBudget, "time.margin_ms",
                             "安全余裕が予算を超えています");
        }
    }

    if (config.inference && config.inference->max_inferences == 0) {
        throw make_error(InferenceStopPolicyErrorCode::ZeroInferenceLimit, "inference.max_inferences",
                         "上限は1以上にしてください");
    }

    if (config.confidence) {
        const auto& confidence = *config.confidence;
        // NaNは比較が偽になるため、範囲判定とは別に明示的に拒否する。
        if (std::isnan(confidence.threshold) || confidence.threshold < 0.0 || confidence.threshold > 1.0) {
            throw make_error(InferenceStopPolicyErrorCode::InvalidThreshold, "confidence.threshold",
                             "閾値は0以上1以下にしてください");
        }
        if (confidence.consecutive_checks == 0) {
            throw make_error(InferenceStopPolicyErrorCode::ZeroConsecutiveChecks, "confidence.consecutive_checks",
                             "連続回数は1以上にしてください");
        }
    }
}

/*
{
  "責務": {
    "make_time_mode_config": "time モードの設定を作る"
  },
  "処理": "時間停止だけを有効にして検査する",
  "引数": {
    "time": "時間停止の設定"
  },
  "戻り値": {
    "config": "time モードの設定"
  }
}
*/
StopPolicyConfig make_time_mode_config(TimeStopConfig time) {
    StopPolicyConfig config;
    config.time = time;
    validate_stop_policy_config(config);
    return config;
}

/*
{
  "責務": {
    "make_con_mode_config": "con モードの設定を作る"
  },
  "処理": "確信度停止と実装上の推論回数の上限を有効にして検査する",
  "引数": {
    "confidence": "確信度停止の設定"
  },
  "戻り値": {
    "config": "con モードの設定"
  }
}
*/
StopPolicyConfig make_con_mode_config(ConfidenceStopConfig confidence) {
    StopPolicyConfig config = make_inf_mode_config();
    config.confidence = confidence;
    validate_stop_policy_config(config);
    return config;
}

/*
{
  "責務": {
    "make_inf_mode_config": "inf モードの設定を作る"
  },
  "処理": [
    "1: 推論回数の上限だけを、実装上の上限で有効にする",
    "2: 時間と確信度は無効のままにする"
  ],
  "戻り値": {
    "config": "inf モードの設定"
  }
}
*/
StopPolicyConfig make_inf_mode_config() {
    // 1: 推論回数の上限を実装上の上限にする（時間と確信度は無効のまま #56）
    StopPolicyConfig config;
    config.inference = InferenceCountStopConfig{kImplementationInferenceLimit};
    // 2: 収束では止めず、上限か取消でだけ止まる #56
    return config;
}

// ---- 3種類の判定器 ----

namespace {

/*
{
  "責務": {
    "reaches_with_margin": "base + margin が target 以上かを、溢れさせずに判定する"
  },
  "引数": {
    "base": "基準の値",
    "margin": "加算する余裕",
    "target": "目標の値"
  },
  "戻り値": {
    "bool": "base + margin が target 以上なら true"
  },
  "補足": [
    "加算が溢れる時は十分大きいとみなして true を返す"
  ]
}
*/
bool reaches_with_margin(std::int64_t base, std::int64_t margin, std::int64_t target) noexcept {
    if (base > std::numeric_limits<std::int64_t>::max() - margin) {
        return true;
    }
    return base + margin >= target;
}

/*
{
  "責務": {
    "elapsed_since": "開始から現在までの経過（ms）を求める"
  },
  "引数": {
    "start": "開始時刻（ms）",
    "now": "現在時刻（ms）"
  },
  "戻り値": {
    "elapsed": "経過（ms）。時計が戻った時は0、溢れる時は最大値"
  }
}
*/
std::int64_t elapsed_since(std::int64_t start, std::int64_t now) noexcept {
    if (now < start) {
        return 0;
    }
    if (start < 0 && now > std::numeric_limits<std::int64_t>::max() + start) {
        return std::numeric_limits<std::int64_t>::max();
    }
    return now - start;
}

} // namespace

/*
{
  "責務": "時間停止の評価器を作る",
  "処理": "設定と時計を検査し、開始時刻を1回だけ記録する",
  "引数": {
    "config": "時間停止の設定",
    "clock": "ミリ秒を返す時計"
  },
  "副作用": "開始時刻を内部に記録する",
  "エラー": "設定が不正な場合、または時計が無い場合は InferenceStopPolicyError を投げる"
}
*/
TimeStopEvaluator::TimeStopEvaluator(TimeStopConfig config, MillisecondClock clock)
    : config_(std::move(config)), clock_(std::move(clock)) {
    StopPolicyConfig wrapped;
    wrapped.time = config_;
    validate_stop_policy_config(wrapped);
    if (!clock_) {
        throw make_error(InferenceStopPolicyErrorCode::NullClock, "time", "時計が指定されていません");
    }
    // 開始時刻を1回だけ記録する。予算指定の経過時間はこの値を基準にする。
    start_ = clock_();
}

/*
{
  "責務": "現在の時刻で時間停止の判定を行う",
  "処理": "期限または予算に達したかを、現在時刻を1回だけ読んで判定する",
  "戻り値": "停止するか否かの判定",
  "副作用": "時計を1回読む"
}
*/
StopDecision TimeStopEvaluator::evaluate() {
    // 現在時刻は1回だけ読み、この判定の全計算で同じ値を使う。
    const auto now = clock_();

    if (config_.deadline) {
        if (reaches_with_margin(now.count(), config_.margin.count(), config_.deadline->count())) {
            return StopDecision::stop_decision(
                StopKind::Time, "時間停止: 期限 " + std::to_string(config_.deadline->count()) + " ms に到達しました");
        }
        return StopDecision::continue_decision();
    }

    // 時計が開始より戻った場合は経過を0とみなす。溢れる場合は十分大きい値とみなす。
    const std::int64_t elapsed = elapsed_since(start_.count(), now.count());
    const auto budget = *config_.budget;
    if (reaches_with_margin(elapsed, config_.margin.count(), budget.count())) {
        return StopDecision::stop_decision(StopKind::Time, "時間停止: 経過 " + std::to_string(elapsed) + " ms が予算 " +
                                                               std::to_string(budget.count()) + " ms に達しました");
    }
    return StopDecision::continue_decision();
}

/*
{
  "責務": "推論回数停止の評価器を作る",
  "処理": "設定を検査し、0 の上限で最初の判定が必ず停止する状態を防ぐ",
  "引数": {
    "config": "推論回数停止の設定"
  },
  "エラー": "設定が不正な場合は InferenceStopPolicyError を投げる"
}
*/
InferenceCountStopEvaluator::InferenceCountStopEvaluator(InferenceCountStopConfig config) : config_(config) {
    // 他の評価器と同じ検査を行い、0 の上限で最初の判定が必ず停止する状態を防ぐ。
    StopPolicyConfig wrapped;
    wrapped.inference = config_;
    validate_stop_policy_config(wrapped);
}

/*
{
  "責務": "推論回数が上限に達したかを判定する",
  "処理": "推論回数が上限以上なら停止の判定を返す",
  "引数": {
    "inference_count": "これまでの推論回数"
  },
  "戻り値": "停止するか否かの判定",
  "副作用": "なし"
}
*/
StopDecision InferenceCountStopEvaluator::evaluate(std::uint64_t inference_count) const {
    if (inference_count >= config_.max_inferences) {
        return StopDecision::stop_decision(StopKind::InferenceCount,
                                           "推論回数停止: " + std::to_string(inference_count) + " 回が上限 " +
                                               std::to_string(config_.max_inferences) + " 回に達しました");
    }
    return StopDecision::continue_decision();
}

/*
{
  "責務": "確信度停止の評価器を作る",
  "処理": "設定を検査する",
  "引数": {
    "config": "確信度停止の設定"
  },
  "エラー": "設定が不正な場合は InferenceStopPolicyError を投げる"
}
*/
ConfidenceStopEvaluator::ConfidenceStopEvaluator(ConfidenceStopConfig config) : config_(config) {
    StopPolicyConfig wrapped;
    wrapped.confidence = config_;
    validate_stop_policy_config(wrapped);
}

/*
{
  "責務": "確信度が条件を満たし続けたかを判定する",
  "処理": "確信度が閾値を超えた回数を数え、連続回数が必要数に達したら停止する",
  "引数": {
    "confidence": "今回の確信度（無い場合は空）"
  },
  "戻り値": "停止するか否かの判定",
  "副作用": "連続回数の内部状態を更新する"
}
*/
StopDecision ConfidenceStopEvaluator::evaluate(const std::optional<double>& confidence) {
    // 確信度が無い判定は連続を途切れさせる。
    if (!confidence) {
        streak_ = 0;
        return StopDecision::continue_decision();
    }

    // 不正な値は状態を変える前に例外にする。
    const double value = *confidence;
    if (std::isnan(value)) {
        throw make_error(InferenceStopPolicyErrorCode::NaNConfidence, "confidence", "確信度がNaNです");
    }
    if (value < 0.0 || value > 1.0) {
        throw make_error(InferenceStopPolicyErrorCode::ConfidenceOutOfRange, "confidence",
                         "確信度は0以上1以下にしてください");
    }

    if (value < config_.threshold) {
        streak_ = 0;
        return StopDecision::continue_decision();
    }

    // 必要回数を超えた分は数えず、カウンタの増え続けを防ぐ。
    if (streak_ < config_.consecutive_checks) {
        ++streak_;
    }
    if (streak_ >= config_.consecutive_checks) {
        return StopDecision::stop_decision(StopKind::Confidence,
                                           "確信度停止: 閾値以上が " + std::to_string(streak_) + " 回連続しました");
    }
    return StopDecision::continue_decision();
}

/*
{
  "責務": "時間停止と推論停止の判定を一つにまとめる",
  "処理": "どちらかが停止を指示していれば停止の判定を返す",
  "引数": {
    "time": "時間停止の判定",
    "inference": "推論停止の判定"
  },
  "戻り値": "統合した判定",
  "副作用": "なし"
}
*/
StopDecision combine_stop_decisions(const StopDecision& time, const StopDecision& inference,
                                    const StopDecision& confidence) noexcept {
    // 固定の優先順位で最初に停止する判定を選ぶ。
    if (time.stop) {
        return time;
    }
    if (inference.stop) {
        return inference;
    }
    if (confidence.stop) {
        return confidence;
    }
    return StopDecision::continue_decision();
}

// ---- 停止方針の本体 ----

/*
{
  "責務": {
    "InferenceStopPolicy()": "設定を検査し、有効な停止条件の判定器と収束hookを保持する"
  },
  "処理": [
    "1: 設定を検査する",
    "2: 有効な条件の判定器を作る",
    "3: 収束hookを保持する"
  ],
  "引数": {
    "config": "停止方針の設定",
    "clock": "時計",
    "convergence": "追加の収束hook（空でもよい）"
  },
  "戻り値": "なし"
}
*/
InferenceStopPolicy::InferenceStopPolicy(StopPolicyConfig config, MillisecondClock clock, ConvergenceHook convergence)
    : convergence_(std::move(convergence)) {
    validate_stop_policy_config(config);
    if (config.time) {
        time_.emplace(*config.time, std::move(clock));
    }
    if (config.inference) {
        inference_.emplace(*config.inference);
    }
    if (config.confidence) {
        confidence_.emplace(*config.confidence);
    }
}

/*
{
  "責務": "観測値から停止の判定を行う",
  "処理": "有効な各条件と収束hookを評価し、取消要求があれば最優先で停止し、無ければ3条件、hookの順で返す",
  "引数": {
    "observation": "推論の観測値（取消要求を含む）"
  },
  "戻り値": "停止するか否かの判定",
  "副作用": "確信度の連続回数とhookの内部状態を更新する"
}
*/
StopDecision InferenceStopPolicy::evaluate(const StopObservation& observation) {
    // 3種類すべてを評価してから結合する。確信度の連続回数を止めないため、早期returnはしない。
    const StopDecision time_decision = time_ ? time_->evaluate() : StopDecision::continue_decision();
    const StopDecision inference_decision =
        inference_ ? inference_->evaluate(observation.inference_count) : StopDecision::continue_decision();
    const StopDecision confidence_decision =
        confidence_ ? confidence_->evaluate(observation.confidence) : StopDecision::continue_decision();
    const bool converged = convergence_ && convergence_(observation);
    // 取消要求は全種別より優先する。状態の更新はすでに済ませてあるため、取消でも連続回数は進む。
    if (observation.cancelled) {
        return StopDecision::stop_decision(StopKind::Cancelled, "外部から取消要求があった");
    }
    StopDecision decision = combine_stop_decisions(time_decision, inference_decision, confidence_decision);
    if (!decision.stop && converged) {
        return StopDecision::stop_decision(StopKind::Convergence, "収束hookが収束と判定した");
    }
    return decision;
}

/*
{
  "責務": "確信度の連続回数を返す",
  "処理": "内部の連続回数をそのまま返す",
  "戻り値": "連続回数",
  "副作用": "なし"
}
*/
std::uint32_t InferenceStopPolicy::confidence_streak() const noexcept {
    return confidence_ ? confidence_->streak() : 0;
}

// ---- シリアライズ ----

/*
{
  "責務": "停止方針の設定を JSON 文字列へ変換する",
  "処理": "設定の各項目を既定の順序で書き出す",
  "引数": {
    "config": "停止方針の設定"
  },
  "戻り値": "JSON 文字列",
  "副作用": "なし"
}
*/
std::string serialize_inference_stop_policy(const StopPolicyConfig& config) {
    validate_stop_policy_config(config);

    std::string out = "{\"schema\":\"";
    out += kInferenceStopPolicySchema;
    out += "\",\"version\":" + std::to_string(kInferenceStopPolicyVersion);

    if (config.time) {
        const auto& time = *config.time;
        out += ",\"time\":{";
        if (time.budget) {
            out += "\"budget_ms\":" + std::to_string(time.budget->count()) + ",";
        } else {
            out += "\"deadline_ms\":" + std::to_string(time.deadline->count()) + ",";
        }
        out += "\"margin_ms\":" + std::to_string(time.margin.count()) + "}";
    }
    if (config.inference) {
        out += ",\"inference\":{\"max_inferences\":" + std::to_string(config.inference->max_inferences) + "}";
    }
    if (config.confidence) {
        // ロケールに依存しないto_charsで、往復して同じ値になる最短表記を書く。
        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), config.confidence->threshold);
        out += ",\"confidence\":{\"threshold\":";
        out.append(buffer, result.ptr);
        out += ",\"consecutive_checks\":" + std::to_string(config.confidence->consecutive_checks) + "}";
    }
    out += "}";
    return out;
}

// ---- 解析 ----

/*
{
  "責務": "JSON 文字列から停止方針の設定を読み込む",
  "処理": "read_policy_document で文書を読み、既知の項目を設定へ写し、検査する",
  "引数": {
    "json": "JSON 文字列"
  },
  "戻り値": "読み込んだ設定",
  "エラー": "文法違反や不正な設定は InferenceStopPolicyError を投げる"
}
*/
StopPolicyConfig parse_inference_stop_policy(std::string_view json) {
    // 0: 入力サイズを、構文を読む前に確かめる
    if (json.size() > kMaxPolicyJsonBytes) {
        throw make_error(InferenceStopPolicyErrorCode::InputTooLarge, "", "入力が1MiBの上限を超えています");
    }

    // 1: JSONの構文を解析する
    const JsonValue root = read_policy_document(json);
    if (root.kind != JsonKind::Object) {
        throw make_error(InferenceStopPolicyErrorCode::InvalidField, "", "ルートはオブジェクトが必要です");
    }

    // 2: schemaを確かめる（無い場合も不一致扱い）
    const JsonValue* schema = find_member(root, "schema");
    if (schema == nullptr || schema->kind != JsonKind::String || schema->text != kInferenceStopPolicySchema) {
        throw make_error(InferenceStopPolicyErrorCode::SchemaMismatch, "schema", "schemaが一致しません");
    }

    // 3: versionを確かめる。将来の版は中身を読む前に拒否する。
    const JsonValue* version = find_member(root, "version");
    if (version == nullptr) {
        throw make_error(InferenceStopPolicyErrorCode::InvalidField, "version", "versionが必要です");
    }
    const std::int64_t version_number = read_int64(*version, "version");
    if (version_number != kInferenceStopPolicyVersion) {
        throw make_error(InferenceStopPolicyErrorCode::UnsupportedVersion, "version",
                         "対応していない版数です: " + std::to_string(version_number));
    }

    // 4: 既知の項目だけを型つきで読む
    reject_unknown_keys(root, {"schema", "version", "time", "inference", "confidence"}, "");
    StopPolicyConfig config;

    if (const JsonValue* time = find_member(root, "time")) {
        require_object(*time, "time");
        reject_unknown_keys(*time, {"budget_ms", "deadline_ms", "margin_ms"}, "time.");
        TimeStopConfig parsed;
        if (const JsonValue* budget = find_member(*time, "budget_ms")) {
            parsed.budget = std::chrono::milliseconds{read_int64(*budget, "time.budget_ms")};
        }
        if (const JsonValue* deadline = find_member(*time, "deadline_ms")) {
            parsed.deadline = std::chrono::milliseconds{read_int64(*deadline, "time.deadline_ms")};
        }
        if (const JsonValue* margin = find_member(*time, "margin_ms")) {
            parsed.margin = std::chrono::milliseconds{read_int64(*margin, "time.margin_ms")};
        }
        config.time = parsed;
    }

    if (const JsonValue* inference = find_member(root, "inference")) {
        require_object(*inference, "inference");
        reject_unknown_keys(*inference, {"max_inferences"}, "inference.");
        const JsonValue* max = find_member(*inference, "max_inferences");
        if (max == nullptr) {
            throw make_error(InferenceStopPolicyErrorCode::InvalidField, "inference.max_inferences",
                             "必要な項目がありません");
        }
        const std::int64_t value = read_int64(*max, "inference.max_inferences");
        if (value < 0) {
            throw make_error(InferenceStopPolicyErrorCode::InvalidField, "inference.max_inferences",
                             "負の値は使えません");
        }
        config.inference = InferenceCountStopConfig{static_cast<std::uint64_t>(value)};
    }

    if (const JsonValue* confidence = find_member(root, "confidence")) {
        require_object(*confidence, "confidence");
        reject_unknown_keys(*confidence, {"threshold", "consecutive_checks"}, "confidence.");
        const JsonValue* threshold = find_member(*confidence, "threshold");
        if (threshold == nullptr) {
            throw make_error(InferenceStopPolicyErrorCode::InvalidField, "confidence.threshold",
                             "必要な項目がありません");
        }
        ConfidenceStopConfig parsed;
        parsed.threshold = read_double(*threshold, "confidence.threshold");
        if (const JsonValue* checks = find_member(*confidence, "consecutive_checks")) {
            const std::int64_t value = read_int64(*checks, "confidence.consecutive_checks");
            if (value < 0 || value > std::numeric_limits<std::uint32_t>::max()) {
                throw make_error(InferenceStopPolicyErrorCode::InvalidField, "confidence.consecutive_checks",
                                 "範囲外の値です");
            }
            parsed.consecutive_checks = static_cast<std::uint32_t>(value);
        }
        config.confidence = parsed;
    }

    // 5: 設定を検証して返す
    validate_stop_policy_config(config);
    return config;
}

} // namespace kadoka::shogi::ai_package
