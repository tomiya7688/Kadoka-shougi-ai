#include "kadoka/auto_cfr/auto_cfr.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace kadoka::auto_cfr {
namespace {

namespace json = kadoka::shogi::json;
using json::Kind;
using json::Node;

constexpr std::array<std::string_view, 3> kRegretNames{"vanilla", "cfr_plus", "discounted"};
constexpr std::array<std::string_view, 3> kWeightingNames{"uniform", "visit_count", "prior"};
constexpr std::array<std::string_view, 3> kCombinationNames{"mean", "minimum", "geometric_mean"};
constexpr std::array<std::string_view, 2> kTimeNames{"fixed_budget", "uncertainty_weighted"};
constexpr std::array<std::string_view, kFieldCount> kFieldNames{"regret_update_rule", "candidate_weighting",
                                                                "confidence_combination", "time_allocation",
                                                                "dataset_sampling_weight"};

/* 読み込む manifest の上限。入れ子の深さは既定より浅く抑える。 */
constexpr std::size_t kMaxManifestBytes = std::size_t{1} << 20;
constexpr std::size_t kMaxJsonDepth = 8;

using RuleKey = std::array<std::size_t, kFieldCount>;

/* {
  "責務": { "format_double": "有限の実数を、読み戻すと同じ値になる最短の文字列にする" },
  "引数": { "value": "書く値（有限であること）" },
  "戻り値": { "text": "最短表記の文字列" },
  "エラー": { "std::runtime_error": "変換に失敗した" }
} */
std::string format_double(double value) {
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (error != std::errc{}) {
        throw std::runtime_error("数値を文字列にできません");
    }
    return std::string(buffer.data(), end);
}

/* {
  "責務": { "rule_key": "ルールを候補番号の並びに変換し、評価のキャッシュの鍵にする" },
  "引数": { "rule": "ルール" },
  "戻り値": { "key": "項目ごとの候補番号" }
} */
RuleKey rule_key(const RuleSet& rule) {
    RuleKey key{};
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        key[index] = option_index(rule, static_cast<Field>(index));
    }
    return key;
}

/* {
  "責務": { "validate_config": "探索の設定が実行できる値かを検査する" },
  "処理": ["候補数が1以上かを検査する", "min_gain が有限かを検査する"],
  "引数": { "config": "検査する設定" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "候補数が0、または min_gain が非有限" }
} */
void validate_config(const SearchConfig& config) {
    if (config.candidates_per_round == 0) {
        throw std::invalid_argument("candidates_per_round は1以上であること");
    }
    if (!std::isfinite(config.min_gain)) {
        throw std::invalid_argument("min_gain は有限であること");
    }
}

/* {
  "責務": { "require_games": "ゲームの一覧が空でないことを確認する" },
  "引数": { "games": "検査する一覧", "name": "エラーに含める名前" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "空の一覧" }
} */
void require_games(std::span<const std::string> games, std::string_view name) {
    if (games.empty()) {
        throw std::invalid_argument(std::string(name) + " が空です");
    }
}

/* {
  "責務": { "require_disjoint": "訓練ゲームと held-out ゲームに同じ識別子がないことを確認する（リークの防止）" },
  "処理": ["両方を整列して共通部分を求める", "共通があれば拒否する"],
  "引数": { "training_games": "訓練ゲーム", "held_out_games": "held-out ゲーム" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "同じ識別子が両方にある" }
} */
void require_disjoint(std::span<const std::string> training_games, std::span<const std::string> held_out_games) {
    std::vector<std::string> training(training_games.begin(), training_games.end());
    std::vector<std::string> held_out(held_out_games.begin(), held_out_games.end());
    std::sort(training.begin(), training.end());
    std::sort(held_out.begin(), held_out.end());
    std::vector<std::string> common;
    std::set_intersection(training.begin(), training.end(), held_out.begin(), held_out.end(),
                          std::back_inserter(common));
    if (!common.empty()) {
        throw std::invalid_argument("訓練ゲームと held-out ゲームに同じ識別子があります");
    }
}

/* {
  "責務": { "evaluate_checked": "評価器を呼び、戻り値が0以上1以下の有限値であることを確かめる" },
  "処理": ["評価器を呼ぶ", "範囲と有限性を検査する"],
  "引数": { "evaluate": "ゲーム評価器", "rule": "評価するルール", "games": "評価に使うゲーム" },
  "戻り値": { "score": "平均の勝率" },
  "エラー": { "std::runtime_error": "評価値が範囲外または非有限" }
} */
double evaluate_checked(const GameEvaluator& evaluate, const RuleSet& rule, std::span<const std::string> games) {
    const double score = evaluate(rule, games);
    if (!std::isfinite(score) || score < 0.0 || score > 1.0) {
        throw std::runtime_error("評価値は0以上1以下の有限値であること");
    }
    return score;
}

/* {
  "責務": { "uniform_below": "0以上 n 未満の一様な整数を、標準の乱数の出力から決まる方法で作る" },
  "処理": ["mt19937_64 の出力を n で割った余りを返す（実装に依存する分布を使わず、同じ seed で同じ列にする）"],
  "引数": { "rng": "乱数生成器（状態が進む）", "n": "上限（1以上）" },
  "戻り値": { "value": "0以上 n 未満の整数" },
  "副作用": { "乱数": "rng の状態が進む" }
} */
std::uint64_t uniform_below(std::mt19937_64& rng, std::uint64_t n) {
    return rng() % n;
}

/* {
  "責務": { "unsigned_of": "JSON の数値を非負の整数として読む" },
  "引数": { "node": "数値の節点" },
  "戻り値": { "value": "整数値" },
  "エラー": { "std::runtime_error": "数値でない、または整数でない" }
} */
std::uint64_t unsigned_of(const Node& node) {
    if (node.kind != Kind::Number) {
        throw std::runtime_error("整数であるべき項目が数値ではありません");
    }
    std::uint64_t value = 0;
    const char* begin = node.text.data();
    const char* end = begin + node.text.size();
    const auto [ptr, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || ptr != end) {
        throw std::runtime_error("整数として読めません");
    }
    return value;
}

/* {
  "責務": { "number_of": "JSON の有限な実数を読む" },
  "引数": { "node": "数値の節点" },
  "戻り値": { "value": "実数値" },
  "エラー": { "std::runtime_error": "数値でない、または読めない、非有限" }
} */
double number_of(const Node& node) {
    if (node.kind != Kind::Number) {
        throw std::runtime_error("実数であるべき項目が数値ではありません");
    }
    double value = 0.0;
    const char* begin = node.text.data();
    const char* end = begin + node.text.size();
    const auto [ptr, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || ptr != end || !std::isfinite(value)) {
        throw std::runtime_error("有限な実数として読めません");
    }
    return value;
}

/* {
  "責務": { "member": "オブジェクトから必須の項目を取り出す" },
  "引数": { "object": "オブジェクトの節点", "key": "項目名" },
  "戻り値": { "node": "項目の節点" },
  "エラー": { "std::runtime_error": "オブジェクトでない、または項目がない" }
} */
const Node& member(const Node& object, std::string_view key) {
    if (object.kind != Kind::Object) {
        throw std::runtime_error("オブジェクトであるべき箇所がオブジェクトではありません");
    }
    const Node* found = object.find(key);
    if (found == nullptr) {
        throw std::runtime_error("manifest に欠けている項目: " + std::string(key));
    }
    return *found;
}

/* {
  "責務": { "find_option": "保存形式の名前から項目の候補番号を探す" },
  "引数": { "field": "探索空間の項目", "name": "候補の名前" },
  "戻り値": { "index": "候補番号" },
  "エラー": { "std::runtime_error": "未知の名前" }
} */
std::size_t find_option(Field field, std::string_view name) {
    for (std::size_t index = 0; index < option_count(field); ++index) {
        if (option_name(field, index) == name) {
            return index;
        }
    }
    throw std::runtime_error("未知の候補: " + std::string(name));
}

/* {
  "責務": { "rule_from_node": "manifest の candidate の節点からルールを読む" },
  "処理": ["5項目それぞれの名前を候補番号に戻す", "既定のルールから順に置き換える"],
  "引数": { "node": "ルールのオブジェクトの節点" },
  "戻り値": { "rule": "読み戻したルール" },
  "エラー": { "std::runtime_error": "項目の欠落・未知の名前" }
} */
RuleSet rule_from_node(const Node& node) {
    RuleSet rule{};
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        const Field field = static_cast<Field>(index);
        const Node& value = member(node, field_name(field));
        if (value.kind != Kind::String) {
            throw std::runtime_error("候補の名前は文字列であるべきです");
        }
        rule = with_option(rule, field, find_option(field, value.text));
    }
    return rule;
}

/* {
  "責務": { "append_json_string": "文字列を JSON の文字列として安全に追記する" },
  "処理": ["引用符・バックスラッシュ・制御文字をエスケープする", "それ以外の UTF-8 はそのまま書く"],
  "引数": { "out": "追記先", "text": "書く文字列" },
  "戻り値": {},
  "副作用": { "out": "文字列を追記する" }
} */
void append_json_string(std::string& out, std::string_view text) {
    constexpr char kHex[] = "0123456789abcdef";
    out.push_back('"');
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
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
            if (c < 0x20) {
                out += "\\u00";
                out.push_back(kHex[c >> 4]);
                out.push_back(kHex[c & 0x0F]);
            } else {
                out.push_back(raw);
            }
        }
    }
    out.push_back('"');
}

/* {
  "責務": { "append_rule": "ルールを項目ごとに名前で書いた JSON オブジェクトを追記する" },
  "引数": { "out": "追記先", "rule": "書くルール", "indent": "各行の字下げ" },
  "戻り値": {},
  "副作用": { "out": "文字列を追記する" }
} */
void append_rule(std::string& out, const RuleSet& rule, std::string_view indent) {
    out += "{\n";
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        const Field field = static_cast<Field>(index);
        out += indent;
        out += "  \"" + field_name(field) + "\": ";
        append_json_string(out, option_name(field, option_index(rule, field)));
        out += index + 1 < kFieldCount ? ",\n" : "\n";
    }
    out += indent;
    out += "}";
}

} /* namespace */

std::size_t option_count(Field field) {
    switch (field) {
    case Field::regret_update_rule:
        return kRegretNames.size();
    case Field::candidate_weighting:
        return kWeightingNames.size();
    case Field::confidence_combination:
        return kCombinationNames.size();
    case Field::time_allocation:
        return kTimeNames.size();
    case Field::dataset_sampling_weight:
        return kSamplingWeightOptions.size();
    }
    throw std::invalid_argument("未知の探索項目です");
}

std::string option_name(Field field, std::size_t index) {
    if (index >= option_count(field)) {
        throw std::invalid_argument("候補の番号が範囲外です");
    }
    switch (field) {
    case Field::regret_update_rule:
        return std::string(kRegretNames[index]);
    case Field::candidate_weighting:
        return std::string(kWeightingNames[index]);
    case Field::confidence_combination:
        return std::string(kCombinationNames[index]);
    case Field::time_allocation:
        return std::string(kTimeNames[index]);
    case Field::dataset_sampling_weight:
        return format_double(kSamplingWeightOptions[index]);
    }
    throw std::invalid_argument("未知の探索項目です");
}

std::string field_name(Field field) {
    return std::string(kFieldNames[static_cast<std::size_t>(field)]);
}

Field parse_field(std::string_view name) {
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        if (kFieldNames[index] == name) {
            return static_cast<Field>(index);
        }
    }
    throw std::invalid_argument("未知の探索項目: " + std::string(name));
}

std::size_t option_index(const RuleSet& rule, Field field) {
    switch (field) {
    case Field::regret_update_rule:
        return static_cast<std::size_t>(rule.regret_update_rule);
    case Field::candidate_weighting:
        return static_cast<std::size_t>(rule.candidate_weighting);
    case Field::confidence_combination:
        return static_cast<std::size_t>(rule.confidence_combination);
    case Field::time_allocation:
        return static_cast<std::size_t>(rule.time_allocation);
    case Field::dataset_sampling_weight:
        for (std::size_t index = 0; index < kSamplingWeightOptions.size(); ++index) {
            if (kSamplingWeightOptions[index] == rule.dataset_sampling_weight) {
                return index;
            }
        }
        throw std::invalid_argument("サンプリング重みが探索空間の値ではありません");
    }
    throw std::invalid_argument("未知の探索項目です");
}

RuleSet with_option(const RuleSet& rule, Field field, std::size_t index) {
    if (index >= option_count(field)) {
        throw std::invalid_argument("候補の番号が範囲外です");
    }
    RuleSet next = rule;
    switch (field) {
    case Field::regret_update_rule:
        next.regret_update_rule = static_cast<RegretUpdateRule>(index);
        break;
    case Field::candidate_weighting:
        next.candidate_weighting = static_cast<CandidateWeighting>(index);
        break;
    case Field::confidence_combination:
        next.confidence_combination = static_cast<ConfidenceCombination>(index);
        break;
    case Field::time_allocation:
        next.time_allocation = static_cast<TimeAllocation>(index);
        break;
    case Field::dataset_sampling_weight:
        next.dataset_sampling_weight = kSamplingWeightOptions[index];
        break;
    }
    return next;
}

void validate_rule_set(const RuleSet& rule) {
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        const Field field = static_cast<Field>(index);
        if (field != Field::dataset_sampling_weight && option_index(rule, field) >= option_count(field)) {
            throw std::invalid_argument("列挙値が探索空間の外です");
        }
    }
    (void)option_index(rule, Field::dataset_sampling_weight);
}

RuleSet propose_candidate(const RuleSet& base, const std::array<std::size_t, kFieldCount>& adoption_counts,
                          std::mt19937_64& rng) {
    validate_rule_set(base);

    /* 項目の重みは 1 + 過去の採用回数。採用された項目ほど選ばれやすくする（経験による調整）。 */
    std::uint64_t total = 0;
    for (const std::size_t count : adoption_counts) {
        total += 1 + static_cast<std::uint64_t>(count);
    }
    std::uint64_t ticket = uniform_below(rng, total);
    std::size_t chosen = 0;
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        const std::uint64_t weight = 1 + static_cast<std::uint64_t>(adoption_counts[index]);
        if (ticket < weight) {
            chosen = index;
            break;
        }
        ticket -= weight;
    }

    /* 選んだ項目では、現在と異なる候補を一様に選ぶ。 */
    const Field field = static_cast<Field>(chosen);
    const std::size_t current = option_index(base, field);
    const std::size_t count = option_count(field);
    const auto offset = static_cast<std::size_t>(uniform_below(rng, count - 1));
    const std::size_t next = offset < current ? offset : offset + 1;
    return with_option(base, field, next);
}

RuleManifest run_meta_search(const SearchConfig& config, std::span<const std::string> training_games,
                             std::span<const std::string> held_out_games, const GameEvaluator& evaluate) {
    validate_config(config);
    if (!evaluate) {
        throw std::invalid_argument("評価器がありません");
    }
    require_games(training_games, "訓練ゲーム");
    require_games(held_out_games, "held-out ゲーム");
    require_disjoint(training_games, held_out_games);

    RuleManifest manifest;
    manifest.config = config;
    manifest.training_game_count = training_games.size();
    manifest.held_out_game_ids.assign(held_out_games.begin(), held_out_games.end());
    std::sort(manifest.held_out_game_ids.begin(), manifest.held_out_game_ids.end());

    /* 探索は訓練ゲームだけで行う。held-out ゲームは最後の採否判定でだけ使う。 */
    std::mt19937_64 rng(config.seed);
    std::array<std::size_t, kFieldCount> counts{};
    std::map<RuleKey, double> cache;
    RuleSet current{};
    double current_score = evaluate_checked(evaluate, current, training_games);
    cache.emplace(rule_key(current), current_score);
    ++manifest.evaluations;

    for (std::size_t round = 0; round < config.rounds; ++round) {
        std::optional<RuleSet> best;
        double best_score = 0.0;
        for (std::size_t trial = 0; trial < config.candidates_per_round; ++trial) {
            const RuleSet candidate = propose_candidate(current, counts, rng);
            const RuleKey key = rule_key(candidate);
            double score = 0.0;
            const auto found = cache.find(key);
            if (found != cache.end()) {
                score = found->second;
            } else {
                score = evaluate_checked(evaluate, candidate, training_games);
                cache.emplace(key, score);
                ++manifest.evaluations;
            }
            if (!best.has_value() || score > best_score) {
                best = candidate;
                best_score = score;
            }
        }
        /* 世代の最良候補が現在より厳密に良い時だけ採用し、その項目の採用回数を増やす。 */
        if (best.has_value() && best_score > current_score) {
            const RuleKey from = rule_key(current);
            const RuleKey to = rule_key(*best);
            std::size_t changed = 0;
            for (std::size_t index = 0; index < kFieldCount; ++index) {
                if (from[index] != to[index]) {
                    changed = index;
                    break;
                }
            }
            const Field field = static_cast<Field>(changed);
            ++counts[changed];
            manifest.adoptions.push_back(Adoption{round, field, best_score});
            current = *best;
            current_score = best_score;
        }
    }
    manifest.training_score = current_score;
    manifest.candidate = current;

    /* 採否は held-out で決める。既定のルールと同じ、または採用が無い場合は比較せず不採用にする。 */
    manifest.baseline_held_out_score = evaluate_checked(evaluate, RuleSet{}, manifest.held_out_game_ids);
    if (manifest.adoptions.empty()) {
        manifest.candidate_held_out_score = manifest.baseline_held_out_score;
        manifest.accepted = false;
    } else {
        manifest.candidate_held_out_score = evaluate_checked(evaluate, current, manifest.held_out_game_ids);
        manifest.accepted = manifest.candidate_held_out_score - manifest.baseline_held_out_score > config.min_gain;
    }
    return manifest;
}

RuleSet active_rule(const RuleManifest& manifest) {
    return manifest.accepted ? manifest.candidate : RuleSet{};
}

std::string to_manifest_json(const RuleManifest& manifest) {
    for (const std::string& id : manifest.held_out_game_ids) {
        if (json::first_invalid_utf8_offset(id) != std::string_view::npos) {
            throw std::invalid_argument("ゲームの識別子が UTF-8 として不正です");
        }
    }

    std::string out;
    out += "{\n";
    out += "  \"schema_version\": " + std::to_string(manifest.schema_version) + ",\n";
    out += "  \"config\": {\n";
    out += "    \"seed\": " + std::to_string(manifest.config.seed) + ",\n";
    out += "    \"rounds\": " + std::to_string(manifest.config.rounds) + ",\n";
    out += "    \"candidates_per_round\": " + std::to_string(manifest.config.candidates_per_round) + ",\n";
    out += "    \"min_gain\": " + format_double(manifest.config.min_gain) + "\n";
    out += "  },\n";
    out += "  \"training_game_count\": " + std::to_string(manifest.training_game_count) + ",\n";
    out += "  \"held_out_game_ids\": [";
    for (std::size_t index = 0; index < manifest.held_out_game_ids.size(); ++index) {
        out += index == 0 ? "\n    " : ",\n    ";
        append_json_string(out, manifest.held_out_game_ids[index]);
    }
    out += manifest.held_out_game_ids.empty() ? "],\n" : "\n  ],\n";
    out += "  \"candidate\": ";
    append_rule(out, manifest.candidate, "  ");
    out += ",\n";
    out += std::string("  \"accepted\": ") + (manifest.accepted ? "true" : "false") + ",\n";
    out += "  \"scores\": {\n";
    out += "    \"training\": " + format_double(manifest.training_score) + ",\n";
    out += "    \"baseline_held_out\": " + format_double(manifest.baseline_held_out_score) + ",\n";
    out += "    \"candidate_held_out\": " + format_double(manifest.candidate_held_out_score) + "\n";
    out += "  },\n";
    out += "  \"evaluations\": " + std::to_string(manifest.evaluations) + ",\n";
    out += "  \"adoptions\": [";
    for (std::size_t index = 0; index < manifest.adoptions.size(); ++index) {
        const Adoption& adoption = manifest.adoptions[index];
        out += index == 0 ? "\n" : ",\n";
        out += "    { \"round\": " + std::to_string(adoption.round) + ", \"field\": ";
        append_json_string(out, field_name(adoption.field));
        out += ", \"training_score\": " + format_double(adoption.training_score) + " }";
    }
    out += manifest.adoptions.empty() ? "]\n" : "\n  ]\n";
    out += "}\n";
    return out;
}

RuleManifest from_manifest_json(std::string_view text) {
    json::ParseOptions options;
    options.max_depth = kMaxJsonDepth;
    options.max_input_bytes = kMaxManifestBytes;
    const Node root = json::parse(text, options);

    RuleManifest manifest;
    manifest.schema_version = static_cast<std::uint32_t>(unsigned_of(member(root, "schema_version")));
    if (manifest.schema_version != kManifestSchemaVersion) {
        throw std::runtime_error("未対応の manifest のバージョンです");
    }

    const Node& config = member(root, "config");
    manifest.config.seed = unsigned_of(member(config, "seed"));
    manifest.config.rounds = static_cast<std::size_t>(unsigned_of(member(config, "rounds")));
    manifest.config.candidates_per_round =
        static_cast<std::size_t>(unsigned_of(member(config, "candidates_per_round")));
    manifest.config.min_gain = number_of(member(config, "min_gain"));
    manifest.training_game_count = static_cast<std::size_t>(unsigned_of(member(root, "training_game_count")));

    const Node& ids = member(root, "held_out_game_ids");
    if (ids.kind != Kind::Array) {
        throw std::runtime_error("held_out_game_ids は配列であるべきです");
    }
    for (const Node& id : ids.values) {
        if (id.kind != Kind::String) {
            throw std::runtime_error("ゲームの識別子は文字列であるべきです");
        }
        manifest.held_out_game_ids.push_back(id.text);
    }

    manifest.candidate = rule_from_node(member(root, "candidate"));
    const Node& accepted = member(root, "accepted");
    if (accepted.kind != Kind::Boolean) {
        throw std::runtime_error("accepted は真偽値であるべきです");
    }
    manifest.accepted = accepted.boolean;

    const Node& scores = member(root, "scores");
    manifest.training_score = number_of(member(scores, "training"));
    manifest.baseline_held_out_score = number_of(member(scores, "baseline_held_out"));
    manifest.candidate_held_out_score = number_of(member(scores, "candidate_held_out"));
    manifest.evaluations = static_cast<std::size_t>(unsigned_of(member(root, "evaluations")));

    const Node& adoptions = member(root, "adoptions");
    if (adoptions.kind != Kind::Array) {
        throw std::runtime_error("adoptions は配列であるべきです");
    }
    for (const Node& item : adoptions.values) {
        const Node& field = member(item, "field");
        if (field.kind != Kind::String) {
            throw std::runtime_error("field は文字列であるべきです");
        }
        Adoption adoption;
        adoption.round = static_cast<std::size_t>(unsigned_of(member(item, "round")));
        adoption.field = parse_field(field.text);
        adoption.training_score = number_of(member(item, "training_score"));
        manifest.adoptions.push_back(adoption);
    }
    return manifest;
}

} /* namespace kadoka::auto_cfr */
