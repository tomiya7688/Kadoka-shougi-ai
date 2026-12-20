#pragma once

// {
//   責務: [AI作成UI（Issue #98）の裏側として、フォルダ走査・推奨プリセット・学習テンプレート・モデル生成・Model Registry登録を1つの流れで提供する],
//   依存: [kadoka_shogi_training_parser（再帰import）, kadoka_shogi_user_model_e2e（線形モデルとmanifest互換）, kadoka_shogi_model_registry（登録）]
// }

#include "kadoka/model_registry/model_registry.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::ai_creation {

// {
//   責務: [CreationPreset: 軽量・標準などの分かりやすい学習プリセットを表す],
//   フィールド: [id: 識別子] [display_name: 表示名] [description: 画面に出す説明] [recommended: 推奨か] [epochs: 学習epoch数] [learning_rate: 学習率] [max_negatives_per_position: 局面ごとの負例の上限]
// }
struct CreationPreset {
    std::string id{};
    std::string display_name{};
    std::string description{};
    bool recommended = false;
    int epochs = 0;
    double learning_rate = 0.0;
    std::size_t max_negatives_per_position = 0;
};

// {
//   責務: [CreationTemplate: 画面に出す学習テンプレートの選択肢を表す],
//   フィールド: [id: 識別子] [display_name: 表示名] [available: 今のビルドで実行できるか] [unavailable_reason: 実行できない理由（実行できる時は空）]
// }
struct CreationTemplate {
    std::string id{};
    std::string display_name{};
    bool available = false;
    std::string unavailable_reason{};
};

// {
//   責務: [FolderScanReport: 学習データの親フォルダを走査した結果を表す],
//   フィールド: [folder: 走査したフォルダ] [format: 認識した形式（kadoka_core か none）] [games: 取り込める対局数] [trainable_positions: 学習に使える局面数] [warnings: 警告の日本語文] [errors: 失敗理由の日本語文] [usable: 学習に進めるか]
// }
struct FolderScanReport {
    std::string folder{};
    std::string format = "none";
    std::size_t games = 0;
    std::size_t trainable_positions = 0;
    std::vector<std::string> warnings{};
    std::vector<std::string> errors{};
    bool usable = false;
};

// {
//   責務: [CreationStage: モデル作成の段階を表す],
//   フィールド: [Scan: 走査] [Dataset: 学習データ作成] [Train: 学習] [Register: 登録] [Done: 完了]
// }
enum class CreationStage { Scan, Dataset, Train, Register, Done };

// {
//   責務: [CreationProgress: 進捗表示に使う1回分の通知を表す],
//   フィールド: [stage: 段階] [percent: 0から100の進み具合] [message: 画面に出すログ文]
// }
struct CreationProgress {
    CreationStage stage = CreationStage::Scan;
    int percent = 0;
    std::string message{};
};

// {
//   責務: [CreationRequest: モデル作成の依頼内容を表す],
//   フィールド: [folder: 学習データの親フォルダ] [preset_id: プリセット] [template_id: テンプレート] [model_id: 登録するモデルID（空なら既定）] [registry_dir: Model Registryの場所] [work_dir: checkpointの出力先]
// }
struct CreationRequest {
    std::filesystem::path folder{};
    std::string preset_id{};
    std::string template_id{};
    std::string model_id{};
    std::filesystem::path registry_dir{};
    std::filesystem::path work_dir{};
};

// {
//   責務: [CreationResult: モデル作成の結果を表す],
//   フィールド: [success: 成功したか] [failed_stage: 失敗した段階] [failure_reason: 失敗理由の日本語文（成功時は空）] [scan: 走査結果] [manifest: 登録したmanifest] [checkpoint: checkpointの場所] [first_loss: 最初の損失] [last_loss: 最後の損失] [match_hint: 対局へ進む時に渡すモデルIDと版]
// }
struct CreationResult {
    bool success = false;
    CreationStage failed_stage = CreationStage::Scan;
    std::string failure_reason{};
    FolderScanReport scan{};
    model_registry::ModelManifest manifest{};
    std::filesystem::path checkpoint{};
    double first_loss = 0.0;
    double last_loss = 0.0;
    std::string match_hint{};
};

using ProgressCallback = std::function<void(const CreationProgress&)>;

// {
//   責務: [stage_name: 段階の機械可読な名前を返す],
//   引数: [stage: 段階],
//   戻り値: [name: scan・dataset・train・register・done のいずれか]
// }
[[nodiscard]] std::string stage_name(CreationStage stage);

// {
//   責務: [recommended_presets: 軽量・標準のプリセットを返す],
//   戻り値: [presets: 標準が推奨になった固定順の一覧]
// }
[[nodiscard]] std::vector<CreationPreset> recommended_presets();

// {
//   責務: [available_templates: 学習テンプレートの選択肢を返す],
//   戻り値: [templates: 実行できるものを先頭に、未対応のものを理由つきで並べた一覧],
//   補足: [未対応のテンプレートは学習基盤 Issue #302 の完了後に実行できるようにする]
// }
[[nodiscard]] std::vector<CreationTemplate> available_templates();

// {
//   責務: [scan_training_folder: 親フォルダ配下のKadoka Core標準形式を走査して要約する],
//   処理: [1: RecursiveTrainingImporterで一括importする] [2: 取り込めた対局と学習に使える局面を数える] [3: 診断を日本語の理由にする],
//   引数: [root: 学習データの親フォルダ],
//   戻り値: [report: 走査結果。例外は投げず errors に理由を入れる]
// }
[[nodiscard]] FolderScanReport scan_training_folder(const std::filesystem::path& root);

// {
//   責務: [create_model: 走査から学習・登録までを通しで行う],
//   処理: [1: 走査する] [2: 学習データを作る] [3: 学習する] [4: checkpointを保存しModel Registryへ登録する],
//   引数: [request: 依頼内容] [progress: 進捗通知（空でもよい）],
//   戻り値: [result: 結果。失敗しても例外は投げず failure_reason に理由を入れる],
//   副作用: [work_dir と registry_dir にファイルを書く]
// }
[[nodiscard]] CreationResult create_model(const CreationRequest& request, const ProgressCallback& progress);

} // namespace kadoka::ai_creation
