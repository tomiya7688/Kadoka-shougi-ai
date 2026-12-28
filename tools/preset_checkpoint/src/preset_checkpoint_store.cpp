#include "kadoka/preset_checkpoint/preset_checkpoint_store.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::preset_checkpoint {
namespace {

using kadoka::shogi::ai_package::LearningMode;
using kadoka::shogi::ai_package::PresetManifest;

// Preset記録のschema名と版。ファイルの形式を変えるときはここを上げる。
constexpr std::string_view kRecordSchema = "kadoka.preset_record";
constexpr std::uint64_t kRecordSchemaVersion = 1;

// {
//   責務: [origin_name: 出自を記録用の文字列へ変換する],
//   引数: [origin: 出自],
//   戻り値: [string_view: official・official_reference・userのいずれか]
// }
std::string_view origin_name(PresetOrigin origin) {
    switch (origin) {
    case PresetOrigin::official:
        return "official";
    case PresetOrigin::official_reference:
        return "official_reference";
    case PresetOrigin::user:
        return "user";
    }
    return "user";
}

// {
//   責務: [parse_origin: 記録の文字列を出自へ変換する],
//   引数: [text: 記録上の出自の文字列],
//   戻り値: [optional<PresetOrigin>: 対応する出自、未知の値なら空]
// }
std::optional<PresetOrigin> parse_origin(std::string_view text) {
    if (text == "official")
        return PresetOrigin::official;
    if (text == "official_reference")
        return PresetOrigin::official_reference;
    if (text == "user")
        return PresetOrigin::user;
    return std::nullopt;
}

// {
//   責務: [is_valid_name: ID（ai_idなど）がファイル名に安全な文字だけで空でないかを検査する],
//   引数: [text: 検査する文字列],
//   戻り値: [bool: 英小文字・数字・ハイフン・アンダースコアのみで空でなければtrue]
// }
bool is_valid_name(std::string_view text) {
    if (text.empty())
        return false;
    return std::all_of(text.begin(), text.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; });
}

// {
//   責務: [json_escape: 文字列をJSONの文字列リテラルの中身へ変換する],
//   引数: [value: 変換する文字列],
//   戻り値: [string: エスケープ済みの文字列（前後の引用符は含まない）]
// }
std::string json_escape(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const char c : value) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                constexpr char kHex[] = "0123456789abcdef";
                out += "\\u00";
                out += kHex[(static_cast<unsigned char>(c) >> 4) & 0xF];
                out += kHex[static_cast<unsigned char>(c) & 0xF];
            } else {
                out += c;
            }
            break;
        }
    }
    return out;
}

// {
//   責務: [encode_record: Preset記録をJSON文字列へ符号化する],
//   引数: [record: 記録する内容],
//   戻り値: [string: 1行のJSON（末尾の改行を含む）]
// }
std::string encode_record(const PresetRecord& record) {
    std::string out = "{\"schema\":\"";
    out += kRecordSchema;
    out += "\",\"schema_version\":" + std::to_string(kRecordSchemaVersion);
    out += ",\"preset_id\":\"" + json_escape(record.preset_id) + "\"";
    out += ",\"preset_version\":\"" + json_escape(record.preset_version) + "\"";
    out += ",\"config_hash\":\"" + json_escape(record.config_hash) + "\"";
    out += ",\"origin\":\"";
    out += origin_name(record.origin);
    out += "\",\"lineage\":" + std::to_string(record.lineage) + "}\n";
    return out;
}

// {
//   責務: [find_string: JSONオブジェクトから文字列項目を取り出す],
//   引数: [object: 親のJSONオブジェクト] [key: 項目名] [path: 例外表示用の場所],
//   戻り値: [string: 文字列項目の値]
//   エラー: [項目が無い、または文字列でない場合はPresetCheckpointError（invalid_record）]
// }
std::string find_string(const json::Node& object, std::string_view key, const std::string& path) {
    const json::Node* node = object.find(key);
    if (node == nullptr || node->kind != json::Kind::String)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                    "Preset記録の項目が文字列ではありません: " + path + "." + std::string(key));
    return node->text;
}

// {
//   責務: [decode_record: JSON文字列をPreset記録へ復元し、schemaと版を検査する],
//   引数: [text: 読み込んだファイルの内容],
//   戻り値: [PresetRecord: 復元した記録]
//   エラー: [構文・schema・版・項目が不正な場合はPresetCheckpointError（invalid_record）]
// }
PresetRecord decode_record(const std::string& text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const json::ParseError& error) {
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                    "Preset記録のJSON構文が不正です: " + error.message());
    }
    if (root.kind != json::Kind::Object)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                    "Preset記録はobjectである必要があります");

    const json::Node* schema = root.find("schema");
    if (schema == nullptr || schema->kind != json::Kind::String || schema->text != kRecordSchema)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record, "Preset記録のschemaが未対応です");

    const json::Node* version = root.find("schema_version");
    if (version == nullptr || version->kind != json::Kind::Number || version->text != "1")
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                    "Preset記録のschema_versionが未対応です");

    PresetRecord record;
    record.preset_id = find_string(root, "preset_id", "$");
    record.preset_version = find_string(root, "preset_version", "$");
    record.config_hash = find_string(root, "config_hash", "$");

    const auto origin = parse_origin(find_string(root, "origin", "$"));
    if (!origin)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record, "Preset記録のoriginが未知の値です");
    record.origin = *origin;

    const json::Node* lineage = root.find("lineage");
    if (lineage == nullptr || lineage->kind != json::Kind::Number)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                    "Preset記録のlineageが数値ではありません");
    const std::string& lineage_text = lineage->text;
    const auto [end, error] =
        std::from_chars(lineage_text.data(), lineage_text.data() + lineage_text.size(), record.lineage);
    if (error != std::errc{} || end != lineage_text.data() + lineage_text.size() || record.lineage == 0)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                    "Preset記録のlineageは1以上の整数である必要があります");
    return record;
}

// {
//   責務: [read_record: 記録ファイルを読み、Preset記録へ復元する],
//   引数: [path: 記録ファイルのpath],
//   戻り値: [PresetRecord: 復元した記録]
//   エラー: [読込に失敗、または内容が不正な場合はPresetCheckpointError（invalid_record）]
// }
PresetRecord read_record(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                    "Preset記録を読めません: " + path.string());
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return decode_record(buffer.str());
}

// {
//   責務: [write_record: Preset記録を一時fileへ書いてから正式な名前へ差し替える],
//   引数: [path: 記録ファイルのpath] [record: 書く内容],
//   戻り値: [],
//   エラー: [書込みまたはrename失敗時はfilesystem_errorまたはruntime_error]
//   副作用: [同じdirectoryに一時fileを作り、成功時にpathへ置き換える]
// }
void write_record(const std::filesystem::path& path, const PresetRecord& record) {
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output)
            throw std::runtime_error("Preset記録を書けません: " + temporary.string());
        output << encode_record(record);
        output.flush();
        if (!output)
            throw std::runtime_error("Preset記録の書込みに失敗しました: " + temporary.string());
    }
    std::filesystem::rename(temporary, path);
}

// {
//   責務: [is_under: pathが基準directory以下にあるかを、成分単位で判定する],
//   引数: [base: 基準directory] [target: 検査するpath],
//   戻り値: [bool: targetがbaseと同じか、その配下ならtrue]
// }
bool is_under(const std::filesystem::path& base, const std::filesystem::path& target) {
    const auto mismatch = std::mismatch(base.begin(), base.end(), target.begin(), target.end());
    return mismatch.first == base.end();
}

} // namespace

// {
//   責務: [PresetCheckpointStore: manifestと出自から保存先を決め、系統のdirectoryを準備する],
//   処理: [1: manifestを検証する] [2: root・config_hash・lineage・ai_idと出自の組合せを検査する]
//         [3: 系統のdirectoryと名前空間を決めてCheckpointManagerを作る],
//   引数: [root: checkpoint置き場の根] [manifest: Preset manifest] [config_hash: 学習設定のhash]
//         [origin: 出自] [ai_id: 公式AIのID] [lineage: 系統番号],
//   戻り値: [],
//   エラー: [不正な引数や出自とai_idの組合せはPresetCheckpointError]
// }
PresetCheckpointStore::PresetCheckpointStore(std::filesystem::path root, const PresetManifest& manifest,
                                             std::string config_hash, PresetOrigin origin, std::string ai_id,
                                             std::uint64_t lineage)
    : root_(std::move(root)), ai_id_(std::move(ai_id)),
      identity_{manifest.id, manifest.version, std::move(config_hash), origin, lineage}, learning_(manifest.learning) {
    const auto issues = kadoka::shogi::ai_package::validate_preset_manifest(manifest);
    if (!issues.empty())
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_argument,
                                    "Preset manifestが不正です: " + issues.front().message);
    if (root_.empty())
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_argument, "checkpointの置き場が空です");
    if (identity_.config_hash.empty())
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_argument, "config_hashが空です");
    if (identity_.lineage == 0)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_argument, "lineageは1以上である必要があります");

    // 公式AIのIDは、officialの時だけ必要とする。利用者のPresetが公式AIのIDを指定すると、official/ への書込みになるため拒否する。
    if (identity_.origin == PresetOrigin::official) {
        if (!is_valid_name(ai_id_))
            throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_argument,
                                        "公式AIのIDが不正です（英小文字・数字・ハイフン・アンダースコアのみ）");
    } else if (!ai_id_.empty()) {
        throw PresetCheckpointError(PresetCheckpointErrorCode::namespace_violation,
                                    "official 以外の Preset は official/ 配下へ書けません");
    }

    open_lineage(identity_);
}

// {
//   責務: [save: 学習が1回以上進んだcheckpointと、付随するPreset記録を保存する],
//   処理: [1: learningがtrainableか検査する] [2: trained_stepsが1以上か検査する]
//         [3: state.training_config_hashが記録のconfig_hashと一致するか検査する]
//         [4: 構築後に保存先が名前空間の外へ差し替えられていないかensure_namespaceで検査する]
//         [5: Preset記録を書く] [6: CheckpointManager::save_latestでcheckpointを保存する],
//   引数: [state: 保存する学習状態] [trained_steps: これまでに学習が進んだステップ数],
//   戻り値: [path: 作成したcheckpoint],
//   エラー: [learningがnone・fixedならlearning_disabled] [trained_steps=0ならuntrained_save]
//           [config_hash不一致はinvalid_argument] [保存先が名前空間外ならnamespace_violation]
// }
std::filesystem::path PresetCheckpointStore::save(const kadoka::training::CheckpointState& state,
                                                  std::uint64_t trained_steps) {
    if (learning_ != LearningMode::trainable)
        throw PresetCheckpointError(PresetCheckpointErrorCode::learning_disabled,
                                    "learningがtrainableでないPresetは保存できません");
    if (trained_steps == 0)
        throw PresetCheckpointError(PresetCheckpointErrorCode::untrained_save,
                                    "学習が1回も進んでいない状態は保存できません");
    if (state.training_config_hash != identity_.config_hash)
        throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_argument,
                                    "checkpointのtraining_config_hashがPresetのconfig_hashと一致しません");

    // 構築後にsymlinkで保存先が差し替えられても書込み前に検出するため、書く前に名前空間を再検査する。
    ensure_namespace(directory_);

    // 記録を先に書く。checkpointだけ残り記録が無い状態を、load時に不整合として扱えるようにするため。
    write_record(directory_ / kPresetRecordFilename, identity_);
    return manager_->save_latest(state);
}

// {
//   責務: [load: 現在の系統の最新checkpointを、Preset記録と照合して返す],
//   処理: [1: Preset記録が無ければ、checkpointも無いなら空を返し、checkpointだけあれば拒否する]
//         [2: Preset記録を読み preset_id・preset_version・config_hash・origin・lineageを照合する]
//         [3: 一致すれば最新checkpointのpathを返す],
//   引数: [],
//   戻り値: [optional<path>: 最新checkpoint、未保存なら空],
//   エラー: [記録が不一致・破損・欠落している場合はPresetCheckpointError]
// }
std::optional<std::filesystem::path> PresetCheckpointStore::load() const {
    const auto record_path = directory_ / kPresetRecordFilename;
    const auto latest = manager_->latest_path();
    if (!std::filesystem::exists(record_path)) {
        if (latest)
            throw PresetCheckpointError(PresetCheckpointErrorCode::invalid_record,
                                        "checkpointはあるがPreset記録がありません: " + directory_.string());
        return std::nullopt;
    }

    const PresetRecord record = read_record(record_path);
    if (record.preset_id != identity_.preset_id)
        throw PresetCheckpointError(PresetCheckpointErrorCode::record_mismatch,
                                    "preset_idが記録と一致しません: " + record.preset_id);
    if (record.preset_version != identity_.preset_version)
        throw PresetCheckpointError(PresetCheckpointErrorCode::record_mismatch,
                                    "preset_versionが記録と一致しません: " + record.preset_version);
    if (record.config_hash != identity_.config_hash)
        throw PresetCheckpointError(PresetCheckpointErrorCode::record_mismatch, "config_hashが記録と一致しません");
    if (record.origin != identity_.origin)
        throw PresetCheckpointError(PresetCheckpointErrorCode::record_mismatch,
                                    "originが記録と一致しません: " + std::string(origin_name(record.origin)));
    if (record.lineage != identity_.lineage)
        throw PresetCheckpointError(PresetCheckpointErrorCode::record_mismatch, "lineageが記録と一致しません");
    return latest;
}

// {
//   責務: [reset: 現在の系統を残したまま、lineageを1増やした新しい系統を始める],
//   処理: [1: learningがtrainableか検査する] [2: 未使用のlineage番号を候補としてローカルに求める（既存directoryは使わない）]
//         [3: 候補でopen_lineageを行い、成功した時だけ現在の系統を差し替える],
//   引数: [],
//   戻り値: [],
//   エラー: [learningがnone・fixedならlearning_disabled] [名前空間違反や作成失敗では現在の系統は変わらない]
//   副作用: [新しい系統のdirectoryを作る。古い系統のfileは変更しない]
// }
void PresetCheckpointStore::reset() {
    if (learning_ != LearningMode::trainable)
        throw PresetCheckpointError(PresetCheckpointErrorCode::learning_disabled,
                                    "learningがtrainableでないPresetはリセットできません");

    // 既に存在するdirectoryを再利用すると古い系統のlatestが見えてしまうため、未使用の番号まで進める。
    // 候補はローカルのコピーで進め、identity_ は open_lineage が成功するまで変えない。
    PresetRecord next = identity_;
    do {
        ++next.lineage;
    } while (std::filesystem::exists(directory_for(root_, next, ai_id_)));
    open_lineage(next);
}

// {
//   責務: [ensure_namespace: 出自に応じた名前空間の外へ書かないか検査する],
//   引数: [directory: 保存先directory],
//   戻り値: [],
//   エラー: [officialの系統がofficial配下でない、または利用者・参考Presetがofficial配下を指す場合はnamespace_violation]
//   補足: [symlinkを解決した実パスで比較する。存在しないdirectoryも扱えるようweakly_canonicalを使う]
// }
void PresetCheckpointStore::ensure_namespace(const std::filesystem::path& directory) const {
    // symlinkを解決しないと、users/配下のsymlinkがofficial/を指していても字句比較では通ってしまうため、実パスで比べる。
    const auto target = std::filesystem::weakly_canonical(directory);
    const auto official_root = std::filesystem::weakly_canonical(root_ / "official");
    const auto users_root = std::filesystem::weakly_canonical(root_ / "users");
    if (identity_.origin == PresetOrigin::official) {
        if (!is_under(official_root, target))
            throw PresetCheckpointError(PresetCheckpointErrorCode::namespace_violation,
                                        "公式AIの保存先がofficial/配下ではありません");
        return;
    }
    if (is_under(official_root, target) || !is_under(users_root, target))
        throw PresetCheckpointError(PresetCheckpointErrorCode::namespace_violation,
                                    "利用者・参考Presetの保存先がusers/配下ではありません");
}

// {
//   責務: [directory_for: 出自・ai_id・preset_id・系統から保存先directoryを求める],
//   引数: [root: checkpoint置き場の根] [identity: Preset記録] [ai_id: 公式AIのID],
//   戻り値: [path: 系統のdirectory]
//   補足: [officialは<root>/official/<ai_id>/lineage-<n>/、それ以外は<root>/users/<preset_id>/lineage-<n>/]
// }
std::filesystem::path PresetCheckpointStore::directory_for(const std::filesystem::path& root,
                                                           const PresetRecord& identity, const std::string& ai_id) {
    const std::string lineage_name = "lineage-" + std::to_string(identity.lineage);
    if (identity.origin == PresetOrigin::official)
        return root / "official" / ai_id / lineage_name;
    return root / "users" / identity.preset_id / lineage_name;
}

// {
//   責務: [open_lineage: 指定した系統のdirectoryを決め、名前空間を検査してCheckpointManagerを作り、現在の系統として採用する],
//   処理: [1: directoryを求める] [2: 名前空間を検査する] [3: CheckpointManagerを作る]
//         [4: 成功した時だけlineage・directory・managerを差し替える],
//   引数: [identity: 採用する系統を含むPreset記録（lineageが系統番号）],
//   戻り値: [],
//   エラー: [名前空間違反はnamespace_violation] [directory作成失敗はfilesystem_error]
//   副作用: [directoryを作る。失敗時は現在の系統（identity_・directory_・manager_）を変えない]
// }
void PresetCheckpointStore::open_lineage(PresetRecord identity) {
    const auto directory = directory_for(root_, identity, ai_id_);
    ensure_namespace(directory);
    std::optional<kadoka::training::CheckpointManager> manager;
    manager.emplace(directory, 1);

    // ここまで例外が無ければ、3つの値をまとめて差し替える。
    identity_.lineage = identity.lineage;
    directory_ = directory;
    manager_ = std::move(manager);
}

} // namespace kadoka::shogi::preset_checkpoint
