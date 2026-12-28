#include "kadoka/technique_reference/reference_ai.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace kadoka::technique_reference {
namespace {

namespace json = kadoka::shogi::json;

/* {
  "責務": "[is_name: 英小文字・数字・区切り文字だけで、先頭が英数字の文字列か検査する]",
  "引数": "[value: 検査対象] [separators: 許す区切り文字]",
  "戻り値": "[ok: 規則に合えば true]"
} */
bool is_name(std::string_view value, std::string_view separators) {
    const auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    return !value.empty() && alnum(value.front()) && std::all_of(value.begin(), value.end(), [&](char c) {
        return alnum(c) || separators.find(c) != std::string_view::npos;
    });
}

/* {
  "責務": "[is_sha256: sha256: と小文字 hex 64 桁の形式か検査する]",
  "引数": "[value: 検査対象]",
  "戻り値": "[ok: 形式が合えば true]"
} */
bool is_sha256(std::string_view value) {
    return value.size() == 71 && value.starts_with("sha256:") &&
           value.substr(7).find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

/* {
  "責務": "[is_machine_name: 機械名が pure_<technique_id>[_v<版>][_<suffix>] の形か検査する]",
  "処理": "[1: 接頭辞を確認する] [2: 直後が _v<数字> なら implementation_version との一致を確認する]",
  "引数": "[manifest: 対象]",
  "戻り値": "[ok: 規則に合えば true]"
} */
bool is_machine_name(const ReferenceManifest& manifest) {
    const std::string base = "pure_" + manifest.technique_id;
    if (!is_name(manifest.machine_name, "_") || !manifest.machine_name.starts_with(base))
        return false;
    std::string_view rest = std::string_view(manifest.machine_name).substr(base.size());
    if (rest.empty())
        return true;
    if (rest.front() != '_' || rest.size() == 1)
        return false;
    rest.remove_prefix(1);
    const std::string_view segment = rest.substr(0, rest.find('_'));
    const bool versioned = segment.size() > 1 && segment.front() == 'v' &&
                           segment.substr(1).find_first_not_of("0123456789") == std::string_view::npos;
    return !versioned || segment.substr(1) == std::to_string(manifest.implementation_version);
}

/* {
  "責務": "[joined: 部品名を順序に依存しない1つの文字列にする]",
  "引数": "[items: 部品名]",
  "戻り値": "[text: 整列してカンマで連結した文字列]"
} */
std::string joined(std::vector<std::string> items) {
    std::sort(items.begin(), items.end());
    std::string text;
    for (const auto& item : items)
        text += item + ",";
    return text;
}

/* {
  "責務": "[require_valid: manifest が不正なら例外にする]",
  "引数": "[manifest: 対象]",
  "エラー": "[最初の問題を含む invalid_argument]"
} */
void require_valid(const ReferenceManifest& manifest) {
    const auto errors = validate_manifest(manifest);
    if (!errors.empty())
        throw std::invalid_argument("invalid reference manifest: " + errors.front());
}

/* {
  "責務": "[require_valid_provenance: 出所の値を検査する]",
  "引数": "[value: 出所]",
  "エラー": "[不正なら invalid_argument]"
} */
void require_valid_provenance(const TechniqueProvenance& value) {
    if (value.source_family != kSourceFamily || !is_name(value.technique_id, "_") ||
        value.implementation_version == 0 || !is_sha256(value.config_hash) || !is_sha256(value.participant_id))
        throw std::invalid_argument("invalid technique provenance");
}

} // namespace

/* {
  "責務": "[validate_manifest: manifest の必須項目と整合性を検査する]",
  "処理": "[1: 命名・token・hash を検査する] [2: 部品一覧を検査する] [3: 予算・seed・学習項目を検査する]",
  "引数": "[manifest: 検査対象]",
  "戻り値": "[errors: 問題の一覧]"
} */
std::vector<std::string> validate_manifest(const ReferenceManifest& m) {
    std::vector<std::string> errors;
    const auto require = [&errors](bool ok, const char* message) {
        if (!ok)
            errors.emplace_back(message);
    };
    require(is_name(m.technique_id, "_"), "technique_id must be a lowercase token");
    require(m.implementation_version >= 1, "implementation_version must be 1 or more");
    require(is_machine_name(m), "machine_name must be pure_<technique_id>[_v<version>][_<suffix>]");
    require(m.tier <= Tier::tuned_pure, "tier is invalid");
    require(m.mode <= TechniqueMode::training_only, "mode is invalid");
    require(m.compute_class <= ComputeClass::heavy, "compute_class is invalid");
    require(is_name(m.game, "_-"), "game must be a lowercase token");
    require(is_name(m.model_backend, "_-."), "model_backend must be a lowercase token");
    require(is_name(m.hardware, "_-."), "hardware must be a lowercase token");
    require(is_sha256(m.config_hash), "config_hash must be a sha256 hash");
    std::set<std::string> seen;
    for (const auto* list : {&m.helper_components, &m.disabled_components}) {
        for (const auto& item : *list) {
            require(is_name(item, "_-"), "component must be a lowercase token");
            require(item != m.technique_id, "component must not be the technique itself");
            require(seen.insert(item).second, "component is duplicated or both helper and disabled");
        }
    }
    require(m.node_limit > 0 || m.time_limit_ms > 0, "inference budget is required");
    require(m.deterministic || m.seed == 0, "seed must be 0 when not deterministic");
    require(is_name(m.training_source, "_-."), "training_source must be a lowercase token");
    require(m.checkpoint == "none" || is_sha256(m.checkpoint), "checkpoint must be none or a sha256 hash");
    if (m.checkpoint == "none") {
        require(m.training_source == "none" && m.dataset_samples == 0 && m.train_steps == 0,
                "training fields require a checkpoint");
        require(m.mode != TechniqueMode::training_only, "training_only technique requires a checkpoint");
    } else {
        require(m.training_source != "none", "checkpoint requires a training_source");
    }
    require(!m.lineage.empty(), "lineage is required");
    return errors;
}

/* {
  "責務": "[make_participant: manifest から安定した競技個体を作る]",
  "処理": "[1: 検査する] [2: 設定を3つの hash にまとめて ID を付ける]",
  "引数": "[manifest: 対象]",
  "戻り値": "[participant: ID 付きの個体]",
  "エラー": "[不正なら invalid_argument]"
} */
best::Participant make_participant(const ReferenceManifest& m) {
    require_valid(m);
    best::Participant participant;
    participant.kind = m.checkpoint == "none" ? best::ParticipantKind::classical : best::ParticipantKind::experimental;
    participant.family = "pure_" + m.technique_id;
    participant.layer = best::LayerType::raw;
    participant.model_id = m.machine_name;
    participant.model_version = "v" + std::to_string(m.implementation_version);
    participant.search_config_hash = best::compute_config_hash({
        {"checkpoint", m.checkpoint},
        {"compute_class", std::to_string(static_cast<int>(m.compute_class))},
        {"config_hash", m.config_hash},
        {"dataset_samples", std::to_string(m.dataset_samples)},
        {"deterministic", m.deterministic ? "1" : "0"},
        {"game", m.game},
        {"hardware", m.hardware},
        {"mode", std::to_string(static_cast<int>(m.mode))},
        {"model_backend", m.model_backend},
        {"node_limit", std::to_string(m.node_limit)},
        {"seed", std::to_string(m.seed)},
        {"tier", std::to_string(static_cast<int>(m.tier))},
        {"train_steps", std::to_string(m.train_steps)},
        {"training_source", m.training_source},
    });
    participant.orchestrator_config_hash = best::compute_config_hash(
        {{"disabled", joined(m.disabled_components)}, {"helpers", joined(m.helper_components)}});
    participant.time_control_config_hash =
        best::compute_config_hash({{"time_limit_ms", std::to_string(m.time_limit_ms)}});
    participant.id = best::participant_id(participant);
    return participant;
}

/* {
  "責務": "[register_league_reference: League 常設の Pure AI を登録する]",
  "引数": "[registry: 登録先] [manifest: 対象]",
  "戻り値": "[participant: 登録した個体]",
  "エラー": "[不正、Minimal、重複は invalid_argument]"
} */
best::Participant register_league_reference(best::ParticipantRegistry& registry, const ReferenceManifest& manifest) {
    if (manifest.tier == Tier::minimal)
        throw std::invalid_argument("minimal tier is benchmark only");
    auto participant = make_participant(manifest);
    registry.register_participant(participant);
    return participant;
}

/* {
  "責務": "[technique_status: Technique の到達段階を求める]",
  "引数": "[technique_id: 対象] [manifests: manifest 群] [registry: League の Registry]",
  "戻り値": "[status: 到達段階]"
} */
TechniqueStatus technique_status(std::string_view technique_id, std::span<const ReferenceManifest> manifests,
                                 const best::ParticipantRegistry& registry) {
    TechniqueStatus status;
    for (const auto& m : manifests) {
        if (m.technique_id != technique_id || !validate_manifest(m).empty())
            continue;
        status.minimal_available |= m.tier == Tier::minimal;
        status.reference_available |= m.tier == Tier::reference;
        status.tuned_pure_available |= m.tier == Tier::tuned_pure;
        status.trained_checkpoint_available |= m.checkpoint != "none";
        status.league_registered |= registry.find(make_participant(m).id) != nullptr;
    }
    return status;
}

/* {
  "責務": "[fair_compute_mismatches: 計算条件の差を列挙する]",
  "引数": "[left: 片方] [right: もう片方]",
  "戻り値": "[fields: 異なる項目名]"
} */
std::vector<std::string> fair_compute_mismatches(const ReferenceManifest& left, const ReferenceManifest& right) {
    std::vector<std::string> fields;
    const auto compare = [&fields](bool same, const char* name) {
        if (!same)
            fields.emplace_back(name);
    };
    compare(left.game == right.game, "game");
    compare(left.model_backend == right.model_backend, "model_backend");
    compare(left.hardware == right.hardware, "hardware");
    compare(left.compute_class == right.compute_class, "compute_class");
    compare(left.node_limit == right.node_limit, "node_limit");
    compare(left.time_limit_ms == right.time_limit_ms, "time_limit_ms");
    compare(left.dataset_samples == right.dataset_samples, "dataset_samples");
    compare(left.train_steps == right.train_steps, "train_steps");
    return fields;
}

/* {
  "責務": "[check_training_only_comparison: 学習専用 Technique の比較規約を検査する]",
  "引数": "[treatment: Technique 側] [control: 通常学習の対照]",
  "戻り値": "[errors: 違反の一覧]"
} */
std::vector<std::string> check_training_only_comparison(const ReferenceManifest& treatment,
                                                        const ReferenceManifest& control) {
    auto errors = validate_manifest(treatment);
    const auto control_errors = validate_manifest(control);
    errors.insert(errors.end(), control_errors.begin(), control_errors.end());
    const auto require = [&errors](bool ok, const char* message) {
        if (!ok)
            errors.emplace_back(message);
    };
    require(treatment.mode == TechniqueMode::training_only && control.mode == TechniqueMode::training_only,
            "both participants must be training_only");
    require(treatment.technique_id != kStandardTrainingTechniqueId &&
                control.technique_id == kStandardTrainingTechniqueId,
            "control must be standard_training and treatment must not");
    require(std::find(control.disabled_components.begin(), control.disabled_components.end(), treatment.technique_id) !=
                control.disabled_components.end(),
            "control must list the technique as disabled");
    for (const auto& field : fair_compute_mismatches(treatment, control))
        errors.push_back("compute differs: " + field);
    require(treatment.config_hash == control.config_hash, "inference config must be the same");
    require(treatment.deterministic == control.deterministic && treatment.seed == control.seed,
            "determinism and seed must be the same");
    require(joined(treatment.helper_components) == joined(control.helper_components), "helpers must be the same");
    require(treatment.training_source == control.training_source, "training_source must be the same");
    require(treatment.checkpoint != control.checkpoint, "checkpoints must differ");
    return errors;
}

/* {
  "責務": "[check_preset_binding: Technique Preset との対応を検査する]",
  "引数": "[manifest: Pure AI] [presets: Preset カタログ]",
  "戻り値": "[errors: 問題の一覧]"
} */
std::vector<std::string> check_preset_binding(const ReferenceManifest& manifest,
                                              const shogi::preset_catalog::PresetCatalog& presets) {
    const auto* entry = presets.find(manifest.technique_id);
    if (entry == nullptr)
        return {"no technique preset for " + manifest.technique_id};
    const auto& games = entry->manifest.compatible_games;
    if (std::find(games.begin(), games.end(), manifest.game) == games.end())
        return {"technique preset does not support game " + manifest.game};
    return {};
}

/* {
  "責務": "[make_provenance: Dataset 用の出所を作る]",
  "引数": "[manifest: 対象]",
  "戻り値": "[provenance: 出所]",
  "エラー": "[不正なら invalid_argument]"
} */
TechniqueProvenance make_provenance(const ReferenceManifest& manifest) {
    const auto participant = make_participant(manifest);
    return {std::string(kSourceFamily), manifest.technique_id, manifest.implementation_version, manifest.config_hash,
            participant.id.value};
}

/* {
  "責務": "[serialize_provenance: 出所を JSON にする]",
  "引数": "[value: 出所]",
  "戻り値": "[json: 固定順の1行 JSON（値は検査済み token のため escape 不要）]",
  "エラー": "[不正なら invalid_argument]"
} */
std::string serialize_provenance(const TechniqueProvenance& value) {
    require_valid_provenance(value);
    return "{\"schema\":\"kadoka.technique_provenance\",\"schema_version\":1,\"source_family\":\"" +
           value.source_family + "\",\"technique_id\":\"" + value.technique_id +
           "\",\"implementation_version\":" + std::to_string(value.implementation_version) + ",\"config_hash\":\"" +
           value.config_hash + "\",\"participant_id\":\"" + value.participant_id + "\"}";
}

/* {
  "責務": "[deserialize_provenance: JSON を出所へ復元する]",
  "引数": "[text: 入力 JSON]",
  "戻り値": "[provenance: 出所]",
  "エラー": "[構文・項目・型・値が不正なら invalid_argument]"
} */
TechniqueProvenance deserialize_provenance(std::string_view text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const json::ParseError& error) {
        throw std::invalid_argument(std::string("invalid provenance JSON: ") + error.what());
    }
    if (root.kind != json::Kind::Object || root.keys.size() != 7)
        throw std::invalid_argument("provenance must be an object with exactly seven fields");
    const auto field = [&root](std::string_view key, json::Kind kind) -> const std::string& {
        const auto* node = root.find(key);
        if (node == nullptr || node->kind != kind)
            throw std::invalid_argument("missing or mistyped provenance field: " + std::string(key));
        return node->text;
    };
    if (field("schema", json::Kind::String) != "kadoka.technique_provenance" ||
        field("schema_version", json::Kind::Number) != "1")
        throw std::invalid_argument("unsupported provenance schema");
    const std::string& version = field("implementation_version", json::Kind::Number);
    if (version.empty() || version.size() > 9 || version.find_first_not_of("0123456789") != std::string::npos)
        throw std::invalid_argument("implementation_version must be a positive integer");
    TechniqueProvenance value{field("source_family", json::Kind::String), field("technique_id", json::Kind::String),
                              static_cast<std::uint32_t>(std::stoul(version)), field("config_hash", json::Kind::String),
                              field("participant_id", json::Kind::String)};
    require_valid_provenance(value);
    return value;
}

} // namespace kadoka::technique_reference
