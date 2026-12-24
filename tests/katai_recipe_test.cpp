#include "kadoka/training/katai_recipe.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

using namespace kadoka::shogi::training;

namespace {

// {
//   責務: [check: 契約テストの判定を行う]
//   引数: [condition: 成功条件]
//   戻り値: [なし。失敗時はruntime_error]
// }
void check(bool condition) {
    if (!condition)
        throw std::runtime_error("katai_recipe_test assertion failed");
}

// {
//   責務: [assert_invalid: 処理がinvalid_argumentを送出することを検証する]
//   引数: [function: 実行する処理]
//   戻り値: [なし]
// }
template <class Function> void assert_invalid(Function&& function) {
    bool failed = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    check(failed);
}

} // namespace

// {
//   責務: [main: かたいやつ用recipeの既定・上書き・異常系を検証する]
//   戻り値: [成功時0]
// }

int main() {
    const auto defaults = default_katai_recipe();
    check(defaults.size() == 4);
    check(katai_categories().size() == 4);
    for (std::size_t i = 0; i < defaults.size(); ++i) {
        check(defaults[i].dataset_id == katai_categories()[i]);
        check(defaults[i].weight > 0.0);
    }
    check(defaults[0].dataset_id == "blunder" && defaults[3].dataset_id == "collapse");
    validate_katai_recipe(defaults);

    // 上書きで重みが変わり、既定は変わらない
    const auto changed = configure_katai_recipe({{"king_safety", 5.0}, {"collapse", 0.0}});
    check(changed[2].weight == 5.0 && changed[3].weight == 0.0 && changed[0].weight == defaults[0].weight);
    check(default_katai_recipe()[2].weight == defaults[2].weight);
    check(configure_katai_recipe({}).size() == 4);

    // 不正入力
    assert_invalid([] { (void)configure_katai_recipe({{"blunder", -1.0}}); });
    assert_invalid([] { (void)configure_katai_recipe({{"unknown", 1.0}}); });
    assert_invalid([] { (void)configure_katai_recipe({{"blunder", std::numeric_limits<double>::quiet_NaN()}}); });
    assert_invalid([] {
        (void)configure_katai_recipe({{"blunder", 0.0}, {"punished", 0.0}, {"king_safety", 0.0}, {"collapse", 0.0}});
    });
    return 0;
}
