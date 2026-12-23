#include "kadoka/latent_option/latent_option.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::latent_option {

/* {
  "責務": "オプションの定義を検査し、不正な定義を拒否する",
  "処理": ["1: 名前が空でないか確かめる", "2: 事前確率が0以上の有限値か確かめる", "3: 3つの関数が設定されているか確かめる"],
  "引数": ["name: オプション名", "prior: 事前確率", "has_can_start: 開始条件が設定されているか", "has_policy: 方策が設定されているか", "has_should_terminate: 終了条件が設定されているか"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "名前が空、事前確率が負または非有限、関数が未設定なら std::invalid_argument"
} */
void require_valid_option(std::string_view name, double prior, bool has_can_start, bool has_policy,
                          bool has_should_terminate) {
    if (name.empty())
        throw std::invalid_argument("option name must not be empty");
    if (!std::isfinite(prior) || prior < 0.0)
        throw std::invalid_argument("option prior must be a finite value of 0 or more");
    if (!has_can_start || !has_policy || !has_should_terminate)
        throw std::invalid_argument("option must have can_start, policy and should_terminate");
}

/* {
  "責務": "オプションの継続実行の引数を検査し、不正な引数を拒否する",
  "処理": ["1: 盤面の遷移関数が設定されているか確かめる", "2: 最大手数が1以上か確かめる"],
  "引数": ["has_transition: 遷移関数が設定されているか", "max_steps: 最大手数"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "遷移関数が未設定、または最大手数が0なら std::invalid_argument"
} */
void require_run_arguments(bool has_transition, std::uint32_t max_steps) {
    if (!has_transition)
        throw std::invalid_argument("transition must be set");
    if (max_steps == 0)
        throw std::invalid_argument("max_steps must be 1 or more");
}

/* {
  "責務": "終了理由の名前を返す（記録とログ用）",
  "処理": "理由ごとの固定の名前を返す",
  "引数": ["reason: 終了理由"],
  "戻り値": "not_started・terminated・max_steps・no_action のいずれか",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view end_reason_name(EndReason reason) {
    switch (reason) {
    case EndReason::NotStarted:
        return "not_started";
    case EndReason::Terminated:
        return "terminated";
    case EndReason::MaxSteps:
        return "max_steps";
    case EndReason::NoAction:
        return "no_action";
    }
    return "unknown";
}

} // namespace kadoka::latent_option
