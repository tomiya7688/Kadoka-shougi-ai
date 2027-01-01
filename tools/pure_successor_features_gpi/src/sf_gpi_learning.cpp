#include "kadoka/successor/sf_gpi_learning.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::successor {

namespace {

/*
{
  "責務": { "check_hyper": "TD と正則化の設定が仕様の範囲にあるかを検査する（#552）" },
  "処理": ["γ は [0, 1)、α と λ は正であることを確かめる"],
  "引数": { "hyper": "検査する設定" },
  "エラー": { "invalid_argument": "範囲外の値がある場合" }
}
*/
void check_hyper(const TdHyperparameters& hyper) {
    if (!(hyper.gamma >= 0.0 && hyper.gamma < 1.0)) {
        throw std::invalid_argument("gamma must be in [0, 1)");
    }
    if (!(hyper.alpha > 0.0)) {
        throw std::invalid_argument("alpha must be positive");
    }
    if (!(hyper.ridge_lambda > 0.0)) {
        throw std::invalid_argument("ridge_lambda must be positive");
    }
}

/*
{
  "責務": { "psi_of": "行列 M と特徴量 φ の積 M φ を返す" },
  "引数": { "m": "成功特徴量モデル", "phi": "特徴量" },
  "戻り値": { "psi": "M φ" }
}
*/
FeatureVector psi_of(const PolicyMatrix& m, const FeatureVector& phi) {
    FeatureVector psi{};
    for (std::size_t i = 0; i < kFeatureDim; ++i) {
        for (std::size_t j = 0; j < kFeatureDim; ++j) {
            psi[i] += m[i][j] * phi[j];
        }
    }
    return psi;
}

/*
{
  "責務": { "solve_3x3": "3 元の連立方程式 A x = b を部分選択付きガウス消去で解く" },
  "引数": { "a": "係数行列（in/out。作業用に壊す）", "b": "右辺（in/out）" },
  "戻り値": { "x": "解" },
  "エラー": { "runtime_error": "行列が特異に近い場合（正則化があれば起きない）" }
}
*/
FeatureVector solve_3x3(std::array<std::array<double, kFeatureDim>, kFeatureDim> a, FeatureVector b) {
    for (std::size_t col = 0; col < kFeatureDim; ++col) {
        std::size_t pivot = col;
        for (std::size_t row = col + 1; row < kFeatureDim; ++row) {
            if (std::fabs(a[row][col]) > std::fabs(a[pivot][col])) {
                pivot = row;
            }
        }
        if (std::fabs(a[pivot][col]) < 1e-12) {
            throw std::runtime_error("normal equations are singular");
        }
        std::swap(a[col], a[pivot]);
        std::swap(b[col], b[pivot]);
        for (std::size_t row = col + 1; row < kFeatureDim; ++row) {
            const double factor = a[row][col] / a[col][col];
            for (std::size_t k = col; k < kFeatureDim; ++k) {
                a[row][k] -= factor * a[col][k];
            }
            b[row] -= factor * b[col];
        }
    }
    FeatureVector x{};
    for (std::size_t i = kFeatureDim; i-- > 0;) {
        double sum = b[i];
        for (std::size_t k = i + 1; k < kFeatureDim; ++k) {
            sum -= a[i][k] * x[k];
        }
        x[i] = sum / a[i][i];
    }
    return x;
}

/*
{
  "責務": { "render_recipe": "recipe を固定キー順の JSON 文字列にする（recipe_sha256 は引数で与える）" },
  "処理": ["浮動小数は %.17g、整数は 10 進で書く"],
  "引数": { "recipe": "書き出す recipe", "sha": "recipe_sha256 に書く値" },
  "戻り値": { "json": "JSON 文字列（末尾に改行なし）" }
}
*/
std::string render_recipe(const SuccessorFeatureRecipe& recipe, const std::string& sha) {
    auto num = [](double value) {
        std::array<char, 64> buf{};
        std::snprintf(buf.data(), buf.size(), "%.17g", value);
        return std::string(buf.data());
    };
    std::string out = "{\n";
    out += "  \"schema_version\": " + std::to_string(recipe.schema_version) + ",\n";
    out += "  \"objective\": {\"terminal_reward\": \"" + recipe.objective_terminal_reward + "\", \"aux\": \"" +
           recipe.objective_aux + "\"},\n";
    out += "  \"data\": {\"source\": \"" + recipe.data_source + "\", \"episodes\": " + std::to_string(recipe.episodes) +
           ", \"seed\": " + std::to_string(recipe.seed) + "},\n";
    out += "  \"hyperparameters\": {\"gamma\": " + num(recipe.gamma) + ", \"alpha\": " + num(recipe.alpha) +
           ", \"lambda\": " + num(recipe.lambda) + ", \"steps\": " + std::to_string(recipe.steps) + "},\n";
    out += "  \"provenance\": {\"core_commit\": \"" + recipe.core_commit + "\", \"engine_commit\": \"" +
           recipe.engine_commit + "\", \"recipe_sha256\": \"" + sha + "\"}\n";
    out += "}";
    return out;
}

} // namespace

/*
{
  "責務": { "td0_update": "1 手分の TD(0) 更新を成功特徴量モデル M に適用する（#552）" },
  "処理": [
    "δ = φ + γ M φ' − M φ を作る",
    "M ← M + α δ φᵀ を適用する"
  ],
  "引数": {
    "m": "更新する M（in/out）",
    "phi": "現在の特徴量 φ",
    "phi_next": "次の特徴量 φ'",
    "hyper": "γ と α を含む設定"
  },
  "副作用": { "m": "M が更新される" },
  "エラー": { "invalid_argument": "設定が範囲外の場合" }
}
*/
void td0_update(PolicyMatrix& m, const FeatureVector& phi, const FeatureVector& phi_next,
                const TdHyperparameters& hyper) {
    check_hyper(hyper);
    const FeatureVector mp = psi_of(m, phi_next);
    const FeatureVector mf = psi_of(m, phi);
    FeatureVector delta{};
    for (std::size_t i = 0; i < kFeatureDim; ++i) {
        delta[i] = phi[i] + hyper.gamma * mp[i] - mf[i];
    }
    for (std::size_t i = 0; i < kFeatureDim; ++i) {
        for (std::size_t j = 0; j < kFeatureDim; ++j) {
            m[i][j] += hyper.alpha * delta[i] * phi[j];
        }
    }
}

/*
{
  "責務": { "estimate_reward_weights": "J(w) = Σ (z − w·ψ̄)² + λ‖w‖² を最小にする w を正規方程式で求める（#552）" },
  "処理": [
    "(Σ ψ̄ ψ̄ᵀ + λ I) w = Σ z ψ̄ を作る",
    "部分選択付きガウス消去で解く"
  ],
  "引数": {
    "samples": "標本の列。空なら零ベクトル",
    "ridge_lambda": "正則化係数 λ"
  },
  "戻り値": { "w": "推定した報酬の重み" },
  "エラー": { "invalid_argument": "λ が正でない場合" }
}
*/
FeatureVector estimate_reward_weights(const std::vector<WeightSample>& samples, double ridge_lambda) {
    if (!(ridge_lambda > 0.0)) {
        throw std::invalid_argument("ridge_lambda must be positive");
    }
    std::array<std::array<double, kFeatureDim>, kFeatureDim> gram{};
    FeatureVector rhs{};
    for (const WeightSample& sample : samples) {
        for (std::size_t i = 0; i < kFeatureDim; ++i) {
            rhs[i] += sample.z * sample.psi_bar[i];
            for (std::size_t j = 0; j < kFeatureDim; ++j) {
                gram[i][j] += sample.psi_bar[i] * sample.psi_bar[j];
            }
        }
    }
    for (std::size_t i = 0; i < kFeatureDim; ++i) {
        gram[i][i] += ridge_lambda;
    }
    return solve_3x3(gram, rhs);
}

/*
{
  "責務": { "validate_recipe": "recipe の値が仕様の範囲にあるかを検査する（#552）" },
  "処理": [
    "schema_version、objective、data_source を固定値と照らす",
    "γ、α、λ の範囲と recipe_sha256 の形式を確かめる"
  ],
  "引数": { "recipe": "検査する recipe" },
  "エラー": { "invalid_argument": "範囲外の値がある場合。メッセージに項目名を含む" }
}
*/
void validate_recipe(const SuccessorFeatureRecipe& recipe) {
    if (recipe.schema_version != 1) {
        throw std::invalid_argument("schema_version must be 1");
    }
    if (recipe.objective_terminal_reward != "terminal_reward") {
        throw std::invalid_argument("objective.terminal_reward must be terminal_reward");
    }
    if (recipe.objective_aux != "shaping_only") {
        throw std::invalid_argument("objective.aux must be shaping_only");
    }
    if (recipe.data_source != "selfplay") {
        throw std::invalid_argument("data.source must be selfplay");
    }
    check_hyper(TdHyperparameters{recipe.gamma, recipe.alpha, recipe.lambda});
    if (!recipe.recipe_sha256.empty()) {
        const bool hex64 = recipe.recipe_sha256.size() == 64 &&
                           recipe.recipe_sha256.find_first_not_of("0123456789abcdef") == std::string::npos;
        if (!hex64) {
            throw std::invalid_argument("provenance.recipe_sha256 must be 64 lowercase hex digits");
        }
    }
}

/*
{
  "責務": { "recipe_digest_input": "recipe_sha256 を求める入力の JSON 本文を返す（recipe_sha256 は空）" },
  "処理": ["validate_recipe で検査し、recipe_sha256 を空にして本文を作る"],
  "引数": { "recipe": "本文を作る recipe。recipe_sha256 の値は無視する" },
  "戻り値": { "text": "SHA-256 の入力となる JSON 本文" },
  "エラー": { "invalid_argument": "validate_recipe に失敗した場合" }
}
*/
std::string recipe_digest_input(const SuccessorFeatureRecipe& recipe) {
    SuccessorFeatureRecipe body = recipe;
    body.recipe_sha256.clear();
    validate_recipe(body);
    return render_recipe(body, "");
}

/*
{
  "責務": { "recipe_to_json": "recipe を共通 JSON 文書として書き出す（#552）" },
  "処理": ["validate_recipe で検査し、recipe_sha256 を含めて書く"],
  "引数": { "recipe": "書き出す recipe" },
  "戻り値": { "json": "整形済みの JSON 文字列（末尾に改行なし）" },
  "エラー": { "invalid_argument": "validate_recipe に失敗した場合" }
}
*/
std::string recipe_to_json(const SuccessorFeatureRecipe& recipe) {
    validate_recipe(recipe);
    return render_recipe(recipe, recipe.recipe_sha256);
}

} // namespace kadoka::shogi::successor
