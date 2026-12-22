#pragma once

#include "kadoka/engine.hpp"

#include <chrono>
#include <cstdint>
#include <stdexcept>

namespace kadoka::shogi::runtime {

/*
{
  "責務": "Runtime が AI と行うすべての対話の種類を表す",
  "フィールド": {
    "MoveDecision": "着手の決定（AIBackend::decide）。期限は対局時計の残りと秒読みで決まる",
    "MutualImpasseAgreement": "相互持将棋の合意応答（respond_to_mutual_impasse_offer）。期限は MatchLimits::mutual_impasse_response_limit と相手の残り時間"
  }
}
*/
enum class InteractionKind : std::uint8_t {
    MoveDecision,
    MutualImpasseAgreement,
};

/*
{
  "責務": "対話が終わった理由を表す。Responded 以外は、AI の応答を採用しない",
  "フィールド": {
    "Responded": "期限内に応答が返った。例外はない",
    "DeadlineExceeded": "期限に達した、または外部 transport が応答を待ちきれなかった。遅れて届いた応答は捨てる",
    "BackendFailed": "AI の実装が例外を投げた、またはプロセスが終了した。対局全体へは伝播させない"
  }
}
*/
enum class InteractionStopReason : std::uint8_t {
    Responded,
    DeadlineExceeded,
    BackendFailed,
};

/*
{
  "責務": "外部 transport が期限切れを検出したことを表す例外",
  "処理": "std::runtime_error を継承する。Runtime はこの型を DeadlineExceeded に変換し、それ以外の例外は BackendFailed に変換する",
  "補足": "プロセスの応答待ちが期限を超えた場合、送出前に子プロセスを終了させる。スレッドの強制終了はしない"
}
*/
class InteractionDeadlineError final : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/*
{
  "責務": "経過時間が期限に達したかを判定する",
  "処理": "elapsed が limit 以上なら true を返す。境界ちょうどの応答も期限超過として扱う",
  "引数": {
    "elapsed": "応答を依頼してから受け取るまでの計測時間",
    "limit": "期限。0 のときはどの応答も期限超過になる"
  },
  "戻り値": "期限に達していれば true",
  "補足": "境界を含めることで、期限と応答の競合を決定的に扱う"
}
*/
[[nodiscard]] bool deadline_reached(std::chrono::nanoseconds elapsed, std::chrono::nanoseconds limit) noexcept;

/*
{
  "責務": "相互持将棋の合意応答を、対話の停止理由から実効的な応答に変換する",
  "処理": "stop が Responded で response が Accept の時だけ Accept を返す。それ以外（例外、期限超過、Decline）はすべて Decline",
  "引数": {
    "stop": "合意応答の停止理由",
    "response": "AI が返した応答"
  },
  "戻り値": "対局で採用する応答",
  "補足": "無応答や遅延応答を承諾とみなさないための安全側の既定値"
}
*/
[[nodiscard]] MutualImpasseResponse effective_agreement_response(InteractionStopReason stop,
                                                                 MutualImpasseResponse response) noexcept;

/*
{
  "責務": "対話の種類を診断用の名前にする",
  "引数": {
    "kind": "対話の種類"
  },
  "戻り値": "英語の識別名。ログや診断に使う"
}
*/
[[nodiscard]] const char* interaction_kind_name(InteractionKind kind) noexcept;

/*
{
  "責務": "対話の停止理由を診断用の名前にする",
  "引数": {
    "stop": "停止理由"
  },
  "戻り値": "英語の識別名。ログや診断に使う"
}
*/
[[nodiscard]] const char* interaction_stop_reason_name(InteractionStopReason stop) noexcept;

} // namespace kadoka::shogi::runtime
