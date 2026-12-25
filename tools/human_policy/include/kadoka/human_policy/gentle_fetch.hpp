#pragma once

// {
//   責務: [Shougi man（#361）の Gentle Fetcher の待機・再試行判定を提供する（通信を行わない純粋な決定部分）],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <optional>

namespace kadoka::human_policy {

/* {
  "責務": { "FetchPolicy": "取得の待機と再試行の規則を保持する。すべての値を呼び出し側が明示的に与える" },
  "フィールド": {
    "base_interval_seconds": "成功したリクエスト同士の基本間隔（秒。0以上で有限）",
    "backoff_base_seconds": "429 / 5xx 時の指数バックオフの初項（秒。0より大きく有限）",
    "backoff_max_seconds": "指数バックオフの上限（秒。backoff_base_seconds 以上で有限）",
    "jitter_ratio": "待機時間に加えるジッターの割合（0以上1以下）",
    "max_attempts": "同じリクエストを試す最大回数（1以上）"
  },
  "補足": [
    "既定値を持たない。取得元の利用条件と負荷方針が決まるまで、具体的な数値は置かない（Issue #361「Gentle Fetcher」）",
    "concurrency は1固定の方針で、この判定は並列数を扱わない"
  ]
} */
struct FetchPolicy {
    double base_interval_seconds;
    double backoff_base_seconds;
    double backoff_max_seconds;
    double jitter_ratio;
    std::size_t max_attempts;
};

/* {
  "責務": { "FetchAction": "次に取る動作を表す" },
  "値": {
    "proceed": "成功したので、基本間隔を空けて次のリクエストへ進む",
    "retry": "同じリクエストを、待機後にもう一度試す",
    "stop": "取得を止める（キルスイッチ、試行回数の上限、利用条件の変化を含む）"
  }
} */
enum class FetchAction {
    proceed,
    retry,
    stop,
};

/* {
  "責務": { "FetchDecision": "1回の応答に対する判定結果（動作と待機秒数）を保持する" },
  "フィールド": {
    "action": "次の動作（FetchAction）",
    "wait_seconds": "動作の前に空ける秒数。stop のときは 0"
  }
} */
struct FetchDecision {
    FetchAction action = FetchAction::stop;
    double wait_seconds = 0.0;
};

/* {
  "責務": { "decide_next_fetch": "HTTP 応答と規則から、次の取得動作と待機秒数を決める" },
  "処理": [
    "キルスイッチが入っていれば stop にする",
    "2xx なら proceed とし、基本間隔に jitter を加えた秒数を待つ",
    "429 または 5xx なら、試行回数が上限未満のとき retry とする。待機は指数バックオフ（上限あり）に jitter を加え、Retry-After があればその秒数以上にする",
    "試行回数が上限に達したら stop にする",
    "それ以外の状態（401・403・404 など）は取得元の方針変更の可能性があるため stop にする"
  ],
  "引数": {
    "policy": "待機と再試行の規則",
    "status_code": "HTTP のステータスコード",
    "retry_after_seconds": "応答の Retry-After の秒数（無ければ nullopt）",
    "attempt": "同じリクエストの試行番号（0始まり）",
    "jitter_unit": "乱数の代わりに呼び出し側が与える [0, 1) の値（再現性のため外から与える）",
    "kill_switch": "取得を止める指示が入っているならtrue"
  },
  "戻り値": { "decision": "次の動作と待機秒数" },
  "副作用": [ "なし" ],
  "エラー": {
    "std::invalid_argument": "規則の値が範囲外、jitter_unit が [0,1) の外、Retry-After が負または非有限の場合"
  },
  "補足": [
    "通信やスリープは行わない。待機は呼び出し側が実行する",
    "Retry-After を尊重するため、指数バックオフより短い指定があっても待機は短くしない"
  ]
} */
FetchDecision decide_next_fetch(const FetchPolicy& policy, int status_code,
                                std::optional<double> retry_after_seconds, std::size_t attempt,
                                double jitter_unit, bool kill_switch);

} // namespace kadoka::human_policy
