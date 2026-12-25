#undef NDEBUG
#include "kadoka/successor/sf_gpi_learning.hpp"

#include <cassert>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::successor;

namespace {

/*
{
  "責務": { "near": "2 つの実数が許容誤差以内に等しいかを返す" },
  "引数": { "lhs": "一方の値", "rhs": "もう一方の値", "tol": "許容誤差" },
  "戻り値": { "ok": "差の絶対値が tol 以下なら true" }
}
*/
bool near(double lhs, double rhs, double tol) {
    return std::fabs(lhs - rhs) <= tol;
}

/*
{
  "責務": { "expect_throw": "関数が invalid_argument を投げることを確かめる（#552）" },
  "引数": { "fn": "実行する関数" },
  "戻り値": { "thrown": "invalid_argument を投げたら true" }
}
*/
template <typename Fn> bool expect_throw(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "valid_recipe": "試験で使う、既定値の recipe を作る（#552）" },
  "戻り値": { "recipe": "全項目が仕様の範囲にある recipe" }
}
*/
SuccessorFeatureRecipe valid_recipe() {
    SuccessorFeatureRecipe recipe;
    recipe.episodes = 100;
    recipe.seed = 42;
    recipe.steps = 1000;
    recipe.core_commit = "core-test";
    recipe.engine_commit = "engine-test";
    return recipe;
}

} // namespace

/*
{
  "責務": { "main": "成功特徴量の TD(0)・重み推定・recipe の JSON 形式を小さな線形問題で検証する（#552）" },
  "戻り値": { "status": "全ての検査が通れば 0" },
  "補足": ["学習の実行は行わない。runner（tools/heavy_job/run_heavy_slot.sh）が main に入るまで学習は動かさない（#552）"]
}
*/
int main() {
    /*
    {
      "責務": "TD(0): 定数の φ では M φ が φ/(1−γ) に収束する（#552）"
    }
    */
    {
        PolicyMatrix m{};
        const FeatureVector phi{1.0, 0.0, 0.0};
        const TdHyperparameters hyper{0.9, 0.05, 0.1};
        for (int step = 0; step < 2000; ++step) {
            td0_update(m, phi, phi, hyper);
        }
        assert(near(m[0][0], 10.0, 1e-3));
        assert(near(m[1][0], 0.0, 1e-9));
    }

    /*
    {
      "責務": "TD(0): 1 手の更新量は α δ φᵀ に一致する（#552）"
    }
    */
    {
        PolicyMatrix m{};
        const FeatureVector phi{1.0, 0.0, 0.0};
        const FeatureVector next{0.0, 0.0, 0.0};
        td0_update(m, phi, next, TdHyperparameters{0.9, 0.01, 0.1});
        assert(near(m[0][0], 0.01, 1e-12));
        assert(near(m[1][0], 0.0, 1e-12));
    }

    /*
    {
      "責務": "重み推定: 直交する標本では w = z/(1+λ) になる（#552）"
    }
    */
    {
        const std::vector<WeightSample> samples{
            WeightSample{{1.0, 0.0, 0.0}, 1.0},
            WeightSample{{0.0, 1.0, 0.0}, -1.0},
            WeightSample{{0.0, 0.0, 1.0}, 0.0},
        };
        const FeatureVector w = estimate_reward_weights(samples, 0.1);
        assert(near(w[0], 1.0 / 1.1, 1e-9));
        assert(near(w[1], -1.0 / 1.1, 1e-9));
        assert(near(w[2], 0.0, 1e-9));
    }

    /*
    {
      "責務": "重み推定: 標本が無ければ零ベクトル。λ が正でなければ例外（#552）"
    }
    */
    {
        const FeatureVector w = estimate_reward_weights({}, 0.1);
        assert(near(w[0], 0.0, 1e-12) && near(w[1], 0.0, 1e-12) && near(w[2], 0.0, 1e-12));
        assert(expect_throw([] { (void)estimate_reward_weights({}, 0.0); }));
        assert(expect_throw([] { (void)estimate_reward_weights({}, -1.0); }));
    }

    /*
    {
      "責務": "重み推定: 正則化が大きいほど w は零に近づく（#552）"
    }
    */
    {
        const std::vector<WeightSample> samples{WeightSample{{2.0, 0.0, 0.0}, 1.0}};
        const FeatureVector weak = estimate_reward_weights(samples, 0.01);
        const FeatureVector strong = estimate_reward_weights(samples, 10.0);
        assert(std::fabs(strong[0]) < std::fabs(weak[0]));
    }

    /*
    {
      "責務": "TD の設定: 範囲外の γ・α は例外（#552）"
    }
    */
    {
        PolicyMatrix m{};
        const FeatureVector phi{1.0, 0.0, 0.0};
        assert(expect_throw([&] { td0_update(m, phi, phi, TdHyperparameters{1.0, 0.01, 0.1}); }));
        assert(expect_throw([&] { td0_update(m, phi, phi, TdHyperparameters{0.9, 0.0, 0.1}); }));
    }

    /*
    {
      "責務": "recipe: 既定の範囲の値は JSON に書け、キーの順が固定される（#552）"
    }
    */
    {
        const SuccessorFeatureRecipe recipe = valid_recipe();
        const std::string json = recipe_to_json(recipe);
        assert(json.find("\"schema_version\": 1") != std::string::npos);
        assert(json.find("\"terminal_reward\": \"terminal_reward\"") != std::string::npos);
        assert(json.find("\"aux\": \"shaping_only\"") != std::string::npos);
        assert(json.find("\"source\": \"selfplay\", \"episodes\": 100, \"seed\": 42") != std::string::npos);
        assert(json.find("\"lambda\": 0.10000000000000001") != std::string::npos);
        assert(json.find("\"recipe_sha256\": \"\"") != std::string::npos);
        assert(json.find("\"core_commit\": \"core-test\"") != std::string::npos);
        assert(json.find("\"engine_commit\": \"engine-test\"") != std::string::npos);
        assert(recipe_digest_input(recipe) == json);
    }

    /*
    {
      "責務": "recipe: 固定値と範囲を外れた値は例外。sha256 は 64 桁の小文字 16 進のみ（#552）"
    }
    */
    {
        SuccessorFeatureRecipe bad_version = valid_recipe();
        bad_version.schema_version = 2;
        assert(expect_throw([&] { (void)recipe_to_json(bad_version); }));

        SuccessorFeatureRecipe bad_objective = valid_recipe();
        bad_objective.objective_aux = "reward_maximization";
        assert(expect_throw([&] { (void)recipe_to_json(bad_objective); }));

        SuccessorFeatureRecipe bad_gamma = valid_recipe();
        bad_gamma.gamma = 1.0;
        assert(expect_throw([&] { validate_recipe(bad_gamma); }));

        SuccessorFeatureRecipe bad_sha = valid_recipe();
        bad_sha.recipe_sha256 = std::string(63, 'a');
        assert(expect_throw([&] { validate_recipe(bad_sha); }));

        SuccessorFeatureRecipe good_sha = valid_recipe();
        good_sha.recipe_sha256 = std::string(64, 'a');
        validate_recipe(good_sha);
        const std::string json = recipe_to_json(good_sha);
        assert(json.find("\"recipe_sha256\": \"" + std::string(64, 'a') + "\"") != std::string::npos);
    }

    return 0;
}
