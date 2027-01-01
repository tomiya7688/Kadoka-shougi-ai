#include "kadoka/world_model/learning_setting.hpp"

#include <cmath>

namespace kadoka::world_model {
namespace {

/*
{
  "責務": { "check_loss": "1 つの損失が有限かつ 0 以上かを調べ、違反なら説明を追加する" },
  "処理": ["値が有限でないか、0 未満ならば errors に日本語の説明を追加する"],
  "引数": {
    "name": "説明に使う損失の名前",
    "value": "調べる損失の値",
    "errors": "違反の説明の追加先"
  },
  "副作用": { "errors": "違反があれば 1 件追加する" }
}
*/
void check_loss(const char* name, double value, std::vector<std::string>& errors) {
    if (!std::isfinite(value)) {
        errors.emplace_back(std::string(name) + " の損失が有限ではありません");
    } else if (value < 0.0) {
        errors.emplace_back(std::string(name) + " の損失が 0 未満です");
    }
}

} // namespace

/*
{
  "責務": { "validate_learning_setting": "学習の unroll 長と損失の別計測の値が規則を満たすかを検査し、違反の説明を返す" },
  "処理": [
    "unroll_length が 1 以上かを調べる",
    "損失の各項目を check_loss で policy・value・reward・consistency の順に調べる"
  ],
  "引数": {
    "unroll_length": "潜在遷移を展開する長さ",
    "losses": "別々に計測した損失"
  },
  "戻り値": { "errors": "違反ごとの説明の配列。空なら規則を満たす" },
  "副作用": "なし",
  "補足": ["unroll 長の上限は実測後に決める（#301）"]
}
*/
std::vector<std::string> validate_learning_setting(std::int32_t unroll_length, const LossBreakdown& losses) {
    std::vector<std::string> errors;

    if (unroll_length < 1) {
        errors.emplace_back("unroll 長は 1 以上である必要があります");
    }
    check_loss("policy", losses.policy, errors);
    check_loss("value", losses.value, errors);
    check_loss("reward", losses.reward, errors);
    check_loss("consistency", losses.consistency, errors);

    return errors;
}

} // namespace kadoka::world_model
