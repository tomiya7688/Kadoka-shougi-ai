#include "kadoka/tears_golem/regret_core.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace kadoka::tears_golem {
namespace {

// 先頭の版ヘッダ。regret model と average strategy model を取り違えないよう別の文字列にする。
constexpr std::string_view kRegretMagic = "KTG-REGRET-ARTIFACT\t1";
constexpr std::string_view kAverageMagic = "KTG-AVERAGE-ARTIFACT\t1";

// {
//   責務: [split_by: 文字列を区切り文字で分ける（空の断片も残す）],
//   処理: [1: 区切り文字の位置で切る] [2: 末尾の断片も含めて返す],
//   引数: [text: 分ける文字列] [separator: 区切り文字],
//   戻り値: [parts: 断片の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string_view> split_by(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = text.find(separator, start);
        if (pos == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

// {
//   責務: [parse_finite_double: 文字列全体を有限の実数として読む],
//   処理: [1: strtod で読み、全体が消費されたか確かめる] [2: 有限かを確かめる],
//   引数: [token: 読む文字列],
//   戻り値: [value: 読んだ値],
//   副作用: [なし],
//   エラー: [空・途中で止まる・非有限は std::invalid_argument]
// }
double parse_finite_double(std::string_view token) {
    const std::string buffer(token);
    char* end = nullptr;
    const double value = std::strtod(buffer.c_str(), &end);
    if (buffer.empty() || end != buffer.c_str() + buffer.size() || !std::isfinite(value)) {
        throw std::invalid_argument("数値が有限の実数ではありません");
    }
    return value;
}

// {
//   責務: [parse_u64: 文字列全体を10進の非負整数として読む],
//   処理: [1: from_chars で読み、全体が消費されたか確かめる],
//   引数: [token: 読む文字列],
//   戻り値: [value: 読んだ値],
//   副作用: [なし],
//   エラー: [不正な文字列は std::invalid_argument]
// }
std::uint64_t parse_u64(std::string_view token) {
    std::uint64_t value = 0;
    const char* first = token.data();
    const char* last = token.data() + token.size();
    const auto result = std::from_chars(first, last, value);
    if (token.empty() || result.ec != std::errc() || result.ptr != last) {
        throw std::invalid_argument("非負整数として読めません");
    }
    return value;
}

// {
//   責務: [format_double: 値を往復で同じ値に戻せる形で書く],
//   処理: [1: %.17g で書式化する],
//   引数: [value: 書く値],
//   戻り値: [text: 書式化した文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

// {
//   責務: [check_token: 識別子や版名がタブと改行を含まない空でない文字列かを検査する],
//   処理: [1: 空でないことを確かめる] [2: タブ・改行・空白を含まないことを確かめる],
//   引数: [text: 検査する文字列] [what: 項目名（エラー文用）],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正なら std::invalid_argument]
// }
void check_token(std::string_view text, std::string_view what) {
    if (text.empty() || text.find_first_of("\t\n\r ") != std::string_view::npos) {
        throw std::invalid_argument(std::string(what) + " は空でなく、空白や区切り文字を含めません");
    }
}

// {
//   責務: [serialize_table: 表の一方の数列を artifact の本文にする],
//   処理: [1: 版ヘッダと meta を書く] [2: 識別子順に各項目を entry 行として書く] [3: regret が真なら累積後悔、偽なら平均戦略を書く],
//   引数: [magic: 版ヘッダ] [table: 表] [meta: 付随情報] [regret: 累積後悔を書くなら true],
//   戻り値: [text: artifact の本文],
//   副作用: [なし],
//   エラー: [識別子や版名が不正なら std::invalid_argument]
// }
std::string serialize_table(std::string_view magic, const RegretTable& table, const ArtifactMeta& meta, bool regret) {
    check_token(meta.game_adapter, "game_adapter");
    std::string out;
    out += magic;
    out += '\n';
    out += "game_adapter\t" + meta.game_adapter + "\n";
    out += "variant\t" + std::string(variant_name(meta.variant)) + "\n";
    out += "iteration\t" + std::to_string(meta.iteration) + "\n";
    for (const auto& [key, entry] : table.entries()) {
        check_token(key, "情報集合の識別子");
        const std::vector<double>& values = regret ? entry.regret_sum : entry.strategy_sum;
        out += "entry\t" + key + "\t";
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i > 0) {
                out += ' ';
            }
            out += format_double(values[i]);
        }
        out += '\n';
    }
    return out;
}

// {
//   責務: [parse_table: artifact の本文を表に読み込む（regret が真なら累積後悔、偽なら平均戦略へ入れる）],
//   処理: [1: 末尾の改行を確かめ、版ヘッダと meta の4行を検査する] [2: entry 行を1行ずつ読み、識別子の重複と行動数の不一致を拒否する] [3: 値の範囲を検査して表へ入れる],
//   引数: [text: artifact の本文] [magic: 期待する版ヘッダ] [meta: 読み込んだ付随情報の書き出し先] [regret: 累積後悔へ入れるなら true],
//   戻り値: [table: 読み込んだ表],
//   副作用: [meta に値を書く],
//   エラー: [形式・値・版が不正なら std::invalid_argument]
// }
RegretTable parse_table(std::string_view text, std::string_view magic, ArtifactMeta& meta, bool regret) {
    if (text.empty() || text.back() != '\n') {
        throw std::invalid_argument("artifact が末尾の改行で終わっていません（切り詰めの疑い）");
    }
    const std::vector<std::string_view> lines = split_by(text.substr(0, text.size() - 1), '\n');
    if (lines.size() < 4 || lines[0] != magic) {
        throw std::invalid_argument("artifact の版ヘッダが一致しません");
    }
    if (!lines[1].starts_with("game_adapter\t") || !lines[2].starts_with("variant\t") ||
        !lines[3].starts_with("iteration\t")) {
        throw std::invalid_argument("artifact の meta 行が不正です");
    }
    meta.game_adapter = std::string(lines[1].substr(13));
    check_token(meta.game_adapter, "game_adapter");
    meta.variant = parse_variant(lines[2].substr(8));
    meta.iteration = parse_u64(lines[3].substr(10));

    RegretTable table;
    for (std::size_t i = 4; i < lines.size(); ++i) {
        const std::vector<std::string_view> fields = split_by(lines[i], '\t');
        if (fields.size() != 3 || fields[0] != "entry" || fields[1].empty()) {
            throw std::invalid_argument("entry 行の形式が不正です");
        }
        const std::string key(fields[1]);
        if (table.find(key) != nullptr) {
            throw std::invalid_argument("情報集合の識別子が重複しています");
        }
        const std::vector<std::string_view> tokens = split_by(fields[2], ' ');
        InfoSetEntry& entry = table.ensure(key, tokens.size());
        for (std::size_t a = 0; a < tokens.size(); ++a) {
            const double value = parse_finite_double(tokens[a]);
            if (!regret && value < 0.0) {
                throw std::invalid_argument("平均戦略の累積は0以上である必要があります");
            }
            if (regret) {
                entry.regret_sum[a] = value;
            } else {
                entry.strategy_sum[a] = value;
            }
        }
    }
    return table;
}

} // namespace

std::string_view variant_name(RegretVariant variant) noexcept {
    switch (variant) {
    case RegretVariant::kVanilla:
        return "vanilla";
    case RegretVariant::kCfrPlus:
        return "cfr_plus";
    case RegretVariant::kDiscounted:
        return "discounted";
    }
    return "vanilla";
}

RegretVariant parse_variant(std::string_view name) {
    if (name == "vanilla") {
        return RegretVariant::kVanilla;
    }
    if (name == "cfr_plus") {
        return RegretVariant::kCfrPlus;
    }
    if (name == "discounted") {
        return RegretVariant::kDiscounted;
    }
    throw std::invalid_argument("未知の更新則です");
}

void validate_cfr_config(const CfrConfig& config) {
    const double values[] = {config.dcfr_alpha, config.dcfr_beta, config.dcfr_gamma};
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0) {
            throw std::invalid_argument("DCFR の割引指数は0以上の有限値である必要があります");
        }
    }
}

std::vector<double> regret_matching(std::span<const double> regrets) {
    std::vector<double> probabilities(regrets.size(), 0.0);
    if (regrets.empty()) {
        return probabilities;
    }
    double positive_sum = 0.0;
    for (const double regret : regrets) {
        if (regret > 0.0) {
            positive_sum += regret;
        }
    }
    for (std::size_t i = 0; i < regrets.size(); ++i) {
        if (positive_sum > 0.0) {
            probabilities[i] = regrets[i] > 0.0 ? regrets[i] / positive_sum : 0.0;
        } else {
            // 正の後悔が無い時は一様に選ぶ（既定の探索の出発点）。
            probabilities[i] = 1.0 / static_cast<double>(regrets.size());
        }
    }
    return probabilities;
}

double dcfr_positive_factor(std::uint64_t iteration, double alpha) noexcept {
    const double power = std::pow(static_cast<double>(iteration), alpha);
    return power / (power + 1.0);
}

double dcfr_negative_factor(std::uint64_t iteration, double beta) noexcept {
    const double power = std::pow(static_cast<double>(iteration), beta);
    return power / (power + 1.0);
}

double dcfr_strategy_factor(std::uint64_t iteration, double gamma) noexcept {
    const double t = static_cast<double>(iteration);
    return std::pow(t / (t + 1.0), gamma);
}

InfoSetEntry& RegretTable::ensure(const std::string& key, std::size_t action_count) {
    if (action_count == 0) {
        throw std::invalid_argument("行動数は1以上である必要があります");
    }
    const auto [it, inserted] = entries_.try_emplace(key);
    if (inserted) {
        it->second.regret_sum.assign(action_count, 0.0);
        it->second.strategy_sum.assign(action_count, 0.0);
    } else if (it->second.regret_sum.size() != action_count) {
        throw std::invalid_argument("既存の情報集合と行動数が一致しません");
    }
    return it->second;
}

const InfoSetEntry* RegretTable::find(const std::string& key) const {
    const auto it = entries_.find(key);
    return it == entries_.end() ? nullptr : &it->second;
}

const std::map<std::string, InfoSetEntry>& RegretTable::entries() const noexcept {
    return entries_;
}

std::map<std::string, InfoSetEntry>& RegretTable::mutable_entries() noexcept {
    return entries_;
}

std::string serialize_regret_artifact(const RegretTable& table, const ArtifactMeta& meta) {
    return serialize_table(kRegretMagic, table, meta, true);
}

std::string serialize_average_artifact(const RegretTable& table, const ArtifactMeta& meta) {
    return serialize_table(kAverageMagic, table, meta, false);
}

RegretTable load_regret_artifact(std::string_view text, ArtifactMeta& meta) {
    return parse_table(text, kRegretMagic, meta, true);
}

RegretTable load_average_artifact(std::string_view text, ArtifactMeta& meta) {
    return parse_table(text, kAverageMagic, meta, false);
}

TuningSheet parse_tuning_sheet(std::string_view text) {
    TuningSheet sheet;
    std::set<std::string> seen;
    for (const std::string_view line : split_by(text, '\n')) {
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            throw std::invalid_argument("調整シートの行は key=value 形式である必要があります");
        }
        const std::string key(line.substr(0, eq));
        const std::string_view value = line.substr(eq + 1);
        if (!seen.insert(key).second) {
            throw std::invalid_argument("調整シートのキーが重複しています");
        }
        if (key == "variant") {
            sheet.cfr.variant = parse_variant(value);
        } else if (key == "dcfr_alpha") {
            sheet.cfr.dcfr_alpha = parse_finite_double(value);
        } else if (key == "dcfr_beta") {
            sheet.cfr.dcfr_beta = parse_finite_double(value);
        } else if (key == "dcfr_gamma") {
            sheet.cfr.dcfr_gamma = parse_finite_double(value);
        } else if (key == "reanalysis_capacity") {
            sheet.reanalysis_capacity = static_cast<std::size_t>(parse_u64(value));
        } else if (key == "evidence") {
            sheet.evidence = std::string(value);
        } else {
            throw std::invalid_argument("未知の調整キーです");
        }
    }
    validate_cfr_config(sheet.cfr);
    return sheet;
}

} // namespace kadoka::tears_golem
