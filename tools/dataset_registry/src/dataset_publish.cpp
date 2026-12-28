#include "kadoka/dataset/dataset_publish.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace kadoka::dataset {
namespace {

constexpr std::string_view kRecordHeader = "kadoka.dataset_record.v2";
constexpr std::string_view kContentHeader = "kadoka.dataset_content.v1";
constexpr std::string_view kRecordSuffix = ".dataset";
constexpr std::string_view kTemporarySuffix = ".dataset.tmp";

// {
//   責務: [is_lower_hex64: 小文字16進64桁かを判定する],
//   処理: [1: 長さが64かを見る] [2: 0-9 と a-f だけかを見る],
//   引数: [text: 判定する文字列],
//   戻り値: [valid: 形式が正しければtrue],
//   副作用: [なし]
// }
bool is_lower_hex64(std::string_view text) noexcept {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char character) {
               return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
           });
}

// {
//   責務: [parse_u64: 10進数の文字列を全体一致で整数にする],
//   処理: [1: 空でないかを見る] [2: 数字だけで全体を読めたかを確かめる],
//   引数: [text: 読む文字列] [value: 結果の格納先],
//   戻り値: [ok: 読めたらtrue],
//   副作用: [valueを書く]
// }
bool parse_u64(std::string_view text, std::uint64_t& value) noexcept {
    if (text.empty()) {
        return false;
    }
    const auto* last = text.data() + text.size();
    const auto result = std::from_chars(text.data(), last, value);
    return result.ec == std::errc{} && result.ptr == last;
}

// {
//   責務: [is_allowed_source: 保存形式で許す生成元の種類かを判定する],
//   処理: [1: self_play・imported・derived・externalのいずれかを見る],
//   引数: [source: 生成元の種類],
//   戻り値: [allowed: 許す場合true],
//   副作用: [なし]
// }
bool is_allowed_source(std::string_view source) noexcept {
    return source == "self_play" || source == "imported" || source == "derived" || source == "external";
}

// {
//   責務: [parse_role: 保存形式の用途名を DatasetRole にする],
//   処理: [1: 4種類の名前と比べる],
//   引数: [name: 用途名],
//   戻り値: [role: 対応する用途。不明なら nullopt],
//   副作用: [なし]
// }
std::optional<DatasetRole> parse_role(std::string_view name) {
    if (name == "training") {
        return DatasetRole::training;
    }
    if (name == "validation") {
        return DatasetRole::validation;
    }
    if (name == "benchmark") {
        return DatasetRole::benchmark;
    }
    if (name == "league_eval") {
        return DatasetRole::league_eval;
    }
    return std::nullopt;
}

// {
//   責務: [sorted_unique: 値の列を辞書順の重複なしにし、形式を検査する],
//   処理: [1: 各値を検査する] [2: 並べて重複を除く],
//   引数: [values: 元の列],
//   戻り値: [unique: 正規化した列],
//   エラー: [形式が不正なら std::invalid_argument],
//   副作用: [なし]
// }
std::vector<std::string> sorted_unique(const std::vector<std::string>& values) {
    for (const auto& value : values) {
        if (!is_valid_token(value)) {
            throw std::invalid_argument("対局IDまたは系列IDの形式が不正です");
        }
    }
    std::set<std::string> unique(values.begin(), values.end());
    return {unique.begin(), unique.end()};
}

// {
//   責務: [ShardOrder: 内容テキストの shard を shard_id で整列するための比較],
//   引数: [left: 左の shard] [right: 右の shard],
//   戻り値: [left が先ならtrue],
//   副作用: [なし]
// }
bool shard_before(const ShardDigest& left, const ShardDigest& right) {
    return left.shard_id < right.shard_id;
}

// {
//   責務: [require_matching_record_count: source 別上限の入力になる件数が shard の合計と一致するかを確かめる],
//   処理: [1: 桁あふれを拒否しながら shard の件数を合計する] [2: 候補の件数と比べる],
//   引数: [candidate: 公開しようとする Dataset] [content: candidate の内容],
//   戻り値: [],
//   エラー: [一致しない、合計があふれる場合は std::invalid_argument],
//   副作用: [なし]
// }
void require_matching_record_count(const LineageNode& candidate, const ContentManifest& content) {
    std::uint64_t total = 0;
    for (const auto& shard : content.shards) {
        if (shard.record_count > std::numeric_limits<std::uint64_t>::max() - total) {
            throw std::invalid_argument("shard の件数の合計が大きすぎます");
        }
        total += shard.record_count;
    }
    if (total != candidate.record_count) {
        throw std::invalid_argument("record_count が shard の合計と一致しません");
    }
}

// {
//   責務: [require_matching_content: 候補の内容IDと対局・系列の集合が、渡された内容マニフェストと一致するかを確かめる],
//   処理: [1: 内容マニフェストから内容IDを再計算して候補の内容IDと比べる] [2: 対局IDと系列IDの集合をマニフェストと比べる],
//   引数: [candidate: 公開しようとする Dataset] [content: candidate の内容],
//   戻り値: [],
//   エラー: [一致しなければ std::invalid_argument],
//   副作用: [なし]
// }
void require_matching_content(const LineageNode& candidate, const ContentManifest& content) {
    if (compute_content_id(content) != candidate.content_id) {
        throw std::invalid_argument("content_id が内容と一致しません");
    }
    if (sorted_unique(candidate.game_ids) != sorted_unique(content.game_ids) ||
        sorted_unique(candidate.series_ids) != sorted_unique(content.series_ids)) {
        throw std::invalid_argument("対局IDまたは系列IDが内容と一致しません");
    }
}

} // namespace

ShardDigest make_shard_digest(std::string_view shard_id, std::string_view bytes, std::uint64_t record_count) {
    if (!is_valid_token(shard_id)) {
        throw std::invalid_argument("shard_id の形式が不正です");
    }
    return ShardDigest{std::string(shard_id), sha256_hex(bytes), record_count};
}

std::string canonical_content_text(const ContentManifest& manifest) {
    auto shards = manifest.shards;
    std::sort(shards.begin(), shards.end(), shard_before);
    std::set<std::string> shard_ids;
    for (const auto& shard : shards) {
        if (!is_valid_token(shard.shard_id)) {
            throw std::invalid_argument("shard_id の形式が不正です");
        }
        if (!shard_ids.insert(shard.shard_id).second) {
            throw std::invalid_argument("shard_id が重複しています");
        }
        if (!is_lower_hex64(shard.sha256)) {
            throw std::invalid_argument("shard の sha256 は小文字16進64桁である必要があります");
        }
    }
    std::string text{kContentHeader};
    text += "\n";
    for (const auto& shard : shards) {
        text += "shard " + shard.shard_id + " " + shard.sha256 + " " + std::to_string(shard.record_count) + "\n";
    }
    for (const auto& game_id : sorted_unique(manifest.game_ids)) {
        text += "game " + game_id + "\n";
    }
    for (const auto& series_id : sorted_unique(manifest.series_ids)) {
        text += "series " + series_id + "\n";
    }
    return text;
}

std::string compute_content_id(const ContentManifest& manifest) {
    return "sha256:" + sha256_hex(canonical_content_text(manifest));
}

PublishResult decide_publish(std::span<const LineageNode> published, const LineageNode& candidate,
                             const ContentManifest& candidate_content,
                             const std::map<std::string, std::uint64_t>& source_limits) {
    // 形式だけを先に検査する。親は後で公開済みの集合に照らして確かめる。
    LineageNode probe = candidate;
    probe.parent_ids.clear();
    validate_lineage_nodes(std::span<const LineageNode>(&probe, 1));
    // 内容IDは呼び出し側の文字列を信用せず、内容から再計算して照合する。
    require_matching_content(candidate, candidate_content);
    std::set<std::string> published_ids;
    for (const auto& node : published) {
        published_ids.insert(node.dataset_id);
    }
    std::set<std::string> parents;
    for (const auto& parent : candidate.parent_ids) {
        if (parent == candidate.dataset_id) {
            throw std::invalid_argument("Dataset が自分自身を親に持つことはできません");
        }
        if (!parents.insert(parent).second) {
            throw std::invalid_argument("同じ親が重複しています");
        }
        if (published_ids.count(parent) == 0) {
            throw std::invalid_argument("親 Dataset が公開済みにありません");
        }
    }

    // 同じIDは、同一内容なら何もせず、内容が違えば拒否する。
    for (const auto& node : published) {
        if (node.dataset_id == candidate.dataset_id) {
            if (serialize_record(node) == serialize_record(candidate)) {
                return {PublishDecision::already_published, ""};
            }
            return {PublishDecision::rejected_id_conflict, candidate.dataset_id};
        }
    }
    // 新しい ID の候補は、件数が内容と一致しなければ受け付けない。
    require_matching_record_count(candidate, candidate_content);
    // 同じ内容が別IDで既にあれば拒否する（同一内容別IDを作らない）。
    for (const auto& node : published) {
        if (node.content_id == candidate.content_id) {
            return {PublishDecision::rejected_duplicate_content, node.dataset_id};
        }
    }
    // 候補を含めて漏洩を調べ、候補に関係するものがあれば拒否する。
    std::vector<LineageNode> combined(published.begin(), published.end());
    combined.push_back(candidate);
    for (const auto& finding : find_leak_findings(combined)) {
        if (finding.dataset_a == candidate.dataset_id || finding.dataset_b == candidate.dataset_id) {
            const std::string other = finding.dataset_a == candidate.dataset_id ? finding.dataset_b : finding.dataset_a;
            return {PublishDecision::rejected_leakage, finding.kind + ":" + other};
        }
    }
    // 上限は候補と同じ source_type だけを見る。別の種類の超過は、この公開を止めない。
    const auto limit = source_limits.find(candidate.source_type);
    if (limit != source_limits.end() && !check_source_quota(combined, {{limit->first, limit->second}}).empty()) {
        return {PublishDecision::rejected_quota, candidate.source_type};
    }
    return {PublishDecision::published, ""};
}

std::string serialize_record(const LineageNode& node) {
    if (!is_valid_registry_id(node.dataset_id)) {
        throw std::invalid_argument("dataset_id の形式が不正です");
    }
    if (!is_valid_content_id(node.content_id)) {
        throw std::invalid_argument("content_id の形式が不正です");
    }
    if (!is_allowed_source(node.source_type)) {
        throw std::invalid_argument("source_type が許可されていません");
    }
    std::vector<std::string> parents = node.parent_ids;
    for (const auto& parent : parents) {
        if (!is_valid_registry_id(parent)) {
            throw std::invalid_argument("親の dataset_id の形式が不正です");
        }
    }
    std::sort(parents.begin(), parents.end());
    if (std::adjacent_find(parents.begin(), parents.end()) != parents.end()) {
        throw std::invalid_argument("同じ親が重複しています");
    }
    const auto games = sorted_unique(node.game_ids);
    const auto series = sorted_unique(node.series_ids);

    std::string text{kRecordHeader};
    text += "\n";
    text += "id " + node.dataset_id + "\n";
    text += "role " + std::string(role_name(node.role)) + "\n";
    text += "source " + node.source_type + "\n";
    text += "content " + node.content_id + "\n";
    text += "records " + std::to_string(node.record_count) + "\n";
    text += "parents " + std::to_string(parents.size()) + "\n";
    for (const auto& parent : parents) {
        text += "parent " + parent + "\n";
    }
    text += "games " + std::to_string(games.size()) + "\n";
    for (const auto& game_id : games) {
        text += "game " + game_id + "\n";
    }
    text += "series " + std::to_string(series.size()) + "\n";
    for (const auto& series_id : series) {
        text += "series-id " + series_id + "\n";
    }
    text += "end\n";
    return text;
}

std::optional<LineageNode> parse_record(std::string_view text) {
    // 改行で終わらない行は壊れているとみなす。
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        const auto end = text.find('\n', start);
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    std::size_t index = 0;
    // 指定の接頭辞の行を1つ読み、残りの値を返す。合わなければ nullopt。
    auto take = [&](std::string_view prefix) -> std::optional<std::string_view> {
        if (index >= lines.size()) {
            return std::nullopt;
        }
        const auto line = lines[index];
        if (line.size() < prefix.size() || line.substr(0, prefix.size()) != prefix) {
            return std::nullopt;
        }
        ++index;
        return line.substr(prefix.size());
    };
    // 件数の行を読み、件数に続く値を個数ぶん valid で検査しながら返す。
    auto take_list = [&](std::string_view count_prefix, std::string_view item_prefix, bool (*valid)(std::string_view),
                         std::vector<std::string>& items) -> bool {
        const auto count_text = take(count_prefix);
        std::uint64_t count = 0;
        if (!count_text || !parse_u64(*count_text, count) || count > lines.size()) {
            return false;
        }
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto value = take(item_prefix);
            if (!value || !valid(*value)) {
                return false;
            }
            items.emplace_back(*value);
        }
        return std::is_sorted(items.begin(), items.end()) &&
               std::adjacent_find(items.begin(), items.end()) == items.end();
    };

    LineageNode node;
    const auto header = take(kRecordHeader);
    if (!header || !header->empty()) {
        return std::nullopt;
    }
    const auto id = take("id ");
    if (!id || !is_valid_registry_id(*id)) {
        return std::nullopt;
    }
    node.dataset_id = std::string(*id);
    const auto role = take("role ");
    const auto parsed_role = role ? parse_role(*role) : std::nullopt;
    if (!parsed_role) {
        return std::nullopt;
    }
    node.role = *parsed_role;
    const auto source = take("source ");
    if (!source || !is_allowed_source(*source)) {
        return std::nullopt;
    }
    node.source_type = std::string(*source);
    const auto content = take("content ");
    if (!content || !is_valid_content_id(*content)) {
        return std::nullopt;
    }
    node.content_id = std::string(*content);
    const auto records = take("records ");
    if (!records || !parse_u64(*records, node.record_count)) {
        return std::nullopt;
    }
    if (!take_list("parents ", "parent ", is_valid_registry_id, node.parent_ids)) {
        return std::nullopt;
    }
    if (!take_list("games ", "game ", is_valid_token, node.game_ids)) {
        return std::nullopt;
    }
    if (!take_list("series ", "series-id ", is_valid_token, node.series_ids)) {
        return std::nullopt;
    }
    // 最後は end の行だけで終わっていなければ壊れているとみなす。
    const auto end_line = take("end");
    if (!end_line || !end_line->empty() || index != lines.size()) {
        return std::nullopt;
    }
    return node;
}

std::vector<PublishStep> build_publish_steps(const LineageNode& node, bool sync_before_rename) {
    const std::string temporary = node.dataset_id + std::string(kTemporarySuffix);
    const std::string final_name = node.dataset_id + std::string(kRecordSuffix);
    const std::string text = serialize_record(node);
    std::vector<PublishStep> steps;
    steps.push_back({PublishStepKind::create_file, temporary, "", text});
    if (sync_before_rename) {
        steps.push_back({PublishStepKind::sync_file, temporary, "", ""});
        steps.push_back({PublishStepKind::rename_file, temporary, final_name, ""});
    } else {
        steps.push_back({PublishStepKind::rename_file, temporary, final_name, ""});
        steps.push_back({PublishStepKind::sync_file, final_name, "", ""});
    }
    return steps;
}

void apply_step(DiskModel& disk, const PublishStep& step) {
    switch (step.kind) {
    case PublishStepKind::create_file:
        disk.live[step.name] = step.content;
        disk.synced.erase(step.name);
        return;
    case PublishStepKind::sync_file: {
        const auto live = disk.live.find(step.name);
        if (live != disk.live.end()) {
            disk.synced[step.name] = live->second;
        }
        return;
    }
    case PublishStepKind::rename_file: {
        const auto live = disk.live.find(step.name);
        if (live == disk.live.end()) {
            return;
        }
        // 既存の最終名は上書きしない。上書きが必要なら呼び出し側が別の手順にする。
        if (disk.live.count(step.target) != 0) {
            throw std::runtime_error("変更先の名前が既にあるため名前を変えられません");
        }
        // 名前の変更は、永続化済みの内容があればそれも一緒に移す。
        const std::string content = live->second;
        disk.live.erase(live);
        disk.live[step.target] = content;
        const auto synced = disk.synced.find(step.name);
        if (synced != disk.synced.end()) {
            const std::string durable = synced->second;
            disk.synced.erase(synced);
            disk.synced[step.target] = durable;
        } else {
            disk.synced.erase(step.target);
        }
        return;
    }
    }
}

RecoveryReport simulate_crash_after(std::span<const PublishStep> steps, std::size_t crash_after) {
    DiskModel disk;
    const std::size_t count = std::min(crash_after, steps.size());
    for (std::size_t i = 0; i < count; ++i) {
        apply_step(disk, steps[i]);
    }
    // 電源断後は、名前は残るが永続化していない内容は空になる（最悪条件）。
    RecoveryReport report;
    for (const auto& entry : disk.live) {
        const std::string& name = entry.first;
        const auto synced = disk.synced.find(name);
        const std::string durable = synced == disk.synced.end() ? std::string() : synced->second;
        if (name.size() >= kTemporarySuffix.size() &&
            name.compare(name.size() - kTemporarySuffix.size(), kTemporarySuffix.size(), kTemporarySuffix) == 0) {
            ++report.removed_temporary;
            continue;
        }
        if (name.size() <= kRecordSuffix.size() ||
            name.compare(name.size() - kRecordSuffix.size(), kRecordSuffix.size(), kRecordSuffix) != 0) {
            ++report.corrupt_count;
            continue;
        }
        const std::string stem = name.substr(0, name.size() - kRecordSuffix.size());
        auto node = parse_record(durable);
        if (node && node->dataset_id == stem) {
            report.visible.push_back(std::move(*node));
        } else {
            ++report.corrupt_count;
        }
    }
    return report;
}

} // namespace kadoka::dataset
