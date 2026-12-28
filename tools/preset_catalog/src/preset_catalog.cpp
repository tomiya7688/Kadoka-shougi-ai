#include "kadoka/preset_catalog/preset_catalog.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string_view>

namespace kadoka::shogi::preset_catalog {

namespace {

using kadoka::shogi::ai_package::LearningMode;
using kadoka::shogi::ai_package::PresetKind;
using kadoka::shogi::ai_package::PresetManifest;

constexpr const char* kOfficialPrefix = "official-";

/*
{
  "責務": {
    "is_id_token": "英小文字・数字・ハイフン・アンダースコアだけの空でない文字列かを返す"
  },
  "引数": { "text": "検査する文字列" },
  "戻り値": { "ok": "規則に合えば true" }
}
*/
bool is_id_token(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return std::islower(c) != 0 || std::isdigit(c) != 0 || c == '-' || c == '_';
    });
}

/*
{
  "責務": {
    "looks_like_json_object": "文字列がJSONオブジェクトの形（先頭 { と末尾 }）かを返す"
  },
  "引数": { "text": "検査する文字列" },
  "戻り値": { "ok": "形が合えば true" }
}
*/
bool looks_like_json_object(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    const auto last = text.find_last_not_of(" \t\r\n");
    return first != std::string::npos && text[first] == '{' && text[last] == '}';
}

/*
{
  "責務": {
    "supports": "Preset が game と adapter の機能に対応できるかを返す"
  },
  "引数": { "manifest": "対象の manifest", "game": "ゲーム名", "caps": "アダプタの機能一覧" },
  "戻り値": { "ok": "対応できれば true" }
}
*/
bool supports(const PresetManifest& manifest, const std::string& game, const std::vector<std::string>& caps) {
    const auto& games = manifest.compatible_games;
    if (std::find(games.begin(), games.end(), game) == games.end())
        return false;
    return std::all_of(
        manifest.required_capabilities.begin(), manifest.required_capabilities.end(),
        [&](const std::string& need) { return std::find(caps.begin(), caps.end(), need) != caps.end(); });
}

/*
{
  "責務": {
    "require_part": "部品の Preset を取得し、game に対応することを確認する"
  },
  "引数": { "presets": "カタログ", "id": "Technique ID", "game": "ゲーム名" },
  "戻り値": { "entry": "対応する Preset への参照" },
  "エラー": { "std::invalid_argument": "未登録、または game 非対応" }
}
*/
const PresetEntry& require_part(const PresetCatalog& presets, const std::string& id, const std::string& game) {
    const PresetEntry* entry = presets.find(id);
    if (entry == nullptr)
        throw std::invalid_argument("unknown preset: " + id);
    const auto& games = entry->manifest.compatible_games;
    if (std::find(games.begin(), games.end(), game) == games.end())
        throw std::invalid_argument("preset does not support game: " + id);
    return *entry;
}

/*
{
  "責務": {
    "escape_json": "JSON文字列へ埋め込むために \\ と \" をエスケープする"
  },
  "引数": { "text": "元の文字列" },
  "戻り値": { "escaped": "エスケープ後の文字列" }
}
*/
std::string escape_json(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\' || c == '"')
            out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

} // namespace

// 登録の仕様は宣言側のコメントを参照する。
void PresetCatalog::register_preset(PresetEntry entry) {
    if (!kadoka::shogi::ai_package::validate_preset_manifest(entry.manifest).empty())
        throw std::invalid_argument("invalid preset manifest: " + entry.manifest.id);
    if (entry.manifest.kind != PresetKind::technique)
        throw std::invalid_argument("only technique presets can be registered: " + entry.manifest.id);
    if (!entry.heavy_config.empty() && !looks_like_json_object(entry.heavy_config))
        throw std::invalid_argument("heavy_config must be a JSON object: " + entry.manifest.id);
    const std::string id = entry.manifest.id;
    if (!entries_.try_emplace(id, std::move(entry)).second)
        throw std::invalid_argument("duplicate preset id: " + id);
}

// 検索の仕様は宣言側のコメントを参照する。
const PresetEntry* PresetCatalog::find(const std::string& id) const noexcept {
    const auto it = entries_.find(id);
    return it == entries_.end() ? nullptr : &it->second;
}

// 一覧の仕様は宣言側のコメントを参照する。
std::vector<std::string> PresetCatalog::list() const {
    std::vector<std::string> ids;
    for (const auto& [id, entry] : entries_) {
        (void)entry;
        ids.push_back(id);
    }
    return ids;
}

// 絞り込みの仕様は宣言側のコメントを参照する。
std::vector<std::string> PresetCatalog::find_compatible(const std::string& game,
                                                        const std::vector<std::string>& adapter_capabilities) const {
    std::vector<std::string> ids;
    for (const auto& [id, entry] : entries_) {
        if (supports(entry.manifest, game, adapter_capabilities))
            ids.push_back(id);
    }
    return ids;
}

// 公式AI登録の仕様は宣言側のコメントを参照する。
void OfficialAiCatalog::register_official(OfficialAiEntry entry, const PresetCatalog& presets) {
    if (entry.official_id.rfind(kOfficialPrefix, 0) != 0 || !is_id_token(entry.official_id))
        throw std::invalid_argument("official_id must start with 'official-' and be a valid token");
    if (presets.find(entry.official_id) != nullptr)
        throw std::invalid_argument("official_id collides with a technique id");
    if (entry.version.empty())
        throw std::invalid_argument("official version must not be empty");
    if (entry.component_ids.empty())
        throw std::invalid_argument("official AI needs at least one component");
    if (!entry.component_configs.empty() && entry.component_configs.size() != entry.component_ids.size())
        throw std::invalid_argument("component_configs must match component_ids");
    for (const auto& id : entry.component_ids) {
        if (presets.find(id) == nullptr)
            throw std::invalid_argument("unknown component preset: " + id);
    }
    for (const auto& cfg : entry.component_configs) {
        if (!cfg.empty() && !looks_like_json_object(cfg))
            throw std::invalid_argument("component config must be a JSON object");
    }
    const std::string id = entry.official_id;
    if (!entries_.try_emplace(id, std::move(entry)).second)
        throw std::invalid_argument("duplicate official id: " + id);
}

// 検索の仕様は宣言側のコメントを参照する。
const OfficialAiEntry* OfficialAiCatalog::find(const std::string& official_id) const noexcept {
    const auto it = entries_.find(official_id);
    return it == entries_.end() ? nullptr : &it->second;
}

// config 選択の仕様は宣言側のコメントを参照する。
std::string resolve_config(const PresetEntry& entry, ConfigChoice choice) {
    if (choice == ConfigChoice::lightweight)
        return entry.manifest.config;
    if (entry.heavy_config.empty())
        throw std::invalid_argument("preset has no heavy_config: " + entry.manifest.id);
    return entry.heavy_config;
}

// 学習開始可否の仕様は宣言側のコメントを参照する。
bool can_start_training(const PresetManifest& manifest) noexcept {
    return manifest.learning == LearningMode::trainable;
}

// 書き出しの仕様は宣言側のコメントを参照する。
PresetEntry export_official_reference(const OfficialAiEntry& official, const PresetCatalog& presets,
                                      const std::string& game) {
    std::set<std::string> caps;
    bool any_trainable = false;
    bool all_fixed = true;
    std::string components = "[";
    for (std::size_t i = 0; i < official.component_ids.size(); ++i) {
        const PresetEntry& part = require_part(presets, official.component_ids[i], game);
        caps.insert(part.manifest.required_capabilities.begin(), part.manifest.required_capabilities.end());
        any_trainable = any_trainable || part.manifest.learning == LearningMode::trainable;
        all_fixed = all_fixed && part.manifest.learning == LearningMode::fixed;
        const std::string override_config =
            i < official.component_configs.size() && !official.component_configs[i].empty()
                ? official.component_configs[i]
                : part.manifest.config;
        if (i > 0)
            components += ",";
        components += "{\"preset_id\":\"" + escape_json(part.manifest.id) + "\",\"config\":" + override_config + "}";
    }
    components += "]";

    PresetEntry out;
    std::string ref_id = "ref_" + official.official_id;
    std::replace(ref_id.begin(), ref_id.end(), '-', '_');
    out.manifest.id = ref_id;
    out.manifest.version = "ref-1";
    out.manifest.kind = PresetKind::official_reference;
    out.manifest.compatible_games = {game};
    out.manifest.required_capabilities.assign(caps.begin(), caps.end());
    out.manifest.learning =
        any_trainable ? LearningMode::trainable : (all_fixed ? LearningMode::fixed : LearningMode::none);
    out.manifest.config = "{\"source_official_id\":\"" + escape_json(official.official_id) +
                          "\",\"source_version\":\"" + escape_json(official.version) +
                          "\",\"components\":" + components + "}";
    if (!kadoka::shogi::ai_package::validate_preset_manifest(out.manifest).empty())
        throw std::invalid_argument("exported reference manifest is invalid");
    return out;
}

// custom AI の個体生成の仕様は宣言側のコメントを参照する。
kadoka::best::Participant make_custom_participant(const std::string& name, const std::vector<CustomAiPart>& parts,
                                                  const PresetCatalog& presets, const std::string& game) {
    if (!is_id_token(name) || name.rfind(kOfficialPrefix, 0) == 0)
        throw std::invalid_argument("invalid custom AI name");
    if (parts.empty())
        throw std::invalid_argument("custom AI needs at least one part");
    std::map<std::string, std::string> search;
    std::map<std::string, std::string> orchestrator;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const PresetEntry& entry = require_part(presets, parts[i].preset_id, game);
        const std::string key = std::to_string(i);
        search[key] = entry.manifest.id + "@" + entry.manifest.version;
        orchestrator[key] = resolve_config(entry, parts[i].choice);
    }
    search["game"] = game;

    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = "custom";
    participant.layer = kadoka::best::LayerType::full;
    participant.model_id = name;
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash(search);
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash(orchestrator);
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"time_control", "default"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

/*
{
  "責務": {
    "load_preset_config": "config JSON を検証し、全件が通った時だけカタログへ Preset を登録する"
  },
  "引数": { "json": "config の JSON 文字列", "catalog": "登録先のカタログ" },
  "副作用": { "catalog": "成功時だけ更新する" },
  "エラー": { "std::invalid_argument": "不正な入力" }
}
*/
void load_preset_config(const std::string& input, PresetCatalog& catalog) {
    namespace js = kadoka::shogi::json;
    js::Node root;
    try {
        root = js::parse(input);
    } catch (const js::ParseError& e) {
        throw std::invalid_argument("preset config: JSON構文が不正です: " + e.message());
    }
    if (root.kind != js::Kind::Object)
        throw std::invalid_argument("preset config: ルートはobjectである必要があります");
    for (const auto& key : root.keys) {
        if (key != "schema" && key != "schema_version" && key != "presets")
            throw std::invalid_argument("preset config: 未知の項目です: " + key);
    }
    const js::Node* schema = root.find("schema");
    if (schema == nullptr || schema->kind != js::Kind::String || schema->text != "kadoka.preset_config")
        throw std::invalid_argument("preset config: schema は kadoka.preset_config である必要があります");
    const js::Node* ver = root.find("schema_version");
    if (ver == nullptr || ver->kind != js::Kind::Number || ver->text != "1")
        throw std::invalid_argument("preset config: schema_version は 1 のみ対応です");
    const js::Node* presets = root.find("presets");
    if (presets == nullptr || presets->kind != js::Kind::Array || presets->values.empty())
        throw std::invalid_argument("preset config: presets は1件以上の配列である必要があります");

    // 途中で失敗しても元のカタログを変えないよう、複製へ登録して最後に差し替える。
    PresetCatalog staged = catalog;
    for (const js::Node& item : presets->values) {
        if (item.kind != js::Kind::Object)
            throw std::invalid_argument("preset config: presets の要素はobjectである必要があります");
        for (const auto& key : item.keys) {
            if (key != "manifest" && key != "heavy_config")
                throw std::invalid_argument("preset config: 要素に未知の項目があります: " + key);
        }
        const js::Node* manifest = item.find("manifest");
        if (manifest == nullptr || manifest->kind != js::Kind::Object)
            throw std::invalid_argument("preset config: manifest はobjectで必須です");
        PresetEntry entry;
        try {
            entry.manifest = ai_package::deserialize_preset_manifest(
                std::string_view(input).substr(manifest->begin, manifest->end - manifest->begin));
        } catch (const ai_package::PresetManifestError& e) {
            throw std::invalid_argument(std::string("preset config: manifest 不正: ") + e.what());
        }
        if (const js::Node* heavy = item.find("heavy_config")) {
            if (heavy->kind != js::Kind::Object)
                throw std::invalid_argument("preset config: heavy_config はobjectである必要があります");
            // 値の直前の空白（parse_value は空白を飛ばす前の位置から範囲を記録する）を除いて保存する。
            const std::string_view raw = std::string_view(input).substr(heavy->begin, heavy->end - heavy->begin);
            const auto first = raw.find_first_not_of(" \t\r\n");
            const auto last = raw.find_last_not_of(" \t\r\n");
            entry.heavy_config = std::string(raw.substr(first, last - first + 1));
        }
        staged.register_preset(std::move(entry));
    }
    catalog = std::move(staged);
}

/*
{
  "責務": {
    "load_preset_config_file": "ファイルを読んで load_preset_config へ渡す"
  },
  "引数": { "path": "config ファイルのパス", "catalog": "登録先のカタログ" },
  "副作用": { "ファイル": "読み取りのみ" },
  "エラー": { "std::invalid_argument": "開けない、または内容が不正" }
}
*/
void load_preset_config_file(const std::string& path, PresetCatalog& catalog) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::invalid_argument("preset config: ファイルを開けません: " + path);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    load_preset_config(text, catalog);
}

/*
{
  "責務": {
    "make_selection_participant": "GUI の選択結果（kadoka.preset_selection v1）を検証し、make_custom_participant で custom AI を作る"
  },
  "引数": { "json": "選択結果の JSON 文字列", "presets": "Preset カタログ", "game": "対象のゲーム" },
  "戻り値": { "participant": "custom AI の個体" },
  "処理": [
    "JSON を解析し、schema と schema_version（1のみ）、未知の項目を確認する",
    "name の形式は make_custom_participant が検査する。parts は配列で、各要素の preset_id と config（lightweight か heavy）を確認する",
    "heavy を選んだ部品は、Preset に heavy_config があることを make_custom_participant が確認する"
  ],
  "エラー": { "std::invalid_argument": "契約 JSON の不正、または個体作成の拒否" }
}
*/
kadoka::best::Participant make_selection_participant(const std::string& input, const PresetCatalog& presets,
                                                     const std::string& game) {
    namespace js = kadoka::shogi::json;
    js::Node root;
    try {
        root = js::parse(input);
    } catch (const js::ParseError& e) {
        throw std::invalid_argument("preset selection: JSON構文が不正です: " + e.message());
    }
    if (root.kind != js::Kind::Object)
        throw std::invalid_argument("preset selection: ルートはobjectである必要があります");
    for (const auto& key : root.keys) {
        if (key != "schema" && key != "schema_version" && key != "name" && key != "parts")
            throw std::invalid_argument("preset selection: 未知の項目です: " + key);
    }
    const js::Node* schema = root.find("schema");
    if (schema == nullptr || schema->kind != js::Kind::String || schema->text != "kadoka.preset_selection")
        throw std::invalid_argument("preset selection: schema は kadoka.preset_selection である必要があります");
    const js::Node* ver = root.find("schema_version");
    if (ver == nullptr || ver->kind != js::Kind::Number || ver->text != "1")
        throw std::invalid_argument("preset selection: schema_version は 1 のみ対応です");
    const js::Node* name = root.find("name");
    if (name == nullptr || name->kind != js::Kind::String)
        throw std::invalid_argument("preset selection: name は文字列で必須です");
    const js::Node* parts_node = root.find("parts");
    if (parts_node == nullptr || parts_node->kind != js::Kind::Array || parts_node->values.empty())
        throw std::invalid_argument("preset selection: parts は1件以上の配列である必要があります");

    std::vector<CustomAiPart> parts;
    for (const js::Node& item : parts_node->values) {
        if (item.kind != js::Kind::Object)
            throw std::invalid_argument("preset selection: parts の要素はobjectである必要があります");
        for (const auto& key : item.keys) {
            if (key != "preset_id" && key != "config")
                throw std::invalid_argument("preset selection: parts の要素に未知の項目があります: " + key);
        }
        const js::Node* id = item.find("preset_id");
        if (id == nullptr || id->kind != js::Kind::String)
            throw std::invalid_argument("preset selection: preset_id は文字列で必須です");
        const js::Node* config = item.find("config");
        if (config == nullptr || config->kind != js::Kind::String)
            throw std::invalid_argument("preset selection: config は文字列で必須です");
        CustomAiPart part;
        part.preset_id = id->text;
        if (config->text == "lightweight") {
            part.choice = ConfigChoice::lightweight;
        } else if (config->text == "heavy") {
            part.choice = ConfigChoice::heavy;
        } else {
            throw std::invalid_argument("preset selection: config は lightweight か heavy のみです: " + config->text);
        }
        parts.push_back(part);
    }
    return make_custom_participant(name->text, parts, presets, game);
}

namespace {

/*
{
  "責務": {
    "TechniqueEntry": "公開対象の手法1件の定義（ID・表示名・未登録の時の Issue 番号）"
  },
  "フィールド": {
    "technique_id": "Technique ID",
    "title": "表示名",
    "issue": "未登録の時に登録を追加する Issue 番号（1 以上）"
  }
}
*/
struct TechniqueEntry {
    const char* technique_id;
    const char* title;
    int issue;
};

// Issue #302 の公開対象の手法。未登録の時に登録を追加する Issue 番号を書く（alpha-beta と mcts-puct は #302 の契約で登録する）。
constexpr TechniqueEntry kTechniques[] = {
    {"alpha-beta", "Alpha-Beta", 302},
    {"mcts-puct", "MCTS / PUCT", 302},
    {"muzero-world-model", "MuZero / World Model", 221},
    {"gumbel-alphazero", "Gumbel AlphaZero / Gumbel MuZero", 232},
    {"cfr", "CFR / CFR+ / Discounted CFR", 229},
    {"deep-cfr", "Deep CFR", 230},
    {"td-policy-value", "TD / Policy-Value（学習ファミリ共通）", 211},
    {"policy-distillation", "Policy Distillation", 241},
    {"nnue", "NNUE", 244},
    {"transformer", "Transformer / Game Sequence Model", 245},
    {"quality-diversity", "Quality-Diversity / MAP-Elites", 236},
    {"confidence-router", "Confidence Router / Meta-selector", 213},
};

} // namespace

/*
{
  "責務": {
    "builtin_catalog": "同梱の Preset カタログ（軽量の既定値と重い config つき）を作る。CLI の既定カタログ"
  },
  "戻り値": {
    "catalog": "alpha-beta と mcts-puct を登録したカタログ（全手法の登録は各手法の Issue で追加する）"
  }
}
*/
PresetCatalog builtin_catalog() {
    PresetCatalog catalog;
    PresetManifest ab;
    ab.id = "alpha-beta";
    ab.version = "1";
    ab.compatible_games = {"shogi"};
    ab.required_capabilities = {"legal_moves"};
    ab.learning = LearningMode::none;
    ab.config = "{\"depth\":3}";
    catalog.register_preset({ab, "{\"depth\":8}"});
    PresetManifest mcts;
    mcts.id = "mcts-puct";
    mcts.version = "1";
    mcts.compatible_games = {"shogi"};
    mcts.required_capabilities = {"legal_moves", "position_encoding"};
    mcts.learning = LearningMode::trainable;
    mcts.config = "{\"playouts\":200}";
    catalog.register_preset({mcts, "{\"playouts\":5000}"});
    return catalog;
}

/*
{
  "責務": {
    "technique_listing": "Issue #302 の公開対象の手法を、指定カタログでの登録状況つきで返す"
  },
  "引数": {
    "catalog": "登録状況を調べるカタログ"
  },
  "戻り値": {
    "listing": "手法の一覧（表の順）。登録済みは issue 0、未登録は issue 1 以上"
  },
  "処理": [
    "表の各手法について catalog.find で登録の有無を調べる",
    "登録済みなら issue を 0 にし、未登録なら表の Issue 番号を返す"
  ],
  "補足": [
    "表に無い Preset は一覧に出ない。builtin_catalog の全 ID が表に含まれることをテストで確認する"
  ]
}
*/
std::vector<TechniqueListing> technique_listing(const PresetCatalog& catalog) {
    std::vector<TechniqueListing> listing;
    for (const auto& technique : kTechniques) {
        TechniqueListing row;
        row.technique_id = technique.technique_id;
        row.title = technique.title;
        row.registered = catalog.find(technique.technique_id) != nullptr;
        row.issue = row.registered ? 0 : technique.issue;
        listing.push_back(row);
    }
    return listing;
}

} // namespace kadoka::shogi::preset_catalog
