#include "kadoka/fuzzy/knowledge.hpp"

#include <charconv>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::fuzzy {

namespace {

// 保存形式の見出し。
constexpr std::string_view kKnowledgeFormat = "kadoka.fuzzy_knowledge.v1";

// {
//   責務: [valid_text: 保存形式の1項目に使える文字列かを調べる],
//   引数: [text: 調べる文字列],
//   戻り値: [タブ・改行・カンマを含まなければ true]
// }
bool valid_text(const std::string& text) {
    return text.find_first_of("\t\r\n,") == std::string::npos;
}

// {
//   責務: [number_text: 実数を往復で値が変わらない最短の表記にする],
//   引数: [value: 実数],
//   戻り値: [表記]
// }
std::string number_text(double value) {
    char buffer[64];
    const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return std::string(buffer, end.ptr);
}

// {
//   責務: [parse_number: 文字列全体を数値として読む],
//   引数: [text: 表記] [value: 読んだ値の格納先],
//   戻り値: [全体が読めれば true]
// }
template <typename T> bool parse_number(std::string_view text, T& value) {
    const auto end = std::from_chars(text.data(), text.data() + text.size(), value);
    return end.ec == std::errc() && end.ptr == text.data() + text.size();
}

// {
//   責務: [split: 文字列を区切り文字で分ける],
//   引数: [text: 文字列] [separator: 区切り文字],
//   戻り値: [分けた項目（空の項目も残す）]
// }
std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t begin = 0;
    while (true) {
        const std::size_t end = text.find(separator, begin);
        parts.push_back(text.substr(begin, end == std::string_view::npos ? end : end - begin));
        if (end == std::string_view::npos) {
            return parts;
        }
        begin = end + 1;
    }
}

// {
//   責務: [make_variables: 区切りから入力変数（低・中・高）を作る],
//   引数: [knowledge: 検査済みの知識],
//   戻り値: [特徴番号順の入力変数]
// }
std::vector<Variable> make_variables(const KnowledgeSet& knowledge) {
    std::vector<Variable> variables;
    for (std::size_t i = 0; i < kShogiFeatureCount; ++i) {
        const auto& p = knowledge.points[i];
        variables.push_back({shogi_feature_specs()[i].name,
                             {{"low", Membership{0.0, 0.0, p[0], p[1]}},
                              {"mid", Membership{p[0], p[1], p[1], p[2]}},
                              {"high", Membership{p[1], p[2], 1.0, 1.0}}}});
    }
    return variables;
}

// {
//   責務: [make_output: 出力の5段階の概念を作る],
//   引数: [],
//   戻り値: [0, 0.25, 0.5, 0.75, 1 を頂点にする三角の集合]
// }
Variable make_output() {
    Variable output{"output", {}};
    const char* labels[kOutputLevels] = {"very_low", "low", "mid", "high", "very_high"};
    for (std::size_t level = 0; level < kOutputLevels; ++level) {
        const double peak = 0.25 * static_cast<double>(level);
        output.sets.push_back({labels[level], Membership{peak - 0.25, peak, peak, peak + 0.25}});
    }
    return output;
}

// {
//   責務: [make_rule: 初期規則を1件作る],
//   引数: [id: 規則ID] [output: 出力概念] [antecedents: 前件] [level: 後件の段階] [protected_rule: 保護の有無],
//   戻り値: [重み1の手作り規則]
// }
KnowledgeRule make_rule(std::string id, OutputKind output, std::vector<RuleAntecedent> antecedents, std::size_t level,
                        bool protected_rule) {
    KnowledgeRule rule;
    rule.rule = {std::move(id), std::move(antecedents), level, 0.25 * static_cast<double>(level), 1.0};
    rule.output = output;
    rule.protected_rule = protected_rule;
    return rule;
}

// {
//   責務: [term: 前件を特徴とラベル番号から作る],
//   引数: [feature: 特徴] [label: 0=低 1=中 2=高],
//   戻り値: [前件]
// }
RuleAntecedent term(ShogiFeature feature, std::size_t label) {
    return {static_cast<std::size_t>(feature), label};
}

} // namespace

// {
//   責務: [initial_knowledge: 手作りの初期知識を返す],
//   引数: [],
//   戻り値: [知識],
//   処理: [1: 区切りを置く] [2: 規則を置く]
// }
KnowledgeSet initial_knowledge() {
    using F = ShogiFeature;
    constexpr std::size_t low = 0;
    constexpr std::size_t mid = 1;
    constexpr std::size_t high = 2;
    KnowledgeSet knowledge;
    knowledge.version = "piyoru-hand-v1";
    // 区切りは暫定値（#440）。順は ShogiFeature と同じ。
    knowledge.points = {{{0.1, 0.3, 0.6},
                         {0.1, 0.3, 0.6},
                         {0.1, 0.3, 0.6},
                         {0.35, 0.5, 0.65},
                         {0.35, 0.5, 0.65},
                         {0.35, 0.5, 0.65},
                         {0.1, 0.3, 0.6},
                         {0.3, 0.5, 0.8},
                         {0.2, 0.4, 0.7}}};
    const auto eval = OutputKind::Evaluation;
    knowledge.rules = {
        make_rule("material_ahead", eval, {term(F::MaterialBalance, high)}, 4, true),
        make_rule("material_even", eval, {term(F::MaterialBalance, mid)}, 2, true),
        make_rule("material_behind", eval, {term(F::MaterialBalance, low)}, 0, true),
        make_rule("enemy_king_exposed", eval, {term(F::EnemyKingThreat, high), term(F::OwnKingThreat, low)}, 3, true),
        make_rule("own_king_exposed", eval, {term(F::OwnKingThreat, high), term(F::EnemyKingThreat, low)}, 1, true),
        make_rule("own_king_trapped", eval, {term(F::OwnKingThreat, high), term(F::OwnKingEscape, low)}, 0, true),
        make_rule("activity_ahead", eval, {term(F::ActivityBalance, high)}, 3, false),
        make_rule("activity_behind", eval, {term(F::ActivityBalance, low)}, 1, false),
        make_rule("attack_exposed_king", OutputKind::Attack,
                  {term(F::EnemyKingThreat, high), term(F::OwnKingThreat, low)}, 4, true),
        make_rule("attack_reaching", OutputKind::Attack, {term(F::AttackReach, high)}, 3, false),
        make_rule("defend_under_pressure", OutputKind::Defense,
                  {term(F::OwnKingThreat, high), term(F::ActivityBalance, low)}, 4, true),
        make_rule("defend_threatened_king", OutputKind::Defense, {term(F::OwnKingThreat, high)}, 3, true),
    };
    return knowledge;
}

// {
//   責務: [validate_knowledge: 知識の形を検査する],
//   引数: [knowledge: 知識],
//   戻り値: [使えれば true]
// }
bool validate_knowledge(const KnowledgeSet& knowledge) {
    if (knowledge.version.empty() || !valid_text(knowledge.version) || !valid_text(knowledge.parent) ||
        knowledge.generation < 0) {
        return false;
    }
    for (const auto& p : knowledge.points) {
        if (!(p[0] >= 0.0 && p[0] < p[1] && p[1] < p[2] && p[2] <= 1.0)) {
            return false;
        }
    }
    std::set<std::string> ids;
    for (const KnowledgeRule& entry : knowledge.rules) {
        const Rule& rule = entry.rule;
        if (rule.id.empty() || !valid_text(rule.id) || !ids.insert(rule.id).second || !valid_text(entry.source) ||
            entry.version < 1 || rule.antecedents.empty() || rule.output_set >= kOutputLevels ||
            static_cast<std::size_t>(entry.output) >= kOutputCount || !(rule.weight >= 0.0 && rule.weight <= 1.0)) {
            return false;
        }
        for (const RuleAntecedent& antecedent : rule.antecedents) {
            if (antecedent.input_index >= kShogiFeatureCount || antecedent.set_index >= 3) {
                return false;
            }
        }
    }
    return true;
}

// {
//   責務: [infer_knowledge: 出力ごとに推論する],
//   引数: [knowledge: 知識] [features: 特徴] [method: 方式],
//   戻り値: [推論結果],
//   処理: [1: 検査する] [2: 出力ごとに推論する]
// }
KnowledgeResult infer_knowledge(const KnowledgeSet& knowledge,
                                const std::array<std::optional<double>, kShogiFeatureCount>& features,
                                InferenceMethod method) {
    KnowledgeResult result;
    if (!validate_knowledge(knowledge)) {
        for (InferenceResult& output : result.outputs) {
            output.value = 0.5;
            output.reason = FallbackReason::InvalidRule;
        }
        return result;
    }
    const std::vector<Variable> inputs = make_variables(knowledge);
    const std::vector<std::optional<double>> values(features.begin(), features.end());
    const Variable output = make_output();
    // 両端の集合も重心が端まで届くよう、定義域は0以上1以下にする。
    const MamdaniConfig config{0.0, 1.0, 101, 0.5};
    for (std::size_t kind = 0; kind < kOutputCount; ++kind) {
        std::vector<Rule> rules;
        for (const KnowledgeRule& entry : knowledge.rules) {
            if (static_cast<std::size_t>(entry.output) != kind) {
                continue;
            }
            Rule rule = entry.rule;
            rule.constant_output = 0.25 * static_cast<double>(rule.output_set);
            rules.push_back(std::move(rule));
        }
        result.outputs[kind] = method == InferenceMethod::Mamdani ? infer_mamdani(inputs, values, output, rules, config)
                                                                  : infer_sugeno(inputs, values, rules, 0.5);
    }
    return result;
}

// {
//   責務: [serialize_knowledge: 知識をテキストにする],
//   引数: [knowledge: 知識],
//   戻り値: [文書],
//   エラー: [不正な知識は invalid_argument]
// }
std::string serialize_knowledge(const KnowledgeSet& knowledge) {
    if (!validate_knowledge(knowledge)) {
        throw std::invalid_argument("invalid fuzzy knowledge");
    }
    std::string text(kKnowledgeFormat);
    text += "\nversion\t" + knowledge.version + "\nparent\t" + knowledge.parent + "\nkind\t" +
            std::to_string(static_cast<int>(knowledge.kind)) + "\ngeneration\t" + std::to_string(knowledge.generation) +
            "\n";
    for (std::size_t i = 0; i < kShogiFeatureCount; ++i) {
        text += "feature\t" + shogi_feature_specs()[i].name;
        for (const double point : knowledge.points[i]) {
            text += "\t" + number_text(point);
        }
        text += "\n";
    }
    for (const KnowledgeRule& entry : knowledge.rules) {
        text += "rule\t" + entry.rule.id + "\t" + std::to_string(static_cast<int>(entry.output)) + "\t" +
                std::to_string(entry.rule.output_set) + "\t" + number_text(entry.rule.weight) + "\t" +
                (entry.protected_rule ? "1" : "0") + "\t" + std::to_string(entry.version) + "\t" + entry.source + "\t";
        for (std::size_t i = 0; i < entry.rule.antecedents.size(); ++i) {
            const RuleAntecedent& antecedent = entry.rule.antecedents[i];
            text += (i == 0 ? "" : ",") + std::to_string(antecedent.input_index) + ":" +
                    std::to_string(antecedent.set_index);
        }
        text += "\n";
    }
    return text;
}

// {
//   責務: [deserialize_knowledge: テキストから知識を復元する],
//   引数: [text: 文書],
//   戻り値: [知識、不正なら nullopt],
//   処理: [1: 行に分ける] [2: 項目を読む] [3: 検査する]
// }
std::optional<KnowledgeSet> deserialize_knowledge(std::string_view text) {
    const auto lines = split(text, '\n');
    if (lines.size() < 5 + kShogiFeatureCount + 1 || lines[0] != kKnowledgeFormat || !lines.back().empty()) {
        return std::nullopt;
    }
    KnowledgeSet knowledge;
    const auto field = [&lines](std::size_t index, std::string_view key) -> std::optional<std::string_view> {
        const auto parts = split(lines[index], '\t');
        if (parts.size() != 2 || parts[0] != key) {
            return std::nullopt;
        }
        return parts[1];
    };
    const auto version = field(1, "version");
    const auto parent = field(2, "parent");
    const auto kind = field(3, "kind");
    const auto generation = field(4, "generation");
    int kind_value = 0;
    if (!version || !parent || !kind || !generation || !parse_number(*kind, kind_value) || kind_value < 0 ||
        kind_value > 2 || !parse_number(*generation, knowledge.generation)) {
        return std::nullopt;
    }
    knowledge.version = *version;
    knowledge.parent = *parent;
    knowledge.kind = static_cast<KnowledgeKind>(kind_value);
    for (std::size_t i = 0; i < kShogiFeatureCount; ++i) {
        const auto parts = split(lines[5 + i], '\t');
        if (parts.size() != 5 || parts[0] != "feature" || parts[1] != shogi_feature_specs()[i].name) {
            return std::nullopt;
        }
        for (std::size_t point = 0; point < 3; ++point) {
            if (!parse_number(parts[2 + point], knowledge.points[i][point])) {
                return std::nullopt;
            }
        }
    }
    for (std::size_t line = 5 + kShogiFeatureCount; line + 1 < lines.size(); ++line) {
        const auto parts = split(lines[line], '\t');
        KnowledgeRule entry;
        std::size_t output = 0;
        if (parts.size() != 9 || parts[0] != "rule" || !parse_number(parts[2], output) || output >= kOutputCount ||
            !parse_number(parts[3], entry.rule.output_set) || !parse_number(parts[4], entry.rule.weight) ||
            (parts[5] != "0" && parts[5] != "1") || !parse_number(parts[6], entry.version)) {
            return std::nullopt;
        }
        entry.rule.id = parts[1];
        entry.output = static_cast<OutputKind>(output);
        entry.rule.constant_output = 0.25 * static_cast<double>(entry.rule.output_set);
        entry.protected_rule = parts[5] == "1";
        entry.source = parts[7];
        for (const std::string_view item : split(parts[8], ',')) {
            const auto pair = split(item, ':');
            RuleAntecedent antecedent;
            if (pair.size() != 2 || !parse_number(pair[0], antecedent.input_index) ||
                !parse_number(pair[1], antecedent.set_index)) {
                return std::nullopt;
            }
            entry.rule.antecedents.push_back(antecedent);
        }
        knowledge.rules.push_back(std::move(entry));
    }
    if (!validate_knowledge(knowledge)) {
        return std::nullopt;
    }
    return knowledge;
}

} // namespace kadoka::fuzzy
