#pragma once

// {
//   責務: [願いの大樹の配布パッケージ（metadata・木・統計・探索設定・チューニング状態・Recipe参照・評価結果）を書き出し、読み戻す],
//   依存: [kadoka_shogi_tree_training の TreeTrainingBaseModel と source_stats、kadoka_shogi_pure_tree]
// }

#include "kadoka/tree_training/tree_training_base.hpp"

#include <filesystem>
#include <string>

namespace kadoka::tree_training {

// {
//   責務: [kNegaiNoTaijuModelId: 願いの大樹の推奨 model_id を与える],
//   補足: [Issue #197 で固定された識別子]
// }
inline constexpr std::string_view kNegaiNoTaijuModelId = "kadoka.shogi.negai_no_taiju";

// {
//   責務: [NegaiPackageSpec: パッケージに書き込む、学習と探索設定の参照情報を保持する],
//   フィールド: [recipe_id: 使用した Recipe の識別子（#14）] [recipe_json: Recipe 全体の JSON（serialize_training_recipe の出力。必須。#197）] [uct_exploration: UCT の探索係数 c] [puct_exploration: PUCT の探索係数 c] [self_play_config_hash: 自己対局の設定ハッシュ（無ければ空）] [tuning_state_json: 自動チューニングの状態 JSON（空なら「未実行」）] [evaluation_json: 評価結果 JSON（空なら「未評価」）]
// }
struct NegaiPackageSpec {
    std::string recipe_id{};
    std::string recipe_json{};
    double uct_exploration{1.0};
    double puct_exploration{1.0};
    std::string self_play_config_hash{};
    std::string tuning_state_json{};
    std::string evaluation_json{};
};

// {
//   責務: [write_negai_package: モデルと設定を、配布パッケージのディレクトリへ書き出す],
//   処理: [1: 探索係数を検証する] [2: recipe_json を Recipe として検証し、木が学習に使った dataset が Recipe に含まれることを確かめる] [3: ディレクトリを作る] [4: tree.dat と source_stats.dat を保存形式で書く] [5: metadata・探索設定・チューニング状態・Recipe 全体・評価結果を JSON で書く],
//   引数: [directory: 出力先ディレクトリ] [model: 書き出すモデル] [spec: 参照情報],
//   戻り値: [なし],
//   副作用: [ディレクトリとファイルを作る・上書きする],
//   エラー: [探索係数が負または非有限なら invalid_argument。recipe_json が空・不正、または学習に使った dataset が Recipe に無いと invalid_argument。入出力失敗は runtime_error]
// }
void write_negai_package(const std::filesystem::path& directory, const TreeTrainingBaseModel& model,
                         const NegaiPackageSpec& spec);

// {
//   責務: [load_negai_model: 配布パッケージの tree.dat と source_stats.dat から、保存した状態のモデルを復元する],
//   処理: [1: tree.dat を Pure Tree として読む] [2: source_stats.dat を統計表として読む] [3: モデルへ復元する],
//   引数: [directory: パッケージのディレクトリ],
//   戻り値: [model: 復元したモデル],
//   副作用: [なし],
//   エラー: [ファイルが無い・形式が不正なら例外]
// }
[[nodiscard]] TreeTrainingBaseModel load_negai_model(const std::filesystem::path& directory);

} // namespace kadoka::tree_training
