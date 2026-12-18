#include "kadoka/katai/katai_package.hpp"

#include "kadoka/ai_package/sandbox_policy.hpp"
#include "kadoka/league/match_scheduler.hpp"

#include <charconv>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::katai {

namespace {

// 直列化で「無し」を表す値。
constexpr std::string_view kNone = "none";

// {
//   責務: [format_double: 倍精度値を、読み直すと同じ値になる文字列にする],
//   処理: [1: 最短の往復可能な表記へ変換する],
//   引数: [value: 変換する値],
//   戻り値: [text: 文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_double(const double value) {
    char buffer[64];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (ec != std::errc())
        throw std::invalid_argument("katai config value cannot be formatted");
    return std::string(buffer, ptr);
}

// {
//   責務: [parse_double: 文字列を倍精度値として全体を読む],
//   処理: [1: 全体を数値として解析する] [2: 余りや失敗があれば拒否する],
//   引数: [key: 項目名（エラー表示用）] [text: 読む文字列],
//   戻り値: [value: 読んだ値],
//   副作用: [なし],
//   エラー: [解析できなければ std::invalid_argument]
// }
double parse_double(const std::string& key, const std::string& text) {
    double value = 0.0;
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value);
    if (ec != std::errc() || ptr != end)
        throw std::invalid_argument("katai config " + key + " is not a number: " + text);
    return value;
}

// {
//   責務: [find_required: 必須の項目を manifest の config から探す],
//   処理: [1: キーを探す] [2: 無ければ例外にする],
//   引数: [config: manifest の config] [key: 探す項目名],
//   戻り値: [value: 項目の値],
//   副作用: [なし],
//   エラー: [項目が無ければ std::invalid_argument]
// }
const std::string& find_required(const std::map<std::string, std::string>& config, const std::string& key) {
    const auto found = config.find(key);
    if (found == config.end())
        throw std::invalid_argument("katai manifest is missing config key: " + key);
    return found->second;
}

} // namespace

// {
//   責務: [make_katai_package: 選択設定から AI Package を作る],
//   処理: [1: 設定を検証する] [2: 設定を文字列の config へ保存する] [3: 構成要素（評価・探索・統合）を入れて config hash を計算する] [4: CPU と RAM の資源だけを要求する],
//   引数: [config: 保存する選択設定],
//   戻り値: [package: 作った AI Package],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
KataiPackage make_katai_package(const KataiConfig& config) {
    validate_config(config);
    KataiPackage package;
    best::KadokaBestManifest& manifest = package.manifest;
    manifest.layer = best::LayerType::full;
    manifest.package_version = "0.1.0";
    manifest.components = {
        best::ComponentReference{best::ComponentRole::evaluation, "kadoka.alpha_beta.material_king_safety", "1"},
        best::ComponentReference{best::ComponentRole::search, "kadoka.katai.risk_search", "1"},
        best::ComponentReference{best::ComponentRole::orchestrator, "kadoka.katai.selector", "1"},
    };
    auto& values = manifest.config;
    values["depth"] = std::to_string(config.depth);
    values["node_limit"] = std::to_string(config.node_limit);
    values["risk_method"] = config.cvar_alpha.has_value() ? "cvar" : "worst_case";
    values["cvar_alpha"] = config.cvar_alpha.has_value() ? format_double(*config.cvar_alpha) : std::string(kNone);
    values["normal_weight"] = format_double(config.normal_weight);
    values["unsafe_loss"] = format_double(config.unsafe_loss);
    values["score_scale"] = format_double(config.score_scale);
    values["selection_mode"] = config.selection_mode == SelectionMode::lexicographic ? "lexicographic" : "fused";
    values["lex_epsilon"] = format_double(config.lex_epsilon);
    values["random_seed"] = config.random_seed.has_value() ? std::to_string(*config.random_seed) : std::string(kNone);
    values["random_threshold"] = format_double(config.random_threshold);
    values["random_rate"] = format_double(config.random_rate);
    best::refresh_config_hash(manifest);

    // 要求は CPU と RAM だけにする。ネットワーク・子プロセス・GPU は要求しない（既定拒否）。
    package.permissions.resources = {
        shogi::ai_package::ResourceRequest{shogi::ai_package::ResourceKind::cpu_cores, 1, "",
                                           "1 スレッドで探索するため"},
        shogi::ai_package::ResourceRequest{shogi::ai_package::ResourceKind::ram_mb, 64, "",
                                           "探索の置換表と作業領域のため"},
    };
    return package;
}

// {
//   責務: [config_from_manifest: manifest の config から選択設定を復元する（seed を含む）],
//   処理: [1: 必須の項目を読む] [2: 数値と列挙を解析する] [3: validate_config で検証する],
//   引数: [manifest: 読み込む manifest],
//   戻り値: [config: 復元した設定],
//   副作用: [なし],
//   エラー: [項目の欠落・解析失敗・範囲外は std::invalid_argument]
// }
KataiConfig config_from_manifest(const best::KadokaBestManifest& manifest) {
    const auto& values = manifest.config;
    KataiConfig config;
    config.depth = static_cast<int>(parse_double("depth", find_required(values, "depth")));
    config.node_limit = static_cast<std::int64_t>(parse_double("node_limit", find_required(values, "node_limit")));
    const std::string& cvar = find_required(values, "cvar_alpha");
    if (cvar != kNone)
        config.cvar_alpha = parse_double("cvar_alpha", cvar);
    const std::string& risk_method = find_required(values, "risk_method");
    if ((risk_method == "cvar") != config.cvar_alpha.has_value())
        throw std::invalid_argument("katai manifest risk_method and cvar_alpha disagree");
    config.normal_weight = parse_double("normal_weight", find_required(values, "normal_weight"));
    config.unsafe_loss = parse_double("unsafe_loss", find_required(values, "unsafe_loss"));
    config.score_scale = parse_double("score_scale", find_required(values, "score_scale"));
    const std::string& mode = find_required(values, "selection_mode");
    if (mode == "lexicographic")
        config.selection_mode = SelectionMode::lexicographic;
    else if (mode == "fused")
        config.selection_mode = SelectionMode::fused;
    else
        throw std::invalid_argument("katai manifest selection_mode is unknown: " + mode);
    config.lex_epsilon = parse_double("lex_epsilon", find_required(values, "lex_epsilon"));
    const std::string& seed = find_required(values, "random_seed");
    if (seed != kNone) {
        std::uint64_t value = 0;
        const char* end = seed.data() + seed.size();
        const auto [ptr, ec] = std::from_chars(seed.data(), end, value);
        if (ec != std::errc() || ptr != end)
            throw std::invalid_argument("katai manifest random_seed is not an integer: " + seed);
        config.random_seed = value;
    }
    config.random_threshold = parse_double("random_threshold", find_required(values, "random_threshold"));
    config.random_rate = parse_double("random_rate", find_required(values, "random_rate"));
    validate_config(config);
    return config;
}

// {
//   責務: [katai_sandbox_policy: 権限の要求から既定拒否のサンドボックス方針を作る],
//   処理: [1: PolicyBuilder で権限と資源を方針へ反映する],
//   引数: [package: AI Package],
//   戻り値: [policy: 既定拒否の方針],
//   副作用: [なし],
//   エラー: [権限の検査に失敗すれば shogi::ai_package::SandboxPolicyError]
// }
shogi::ai_package::SandboxPolicy katai_sandbox_policy(const KataiPackage& package) {
    const shogi::ai_package::PolicyBuilder builder;
    return builder.build(package.permissions);
}

// {
//   責務: [katai_participant: manifest から競技 Registry の個体（古典的な系統）を作る],
//   処理: [1: 系統・層・構成の hash を設定する] [2: 個体 ID を計算する],
//   引数: [manifest: 個体の元になる manifest],
//   戻り値: [participant: 作った個体],
//   副作用: [なし],
//   エラー: [個体の検査に失敗すれば std::invalid_argument]
// }
best::Participant katai_participant(const best::KadokaBestManifest& manifest) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "katai";
    participant.layer = best::LayerType::full;
    participant.model_id = "katai.no_model";
    participant.model_version = manifest.package_version;
    participant.search_config_hash = manifest.config_hash;
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "usi"}});
    // 時間管理は共通部分の未完了（依存）のため、時間の設定は既定値の名前だけを記録する。
    participant.time_control_config_hash = best::compute_config_hash({{"time_control", "node_limit_only"}});
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [register_katai: かたいやつを競技 Registry へ登録する],
//   処理: [1: AI Package を作る] [2: 個体を作る] [3: Registry へ登録する],
//   引数: [registry: 登録先] [config: 選択設定],
//   戻り値: [なし],
//   副作用: [registry に個体を追加する],
//   エラー: [設定や登録が不正なら std::invalid_argument]
// }
void register_katai(best::ParticipantRegistry& registry, const KataiConfig& config) {
    const KataiPackage package = make_katai_package(config);
    registry.register_participant(katai_participant(package.manifest));
}

// {
//   責務: [katai_league_schedule: 競技 Registry の参加者から、先後入替えを含む総当たりの対局カードを作る],
//   処理: [1: 対局の方式と seed を指定して create_schedule を呼ぶ],
//   引数: [registry: 対局候補の参加者 Registry（かたいやつを登録済み）] [seed: 対局カードの seed],
//   戻り値: [matches: 対局カードの一覧（決定論的な順序）],
//   副作用: [なし],
//   エラー: [create_schedule の例外をそのまま伝える]
// }
std::vector<league::MatchConfig> katai_league_schedule(const best::ParticipantRegistry& registry,
                                                       const std::uint64_t seed) {
    league::SchedulerOptions options;
    options.seed = seed;
    return league::create_schedule(registry, options);
}

} // namespace kadoka::katai
