#include "kadoka/ai_creation/ai_creation.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/training/parser.hpp"
#include "kadoka/training/recursive_importer.hpp"
#include "kadoka/training/reference_trainer.hpp"
#include "kadoka/user_model_e2e/linear_model_engine.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>
#include <utility>

namespace kadoka::ai_creation {

namespace {

namespace fs = std::filesystem;
namespace parsing = kadoka::shogi::training;

// 学習テンプレートの識別子（実行できる唯一の線形モデル）。
constexpr const char* kLinearTemplateId = "linear_move_scorer_v1";
// checkpoint互換判定の識別子。user_model_e2e の load_registered_engine と同じ値にする。
constexpr const char* kConfigHash = "user-model-e2e-v1";
constexpr const char* kDatasetVersion = "move-targets-v1";
constexpr const char* kCheckpointFileName = "user_model.ckpt";
constexpr const char* kCheckpointFormat = "kadoka.checkpoint.v1";
constexpr const char* kDefaultModelId = "kadoka.user.model";
constexpr std::uint64_t kSeed = 7;

// {
//   責務: [accepted_move: 1局面の記録から、受理された指し手を取り出す],
//   引数: [record: 取り込んだ1局面],
//   戻り値: [move: 受理された最初の指し手。無ければ空]
// }
std::optional<kadoka::shogi::Move> accepted_move(const parsing::ParsedRecord& record) {
    for (const parsing::ParsedEvent& event : record.events) {
        if (event.type != parsing::ParsedEventType::Action || !event.action || !event.action->move) {
            continue;
        }
        if (event.result && event.result->status != shogi::runtime::ActionResultStatus::Accepted) {
            continue;
        }
        return event.action->move;
    }
    return std::nullopt;
}

// {
//   責務: [CountingSink: 取り込んだ対局・局面を数えるだけのsink],
//   フィールド: [positions: 受理された指し手を持つ局面数] [errors: 取り込みエラー数]
// }
class CountingSink final : public parsing::ParsedRecordSink {
  public:
    void on_record(parsing::ParsedRecord record) override {
        if (accepted_move(record)) {
            ++positions;
        }
    }
    void on_error(parsing::ParseError) override {
        ++errors;
    }

    std::size_t positions = 0;
    std::size_t errors = 0;
};

// {
//   責務: [diagnostic_text: 取り込み診断を、画面に出す日本語の理由にする],
//   引数: [diagnostic: 診断],
//   戻り値: [text: 理由の日本語文（パス付き）]
// }
std::string diagnostic_text(const parsing::ImportDiagnostic& diagnostic) {
    std::string head;
    switch (diagnostic.code) {
    case parsing::ImportDiagnosticCode::RootNotFound:
        head = "フォルダが見つかりません";
        break;
    case parsing::ImportDiagnosticCode::RootNotDirectory:
        head = "選んだ場所はフォルダではありません";
        break;
    case parsing::ImportDiagnosticCode::ScanFailed:
        head = "フォルダを走査できませんでした";
        break;
    case parsing::ImportDiagnosticCode::FileOpenFailed:
        head = "ファイルを開けませんでした";
        break;
    case parsing::ImportDiagnosticCode::UnsupportedFile:
        head = "Kadoka Core標準形式として認識できないため読み飛ばしました";
        break;
    case parsing::ImportDiagnosticCode::MalformedCoreCandidate:
        head = "Kadoka Core標準形式ですが内容が壊れています";
        break;
    case parsing::ImportDiagnosticCode::MissingPair:
        head = "BoardStateとGameAuxの片方しかないため読み込めません";
        break;
    case parsing::ImportDiagnosticCode::DuplicateRole:
        head = "同じ対局に同じ種類のファイルが複数あります";
        break;
    case parsing::ImportDiagnosticCode::DuplicateGameId:
        head = "同じ対局IDが複数のフォルダにあります";
        break;
    case parsing::ImportDiagnosticCode::MissingParser:
        head = "対応するParserがありません";
        break;
    case parsing::ImportDiagnosticCode::ParserFailed:
        head = "読み込み中にParserが失敗しました";
        break;
    }
    return diagnostic.path.empty() ? head : head + "（" + diagnostic.path + "）";
}

// {
//   責務: [fill_report: 取り込み結果を走査結果へ写す],
//   引数: [report: 書き込み先] [summary: 取り込みの要約] [positions: 学習に使える局面数],
//   戻り値: []
// }
void fill_report(FolderScanReport& report, const parsing::ImportSummary& summary, const std::size_t positions) {
    report.games = summary.imported_games;
    report.trainable_positions = positions;
    for (const parsing::ImportDiagnostic& diagnostic : summary.diagnostics) {
        const std::string text = diagnostic_text(diagnostic);
        if (diagnostic.severity == parsing::ImportDiagnosticSeverity::Error) {
            report.errors.push_back(text);
        } else {
            report.warnings.push_back(text);
        }
    }
    if (report.games > 0) {
        report.format = "kadoka_core";
    }
    if (report.games == 0 && report.errors.empty()) {
        report.errors.push_back("Kadoka Core標準形式（BoardState JSONLとGameAux JSONL）の対局が見つかりませんでした。"
                                "学習データの親フォルダを選び直してください。");
    }
    if (report.games > 0 && positions == 0) {
        report.errors.push_back("対局は読めましたが、学習に使える指し手がありません。");
    }
    report.usable = report.games > 0 && positions > 0;
}

// {
//   責務: [notify: 進捗通知を、コールバックがある時だけ送る],
//   引数: [progress: コールバック] [stage: 段階] [percent: 進み具合] [message: ログ文],
//   戻り値: []
// }
void notify(const ProgressCallback& progress, const CreationStage stage, const int percent, std::string message) {
    if (progress) {
        progress(CreationProgress{stage, percent, std::move(message)});
    }
}

// {
//   責務: [fail: 失敗結果を作って返す],
//   引数: [result: 結果（走査結果を保持したもの）] [stage: 失敗した段階] [reason: 理由],
//   戻り値: [result: 失敗を書き込んだ結果]
// }
CreationResult fail(CreationResult result, const CreationStage stage, std::string reason) {
    result.success = false;
    result.failed_stage = stage;
    result.failure_reason = std::move(reason);
    return result;
}

// {
//   責務: [valid_model_id: モデルIDがRegistryの許可文字だけか確かめる],
//   引数: [id: モデルID],
//   戻り値: [ok: 使えるならtrue]
// }
bool valid_model_id(const std::string& id) {
    if (id.empty() || id.size() > 100 || id.find("..") != std::string::npos) {
        return false;
    }
    return std::all_of(id.begin(), id.end(),
                       [](const char c) {
                           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                                  c == '.' || c == '_' || c == '-';
                       }) &&
           id.front() != '.' && id.front() != '_' && id.front() != '-';
}

// {
//   責務: [read_bytes: ファイルを丸ごと読む],
//   引数: [path: ファイル],
//   戻り値: [bytes: 中身]
// }
std::string read_bytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

// {
//   責務: [build_examples: 取り込んだ局面から、指した手を正例・他の合法手を負例にした学習データを作る],
//   処理: [1: 局面ごとに合法手を列挙する] [2: 指した手を目標1にする] [3: 他の合法手を等間隔に最大件数まで目標0にする],
//   引数: [records: 取り込んだ局面] [max_negatives: 局面ごとの負例の上限],
//   戻り値: [data: 学習データ。局面が不正な場合は読み飛ばした数を skipped へ]
// }
std::vector<training::TrainingExample> build_examples(const std::vector<parsing::ParsedRecord>& records,
                                                      const std::size_t max_negatives, std::size_t& skipped) {
    std::vector<training::TrainingExample> data;
    for (const parsing::ParsedRecord& record : records) {
        const std::optional<shogi::Move> played = accepted_move(record);
        if (!played) {
            continue;
        }
        try {
            const shogi::Position position = shogi::Position::from_sfen(record.sfen);
            const std::string played_usi = shogi::move_to_usi(*played);
            std::vector<shogi::Move> others;
            for (const shogi::Move& legal : shogi::generate_legal_moves(position)) {
                if (shogi::move_to_usi(legal) != played_usi) {
                    others.push_back(legal);
                }
            }
            data.push_back({user_model_e2e::move_features(position, *played), 1.0});
            const std::size_t take = std::min(max_negatives, others.size());
            for (std::size_t index = 0; index < take; ++index) {
                // 等間隔に選び、同じ入力から同じ学習データを得る。
                const std::size_t pick = index * others.size() / take;
                data.push_back({user_model_e2e::move_features(position, others[pick]), 0.0});
            }
        } catch (const std::exception&) {
            ++skipped;
        }
    }
    return data;
}

} // namespace

// {
//   責務: [stage_name: 段階の機械可読な名前を返す],
//   引数: [stage: 段階],
//   戻り値: [name: 段階名]
// }
std::string stage_name(const CreationStage stage) {
    switch (stage) {
    case CreationStage::Scan:
        return "scan";
    case CreationStage::Dataset:
        return "dataset";
    case CreationStage::Train:
        return "train";
    case CreationStage::Register:
        return "register";
    case CreationStage::Done:
        return "done";
    }
    return "scan";
}

// {
//   責務: [recommended_presets: 軽量・標準のプリセットを返す],
//   戻り値: [presets: 固定順の一覧]
// }
std::vector<CreationPreset> recommended_presets() {
    return {
        {"light", "軽量", "短時間で試せます。小さなデータや動作確認に向きます。", false, 10, 0.05, 4}, // 仮の値（#98）
        {"standard", "標準", "迷ったらこれです。学習時間と精度のバランスを取ります。", true, 40, 0.05,
         16}, // 仮の値（#98）
    };
}

// {
//   責務: [available_templates: 学習テンプレートの選択肢を返す],
//   戻り値: [templates: 一覧]
// }
std::vector<CreationTemplate> available_templates() {
    // 未対応のテンプレートは学習基盤 Issue #302 の完了後に実行できるようにする。
    const std::string pending = "ニューラルネット学習基盤（Issue #302）の完了後に使えます。";
    return {
        {kLinearTemplateId, "線形の指し手評価（基本）", true, ""},
        {"supervised_policy", "教師あり方策学習", false, pending},
        {"policy_value_baseline", "Policy-Value基準学習", false, pending},
    };
}

// {
//   責務: [scan_training_folder: 親フォルダ配下のKadoka Core標準形式を走査して要約する],
//   引数: [root: 親フォルダ],
//   戻り値: [report: 走査結果]
// }
FolderScanReport scan_training_folder(const fs::path& root) {
    FolderScanReport report;
    report.folder = root.string();
    try {
        const parsing::ParserRegistry registry = parsing::make_reference_parser_registry();
        const parsing::RecursiveTrainingImporter importer{registry};
        CountingSink sink;
        const parsing::ImportSummary summary = importer.import_folder(root, sink);
        fill_report(report, summary, sink.positions);
    } catch (const std::exception& exc) {
        report.errors.push_back(std::string("フォルダの走査中に予期しない失敗が起きました: ") + exc.what());
        report.usable = false;
    }
    return report;
}

// {
//   責務: [create_model: 走査から学習・登録までを通しで行う],
//   引数: [request: 依頼内容] [progress: 進捗通知],
//   戻り値: [result: 結果]
// }
CreationResult create_model(const CreationRequest& request, const ProgressCallback& progress) {
    CreationResult result;
    // 0. 入力の検査。プリセットとテンプレートは選択肢にあるものだけ許す。
    const std::vector<CreationPreset> presets = recommended_presets();
    const auto preset = std::find_if(presets.begin(), presets.end(),
                                     [&](const CreationPreset& p) { return p.id == request.preset_id; });
    if (preset == presets.end()) {
        return fail(result, CreationStage::Scan, "プリセット「" + request.preset_id + "」は選べません。");
    }
    const std::vector<CreationTemplate> templates = available_templates();
    const auto chosen = std::find_if(templates.begin(), templates.end(),
                                     [&](const CreationTemplate& t) { return t.id == request.template_id; });
    if (chosen == templates.end()) {
        return fail(result, CreationStage::Scan, "学習テンプレート「" + request.template_id + "」は選べません。");
    }
    if (!chosen->available) {
        return fail(result, CreationStage::Scan,
                    "学習テンプレート「" + chosen->display_name + "」は今は使えません。" + chosen->unavailable_reason);
    }
    const std::string model_id = request.model_id.empty() ? kDefaultModelId : request.model_id;
    if (!valid_model_id(model_id)) {
        return fail(result, CreationStage::Scan,
                    "モデルIDには英数字と . _ - だけを使ってください（先頭は英数字、100文字以内）。");
    }

    // 1. 一括importする。読み込んだ局面は学習データ作成まで保持する。
    notify(progress, CreationStage::Scan, 5, "フォルダを走査しています: " + request.folder.string());
    parsing::CollectingParsedRecordSink sink;
    try {
        const parsing::ParserRegistry registry = parsing::make_reference_parser_registry();
        const parsing::RecursiveTrainingImporter importer{registry};
        const parsing::ImportSummary summary = importer.import_folder(request.folder, sink);
        std::size_t positions = 0;
        for (const parsing::ParsedRecord& record : sink.records()) {
            positions += accepted_move(record) ? 1 : 0;
        }
        result.scan.folder = request.folder.string();
        fill_report(result.scan, summary, positions);
    } catch (const std::exception& exc) {
        return fail(result, CreationStage::Scan, std::string("フォルダの走査中に失敗しました: ") + exc.what());
    }
    if (!result.scan.usable) {
        const std::string reason =
            result.scan.errors.empty() ? "学習できるデータがありません。" : result.scan.errors.front();
        return fail(result, CreationStage::Scan, reason);
    }
    notify(progress, CreationStage::Scan, 20,
           std::to_string(result.scan.games) + " 局・" + std::to_string(result.scan.trainable_positions) +
               " 局面を読み込みました。");

    // 2. 学習データを作る。
    notify(progress, CreationStage::Dataset, 25, "学習データを作っています。");
    std::size_t skipped = 0;
    const std::vector<training::TrainingExample> data =
        build_examples(sink.records(), preset->max_negatives_per_position, skipped);
    if (data.empty()) {
        return fail(result, CreationStage::Dataset, "局面を読み取れず、学習データを作れませんでした。");
    }
    notify(progress, CreationStage::Dataset, 35,
           std::to_string(data.size()) + " 件の学習例を作りました（読み飛ばした局面 " + std::to_string(skipped) +
               "）。");

    // 3. 学習する。
    training::ReferenceTrainerConfig config;
    config.feature_count = user_model_e2e::kMoveFeatureCount;
    config.learning_rate = preset->learning_rate;
    config.seed = kSeed;
    config.config_hash = kConfigHash;
    config.dataset_version = kDatasetVersion;
    double first_loss = 0.0;
    double last_loss = 0.0;
    fs::path checkpoint;
    std::string artifact_hash;
    try {
        training::LinearSgdTrainer trainer(config);
        for (int epoch = 0; epoch < preset->epochs; ++epoch) {
            last_loss = trainer.train_epoch(data);
            if (epoch == 0) {
                first_loss = last_loss;
            }
            notify(progress, CreationStage::Train, 35 + (epoch + 1) * 50 / preset->epochs,
                   "epoch " + std::to_string(epoch + 1) + "/" + std::to_string(preset->epochs) + " 損失 " +
                       std::to_string(last_loss));
        }
        if (!std::isfinite(last_loss) || last_loss > first_loss) {
            return fail(result, CreationStage::Train,
                        "学習の損失が下がりませんでした。データを増やすか、別のプリセットを試してください。");
        }
        // 4. checkpointを保存する。
        fs::create_directories(request.work_dir);
        checkpoint = request.work_dir / kCheckpointFileName;
        fs::remove(checkpoint);
        training::save_checkpoint(checkpoint, trainer.save_state({{"loss", last_loss}}));
        artifact_hash = dataset::sha256_hex(read_bytes(checkpoint));
    } catch (const std::exception& exc) {
        return fail(result, CreationStage::Train, std::string("学習中に失敗しました: ") + exc.what());
    }

    // 5. Model Registryへ登録する。版は未使用の最小の 1.0.N にする。
    notify(progress, CreationStage::Register, 90, "Model Registryへ登録しています。");
    try {
        fs::create_directories(request.registry_dir);
        model_registry::LocalModelRegistry registry(request.registry_dir);
        int serial = 0;
        while (registry.get(model_id, "1.0." + std::to_string(serial))) {
            ++serial;
        }
        model_registry::ModelManifest manifest;
        manifest.model_id = model_id;
        manifest.model_version = "1.0." + std::to_string(serial);
        manifest.model_type = "linear_move_scorer";
        manifest.artifact_format = kCheckpointFormat;
        manifest.artifact_format_version = 1;
        manifest.api_version = 1;
        manifest.artifact_sha256 = artifact_hash;
        manifest.source_kind = "user_trained";
        manifest.source_reference = "ai_creation:" + request.folder.generic_string();
        manifest.license = "CC0-1.0";
        manifest.runtime_id = "kadoka.linear_move_scorer.cpu";
        manifest.min_memory_mb = 1;
        manifest.min_threads = 1;
        registry.add(manifest);
        result.manifest = manifest;
    } catch (const std::exception& exc) {
        return fail(result, CreationStage::Register,
                    std::string("Model Registryへ登録できませんでした: ") + exc.what());
    }
    result.success = true;
    result.failed_stage = CreationStage::Done;
    result.checkpoint = checkpoint;
    result.first_loss = first_loss;
    result.last_loss = last_loss;
    result.match_hint = result.manifest.model_id + "@" + result.manifest.model_version;
    notify(progress, CreationStage::Done, 100, "モデルを登録しました: " + result.match_hint);
    return result;
}

} // namespace kadoka::ai_creation
