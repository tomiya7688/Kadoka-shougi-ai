#pragma once

#include "kadoka/successor/sf_gpi_engine.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::successor {

/*
{
  "責務": { "TdHyperparameters": "TD(0) の割引率・学習率と、w 推定の正則化係数を保持する" },
  "フィールド": {
    "gamma": "割引率 γ。既定 0.9（#552 の暫定値）",
    "alpha": "学習率 α。既定 0.01（#552 の暫定値）",
    "ridge_lambda": "w 推定の正則化係数 λ。既定 0.1（#552 の暫定値）。正でなければならない"
  },
  "補足": ["数値は #552 の暫定値。学習や実測の後に決め直す"]
}
*/
struct TdHyperparameters {
    double gamma{0.9};
    double alpha{0.01};
    double ridge_lambda{0.1};
};

/*
{
  "責務": { "WeightSample": "報酬の重み w を推定する 1 件の標本（自己対局 1 局分）を保持する" },
  "フィールド": {
    "psi_bar": "局の φ の平均（根の手番から見た特徴量の平均）。J(w) の ψ̄ に当たる",
    "z": "勝敗報酬。根の手番側の勝ちが +1、引き分けが 0、負けが −1（#552）"
  }
}
*/
struct WeightSample {
    FeatureVector psi_bar{};
    double z{0.0};
};

/*
{
  "責務": { "td0_update": "1 手分の TD(0) 更新を成功特徴量モデル M に適用する（#552）" },
  "処理": [
    "δ = φ + γ M φ' − M φ を作る（φ は現在の特徴量、φ' は次の特徴量）",
    "M ← M + α δ φᵀ を適用する"
  ],
  "引数": {
    "m": "更新する policy の成功特徴量モデル M（in/out）",
    "phi": "現在の特徴量 φ",
    "phi_next": "次の特徴量 φ'。終端の後は零ベクトルを渡す",
    "hyper": "γ と α を含む学習の設定"
  },
  "副作用": { "m": "M が更新される" },
  "エラー": { "invalid_argument": "α が正でない、または γ が [0, 1) の外にある場合" },
  "補足": ["定数の φ を与えると M φ は φ/(1−γ) に収束する。試験で確かめる"]
}
*/
void td0_update(PolicyMatrix& m, const FeatureVector& phi, const FeatureVector& phi_next,
                const TdHyperparameters& hyper);

/*
{
  "責務": { "estimate_reward_weights": "J(w) = Σ (z − w·ψ̄)² + λ‖w‖² を最小にする w を正規方程式で求める（#552）" },
  "処理": [
    "(Σ ψ̄ ψ̄ᵀ + λ I) w = Σ z ψ̄ を作る",
    "部分選択付きガウス消去で 3 元の連立方程式を解く"
  ],
  "引数": {
    "samples": "自己対局から作った標本の列。空なら w は零ベクトル",
    "ridge_lambda": "正則化係数 λ。正でなければならない"
  },
  "戻り値": { "w": "推定した報酬の重み" },
  "エラー": { "invalid_argument": "λ が正でない場合" }
}
*/
[[nodiscard]] FeatureVector estimate_reward_weights(const std::vector<WeightSample>& samples, double ridge_lambda);

/*
{
  "責務": { "SuccessorFeatureRecipe": "学習 recipe の内容を保持する（共通 JSON 文書の形式。#552）" },
  "フィールド": {
    "schema_version": "文書の版。1 のみ受け付ける",
    "objective_terminal_reward": "主目的の名前。固定値 terminal_reward",
    "objective_aux": "補助報酬の扱い。固定値 shaping_only（w の初期化と正則化だけに使う）",
    "data_source": "データの出所。固定値 selfplay",
    "episodes": "自己対局の局数",
    "seed": "学習の固定 seed。必ず持つ",
    "gamma": "割引率 γ",
    "alpha": "学習率 α",
    "lambda": "w 推定の正則化係数 λ",
    "steps": "TD 更新の総ステップ数",
    "core_commit": "Core の commit（provenance）",
    "engine_commit": "Engine の commit（provenance）",
    "recipe_sha256": "本文の SHA-256（小文字16進64桁）。計算は recipe_digest_input を入力とする"
  }
}
*/
struct SuccessorFeatureRecipe {
    int schema_version{1};
    std::string objective_terminal_reward{"terminal_reward"};
    std::string objective_aux{"shaping_only"};
    std::string data_source{"selfplay"};
    std::size_t episodes{0};
    std::uint64_t seed{0};
    double gamma{0.9};
    double alpha{0.01};
    double lambda{0.1};
    std::size_t steps{0};
    std::string core_commit{};
    std::string engine_commit{};
    std::string recipe_sha256{};
};

/*
{
  "責務": { "validate_recipe": "recipe の値が仕様の範囲にあるかを検査する（#552）" },
  "処理": [
    "schema_version は 1、objective と data_source は固定値であることを確かめる",
    "γ は [0, 1)、α と λ は正であることを確かめる",
    "recipe_sha256 は空、または小文字16進64桁であることを確かめる"
  ],
  "引数": { "recipe": "検査する recipe" },
  "エラー": { "invalid_argument": "範囲外の値がある場合。メッセージに項目名を含む" }
}
*/
void validate_recipe(const SuccessorFeatureRecipe& recipe);

/*
{
  "責務": { "recipe_digest_input": "recipe_sha256 を求める入力の文字列を返す（recipe_sha256 を空にした正規の JSON 本文）" },
  "処理": ["キー順を固定して JSON 文字列を作る。浮動小数は %.17g で書く"],
  "引数": { "recipe": "本文を作る recipe。recipe_sha256 の値は無視する" },
  "戻り値": { "text": "SHA-256 の入力となる JSON 本文" },
  "エラー": { "invalid_argument": "validate_recipe に失敗した場合" },
  "補足": ["SHA-256 の計算は dataset_registry の sha256_hex に依存する（#552）。本モジュールは計算せず、呼び出し側が与える"]
}
*/
[[nodiscard]] std::string recipe_digest_input(const SuccessorFeatureRecipe& recipe);

/*
{
  "責務": { "recipe_to_json": "recipe を共通 JSON 文書として書き出す（#552）" },
  "処理": [
    "validate_recipe で検査し、キー順を固定して書く",
    "provenance の recipe_sha256 も含める"
  ],
  "引数": { "recipe": "書き出す recipe" },
  "戻り値": { "json": "整形済みの JSON 文字列（末尾に改行なし）" },
  "エラー": { "invalid_argument": "validate_recipe に失敗した場合" }
}
*/
[[nodiscard]] std::string recipe_to_json(const SuccessorFeatureRecipe& recipe);

} // namespace kadoka::shogi::successor
