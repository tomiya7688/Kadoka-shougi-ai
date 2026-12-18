#include "kadoka/obake_maru/maru_config.hpp"

#include <stdexcept>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "validate_maru_config": "設定値が範囲内かを検査し、外れていれば例外で知らせる" },
  "処理": [
    "版の名前が空でないかを確かめる",
    "千分率の値が 1000 以下かを確かめる",
    "再試行上限が 1 以上かを確かめる"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "版の名前が空、千分率が 1000 を超える、または再試行上限が 0" }
}
*/
void validate_maru_config(const MaruConfig& config) {
    if (config.algorithm_version.empty() || config.config_version.empty()) {
        throw std::invalid_argument("maru config versions must not be empty");
    }
    if (config.fruit_fire_permille > 1000 || config.compare_permille > 1000) {
        throw std::invalid_argument("maru fruit permille must be at most 1000");
    }
    if (config.max_attempts_per_turn == 0) {
        throw std::invalid_argument("maru max_attempts_per_turn must be at least 1");
    }
}

} // namespace kadoka::shogi::obake_maru
