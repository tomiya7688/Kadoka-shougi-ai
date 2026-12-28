#pragma once

#include "kadoka/types.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <type_traits>

namespace kadoka::shogi::runtime {

/*
{
  "責務": { "InteractionKind": "プレイヤーとの対話の種類（着手の決定、合意持将棋の応答）を表す" }
}
*/
enum class InteractionKind : std::uint8_t {
    Decision,
    MutualImpasseResponse,
};

/*
{
  "責務": { "InteractionStop": "1回の対話がどう終わったかを表す共通の停止理由" },
  "フィールド": {
    "Completed": "期限内に応答した",
    "DeadlineExceeded": "対話の期限を超えた。遅れた応答は破棄する",
    "NoResponse": "期限内だが転送側の応答待ち上限を超え、応答が無い",
    "Cancelled": "呼び出し側が中断を要求した",
    "Failed": "例外、切断、不正な応答枠で失敗した"
  }
}
*/
enum class InteractionStop : std::uint8_t {
    Completed,
    DeadlineExceeded,
    NoResponse,
    Cancelled,
    Failed,
};

/*
{
  "責務": { "InteractionError": "対話の呼び出しで起きた失敗の分類。停止理由の判定の入力にする" }
}
*/
enum class InteractionError : std::uint8_t {
    None,
    Timeout,
    Cancelled,
    Other,
};

/*
{
  "責務": { "InteractionTimeoutError": "転送側の応答待ちが時間切れになったことを伝える例外" },
  "補足": ["std::runtime_error の派生なので、既存の呼び出し側の捕捉はそのまま働く"]
}
*/
class InteractionTimeoutError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/*
{
  "責務": { "InteractionCancelledError": "中断要求に応じて対話を打ち切ったことを伝える例外" },
  "補足": ["std::runtime_error の派生"]
}
*/
class InteractionCancelledError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/*
{
  "責務": { "InteractionContext": "対話の相手へ渡す期限と中断要求" },
  "フィールド": {
    "kind": "対話の種類",
    "deadline": "単調時計の期限。空なら期限なし",
    "cancel": "協調的な中断要求。相手が自分で確認して戻る"
  },
  "補足": ["強制停止の仕組みではない。戻らない非協調コードはプロセスで隔離する"]
}
*/
struct InteractionContext {
    InteractionKind kind{InteractionKind::Decision};
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    std::stop_token cancel{};

    /*
    {
      "責務": { "cancelled": "中断が要求されたかを返す" },
      "戻り値": { "cancelled": "要求済みなら true" }
    }
    */
    [[nodiscard]] bool cancelled() const noexcept {
        return cancel.stop_requested();
    }

    /*
    {
      "責務": { "expired": "期限を過ぎたかを返す" },
      "戻り値": { "expired": "期限があり、現在時刻が期限より後なら true" }
    }
    */
    [[nodiscard]] bool expired() const noexcept {
        return deadline.has_value() && std::chrono::steady_clock::now() > *deadline;
    }
};

/*
{
  "責務": { "InteractionOptions": "1回の対話に適用する予算と中断要求" },
  "フィールド": { "budget": "許容する実時間。空なら期限なし", "cancel": "中断要求" }
}
*/
struct InteractionOptions {
    std::optional<std::chrono::nanoseconds> budget{};
    std::stop_token cancel{};
};

/*
{
  "責務": { "InteractionReport": "完了しなかった対話の診断記録" },
  "フィールド": {
    "side": "対話の相手の手番",
    "kind": "対話の種類",
    "stop": "停止理由",
    "message": "例外の説明。無ければ空"
  }
}
*/
struct InteractionReport {
    Color side{Color::Black};
    InteractionKind kind{InteractionKind::Decision};
    InteractionStop stop{InteractionStop::Completed};
    std::string message{};
};

/*
{
  "責務": { "classify_interaction": "経過時間、中断要求、失敗の分類から停止理由を1つに決める" },
  "処理": [
    "予算を超えた（時間切れ例外なら予算に達した）場合は DeadlineExceeded を最優先する",
    "次に中断要求を Cancelled とする",
    "残りは失敗の分類に従う"
  ],
  "引数": {
    "budget": "予算。空なら期限なし",
    "elapsed": "実測の経過時間",
    "cancel_requested": "中断が要求されたか",
    "error": "呼び出しの失敗の分類"
  },
  "戻り値": { "stop": "停止理由。予算ちょうどの応答は期限内" }
}
*/
[[nodiscard]] constexpr InteractionStop classify_interaction(std::optional<std::chrono::nanoseconds> budget,
                                                             std::chrono::nanoseconds elapsed, bool cancel_requested,
                                                             InteractionError error) noexcept {
    if (budget.has_value() && (elapsed > *budget || (error == InteractionError::Timeout && elapsed >= *budget))) {
        return InteractionStop::DeadlineExceeded;
    }
    if (cancel_requested || error == InteractionError::Cancelled) {
        return InteractionStop::Cancelled;
    }
    if (error == InteractionError::Timeout) {
        return InteractionStop::NoResponse;
    }
    return error == InteractionError::Other ? InteractionStop::Failed : InteractionStop::Completed;
}

/*
{
  "責務": { "InteractionOutcome": "run_interaction の結果" },
  "フィールド": {
    "stop": "停止理由",
    "elapsed": "呼び出しの実測時間",
    "value": "Completed の場合だけ持つ応答",
    "error": "例外の説明",
    "exception": "送出された例外。再送出を望む呼び出し側が使う"
  }
}
*/
template <typename Value> struct InteractionOutcome {
    InteractionStop stop{InteractionStop::Completed};
    std::chrono::nanoseconds elapsed{0};
    std::optional<Value> value{};
    std::string error{};
    std::exception_ptr exception{};
};

/*
{
  "責務": { "run_interaction": "全プレイヤー対話に共通の期限・中断・例外隔離で呼び出しを1回実行する" },
  "処理": [
    "中断が要求済みなら呼び出さず Cancelled を返す",
    "期限を作って呼び出し、実時間を測る",
    "例外を捕まえて分類し、停止理由を決める",
    "Completed 以外の応答は破棄する"
  ],
  "引数": {
    "kind": "対話の種類",
    "options": "予算と中断要求",
    "call": "InteractionContext を受けて応答を返す関数"
  },
  "戻り値": { "outcome": "停止理由、経過時間、応答、例外" },
  "副作用": { "call": "呼び出し先の副作用に従う" },
  "エラー": {},
  "補足": ["同じスレッドで呼ぶ。戻らない呼び出しは打ち切れない。スレッドの強制終了はしない"]
}
*/
template <typename Call>
[[nodiscard]] auto run_interaction(InteractionKind kind, const InteractionOptions& options, Call&& call)
    -> InteractionOutcome<std::invoke_result_t<Call&, const InteractionContext&>> {
    InteractionOutcome<std::invoke_result_t<Call&, const InteractionContext&>> outcome;
    if (options.cancel.stop_requested()) {
        outcome.stop = InteractionStop::Cancelled;
        return outcome;
    }

    const auto started = std::chrono::steady_clock::now();
    InteractionContext context{kind, std::nullopt, options.cancel};
    if (options.budget.has_value()) {
        context.deadline = started + *options.budget;
    }

    InteractionError error = InteractionError::None;
    try {
        outcome.value.emplace(call(static_cast<const InteractionContext&>(context)));
    } catch (const InteractionTimeoutError& failure) {
        error = InteractionError::Timeout;
        outcome.error = failure.what();
        outcome.exception = std::current_exception();
    } catch (const InteractionCancelledError& failure) {
        error = InteractionError::Cancelled;
        outcome.error = failure.what();
        outcome.exception = std::current_exception();
    } catch (const std::exception& failure) {
        error = InteractionError::Other;
        outcome.error = failure.what();
        outcome.exception = std::current_exception();
    } catch (...) {
        error = InteractionError::Other;
        outcome.error = "unknown exception";
        outcome.exception = std::current_exception();
    }

    outcome.elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started);
    outcome.stop = classify_interaction(options.budget, outcome.elapsed, options.cancel.stop_requested(), error);
    if (outcome.stop != InteractionStop::Completed) {
        outcome.value.reset();
    }
    return outcome;
}

} // namespace kadoka::shogi::runtime
