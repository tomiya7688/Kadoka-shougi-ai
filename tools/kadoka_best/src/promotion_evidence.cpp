#include "kadoka/best/promotion_evidence.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace kadoka::best {
namespace {

namespace js = ::kadoka::shogi::json;

constexpr std::array<std::string_view, 4> kCategories = {"previous_champion", "historical_champion", "ai_pool",
                                                         "held_out"};
constexpr std::array<std::string_view, 3> kSeverities = {"minor", "major", "critical"};
constexpr std::array<std::string_view, 3> kOutcomes = {"promote", "reject", "needs_more_evidence"};

// {"責務": {"require": "条件を満たさなければ invalid_argument を送出する"}, "引数": {"ok": "条件", "what": "理由"}}
void require(bool ok, const std::string& what) {
    if (!ok)
        throw std::invalid_argument(what);
}

// {"責務": {"games": "成績の局数を返す"}, "引数": {"t": "成績"}, "戻り値": ["合計局数"]}
std::uint64_t games(const Tally& t) {
    return t.wins + t.losses + t.draws;
}

// {"責務": {"mean_and_variance": "得点率とその標本平均の分散を返す"}, "引数": {"t": "1局以上の成績"},
// "戻り値": ["得点率と分散"], "補足": "全勝でも不確かさが0にならないよう、分散だけに勝敗0.5局ずつを足す"}
std::pair<double, double> mean_and_variance(const Tally& t) {
    const double n = static_cast<double>(games(t));
    const double wins = static_cast<double>(t.wins);
    const double draws = static_cast<double>(t.draws);
    const double smoothed_n = n + 1.0;
    const double smoothed_mean = (wins + 0.5 + 0.5 * draws) / smoothed_n;
    const double second = (wins + 0.5 + 0.25 * draws) / smoothed_n;
    return {(wins + 0.5 * draws) / n, (second - smoothed_mean * smoothed_mean) / n};
}

// {"責務": {"check_resources": "資源が空でなく正の有限値かを確かめる"}, "引数": {"r": "資源"}}
void check_resources(const std::map<std::string, double>& r) {
    require(!r.empty(), "資源が空です");
    for (const auto& [name, value] : r)
        require(!name.empty() && std::isfinite(value) && value > 0.0, "資源は名前と正の有限値が必要です: " + name);
}

// {"責務": {"validate": "証拠と方針の形を検証する"}, "引数": {"e": "証拠", "p": "方針"},
// "エラー": {"std::invalid_argument": "不正な値"}}
void validate(const PromotionEvidence& e, const PromotionPolicy& p) {
    require(p.min_games_per_matchup >= 1 && p.min_regression_cases >= 1, "局数と回帰局面数の下限は1以上です");
    for (double v : {p.min_overall_delta, p.confidence_z, p.min_lower_bound, p.max_matchup_drop,
                     p.max_resource_increase, p.max_calibration_increase})
        require(std::isfinite(v), "方針に非有限値があります");
    require(p.confidence_z >= 0.0 && p.max_matchup_drop >= 0.0 && p.max_resource_increase >= 0.0 &&
                p.max_calibration_increase >= 0.0,
            "方針の許容幅は0以上です");
    std::set<std::string> seen;
    for (const Matchup& m : e.matchups) {
        require(!m.opponent.id.empty() && !m.opponent.version.empty() && !m.time_control.empty(),
                "相手と持ち時間の識別子が必要です");
        const std::string key = std::to_string(static_cast<int>(m.category)) + '\n' + m.opponent.id + '\n' +
                                m.opponent.version + '\n' + m.time_control;
        require(seen.insert(key).second, "同じ相手・持ち時間の成績が重複しています");
        if (m.category == MatchupCategory::previous_champion) {
            require(m.opponent.id == e.gate.champion.model.id && m.opponent.version == e.gate.champion.model.version,
                    "previous_champion の相手は公式モデルです");
            require(games(m.champion) == 0, "直接対局に公式の成績は指定できません");
        }
    }
    std::set<std::string> cases;
    for (const RegressionCase& c : e.regressions)
        require(!c.id.empty() && cases.insert(c.id).second, "回帰局面IDが空か重複しています");
    check_resources(e.champion_resources);
    check_resources(e.candidate_resources);
    for (const auto& v : {e.champion_calibration_error, e.candidate_calibration_error})
        require(!v || (std::isfinite(*v) && *v >= 0.0), "較正誤差は0以上の有限値です");
}

// {"責務": {"dominates": "a が b を Pareto 支配するかを返す"}, "引数": {"a・b": "保持者"},
// "戻り値": ["資源の項目が同じで、強さも資源も劣らず、どれかが厳密に良ければ true"]}
bool dominates(const RoleHolder& a, const RoleHolder& b) {
    if (a.resources.size() != b.resources.size() || a.strength < b.strength)
        return false;
    bool strict = a.strength > b.strength;
    for (const auto& [name, value] : a.resources) {
        const auto it = b.resources.find(name);
        if (it == b.resources.end() || value > it->second)
            return false;
        strict = strict || value < it->second;
    }
    return strict;
}

// {"責務": {"distinct_profile": "資源 profile が区別できるかを返す"}, "引数": {"a・b": "資源"},
// "戻り値": ["項目が異なるか、相対差が kDistinctResourceRatio を超える項目があれば true"]}
bool distinct_profile(const std::map<std::string, double>& a, const std::map<std::string, double>& b) {
    if (a.size() != b.size())
        return true;
    for (const auto& [name, value] : a) {
        const auto it = b.find(name);
        if (it == b.end() || std::abs(value - it->second) > kDistinctResourceRatio * std::min(value, it->second))
            return true;
    }
    return false;
}

// {"責務": {"str": "文字列をJSONリテラルにする"}, "引数": {"s": "文字列"}, "戻り値": ["エスケープ済み文字列"]}
std::string str(std::string_view s) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out = "\"";
    for (char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (c < 0x20) {
            out += std::string("\\u00") + kHex[c >> 4] + kHex[c & 0xF];
        } else {
            out += ch;
        }
    }
    return out + '"';
}

// {"責務": {"num": "有限のdoubleを最短表記にする"}, "引数": {"v": "値"}, "戻り値": ["数値文字列"],
// "エラー": {"std::invalid_argument": "非有限値"}}
std::string num(double v) {
    require(std::isfinite(v), "非有限値は保存できません");
    std::array<char, 64> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), v).ptr;
    return std::string(buffer.data(), end);
}

// {"責務": {"opt": "任意の数値を数値か null にする"}, "引数": {"v": "値"}, "戻り値": ["JSON"]}
std::string opt(const std::optional<double>& v) {
    return v ? num(*v) : "null";
}

// {"責務": {"wrap": "要素をカンマで結び括弧で包む"}, "引数": {"items": "描画済み要素", "open・close": "括弧"},
// "戻り値": ["JSON"]}
std::string wrap(const std::vector<std::string>& items, char open, char close) {
    std::string out(1, open);
    for (std::size_t i = 0; i < items.size(); ++i)
        out += (i ? "," : "") + items[i];
    return out + close;
}

// {"責務": {"object": "キーと描画済み値からオブジェクトを作る"}, "引数": {"fields": "組"}, "戻り値": ["JSON"]}
std::string object(std::initializer_list<std::pair<std::string_view, std::string>> fields) {
    std::vector<std::string> items;
    for (const auto& [key, value] : fields)
        items.push_back(str(key) + ':' + value);
    return wrap(items, '{', '}');
}

// {"責務": {"number_map": "名前と数値の対応をオブジェクトにする"}, "引数": {"m": "対応"}, "戻り値": ["JSON"]}
std::string number_map(const std::map<std::string, double>& m) {
    std::vector<std::string> items;
    for (const auto& [key, value] : m)
        items.push_back(str(key) + ':' + num(value));
    return wrap(items, '{', '}');
}

// {"責務": {"tally_json": "成績を配列[勝,負,分]にする"}, "引数": {"t": "成績"}, "戻り値": ["JSON"]}
std::string tally_json(const Tally& t) {
    return wrap({std::to_string(t.wins), std::to_string(t.losses), std::to_string(t.draws)}, '[', ']');
}

// {"責務": {"model_json": "モデル参照をオブジェクトにする"}, "引数": {"m": "モデル"}, "戻り値": ["JSON"]}
std::string model_json(const ArtifactReference& m) {
    return object({{"id", str(m.id)}, {"version", str(m.version)}});
}

// {"責務": {"evidence_json": "証拠をJSONにする"}, "引数": {"e": "証拠"}, "戻り値": ["JSON"],
// "補足": "基本ゲートは決定文書として埋め込み、読み込み時に既存の検証を使う"}
std::string evidence_json(const PromotionEvidence& e) {
    const GateEvaluation gate = evaluate_champion_gate(e.gate);
    require(gate.decision.has_value(), "基本ゲートの入力が不正です");
    std::vector<std::string> matchups;
    for (const Matchup& m : e.matchups)
        matchups.push_back(object({{"category", str(kCategories[static_cast<std::size_t>(m.category)])},
                                   {"opponent", model_json(m.opponent)},
                                   {"time_control", str(m.time_control)},
                                   {"candidate", tally_json(m.candidate)},
                                   {"champion", tally_json(m.champion)}}));
    std::vector<std::string> cases;
    for (const RegressionCase& c : e.regressions)
        cases.push_back(object({{"id", str(c.id)},
                                {"severity", str(kSeverities[static_cast<std::size_t>(c.severity)])},
                                {"champion_passed", c.champion_passed ? "true" : "false"},
                                {"candidate_passed", c.candidate_passed ? "true" : "false"}}));
    return object({{"gate", serialize_champion_gate_decision(*gate.decision)},
                   {"matchups", wrap(matchups, '[', ']')},
                   {"regressions", wrap(cases, '[', ']')},
                   {"champion_resources", number_map(e.champion_resources)},
                   {"candidate_resources", number_map(e.candidate_resources)},
                   {"champion_calibration_error", opt(e.champion_calibration_error)},
                   {"candidate_calibration_error", opt(e.candidate_calibration_error)}});
}

// {"責務": {"policy_json": "方針をJSONにする"}, "引数": {"p": "方針"}, "戻り値": ["JSON"]}
std::string policy_json(const PromotionPolicy& p) {
    std::vector<std::string> categories;
    for (MatchupCategory c : p.required_categories)
        categories.push_back(str(kCategories[static_cast<std::size_t>(c)]));
    return object({{"required_categories", wrap(categories, '[', ']')},
                   {"min_time_controls", std::to_string(p.min_time_controls)},
                   {"min_games_per_matchup", std::to_string(p.min_games_per_matchup)},
                   {"min_overall_delta", num(p.min_overall_delta)},
                   {"confidence_z", num(p.confidence_z)},
                   {"min_lower_bound", num(p.min_lower_bound)},
                   {"max_matchup_drop", num(p.max_matchup_drop)},
                   {"max_minor", std::to_string(p.max_minor)},
                   {"max_major", std::to_string(p.max_major)},
                   {"max_critical", std::to_string(p.max_critical)},
                   {"min_regression_cases", std::to_string(p.min_regression_cases)},
                   {"max_resource_increase", num(p.max_resource_increase)},
                   {"max_calibration_increase", num(p.max_calibration_increase)}});
}

// {"責務": {"result_json": "昇格結果をJSONにする"}, "引数": {"r": "結果"}, "戻り値": ["JSON"]}
std::string result_json(const PromotionResult& r) {
    std::vector<std::string> reasons;
    for (const std::string& reason : r.reasons)
        reasons.push_back(str(reason));
    return object(
        {{"outcome", str(kOutcomes[static_cast<std::size_t>(r.outcome)])},
         {"overall_delta", num(r.overall_delta)},
         {"uncertainty", num(r.uncertainty)},
         {"worst_matchup_delta", opt(r.worst_matchup_delta)},
         {"worst_matchup", r.worst_matchup ? std::to_string(*r.worst_matchup) : "null"},
         {"regression_count", std::to_string(r.regression_count)},
         {"max_severity", r.max_severity ? str(kSeverities[static_cast<std::size_t>(*r.max_severity)]) : "null"},
         {"resource_delta", number_map(r.resource_delta)},
         {"calibration_delta", opt(r.calibration_delta)},
         {"reasons", wrap(reasons, '[', ']')}});
}

// {"責務": {"field": "必須キーを取り出す"}, "引数": {"n": "オブジェクト", "key": "キー"}, "戻り値": ["値"],
// "エラー": {"std::runtime_error": "キーが無い"}}
const js::Node& field(const js::Node& n, std::string_view key) {
    const js::Node* found = n.find(key);
    if (!found)
        throw std::runtime_error("キーがありません: " + std::string(key));
    return *found;
}

// {"責務": {"text": "文字列値を取り出す"}, "引数": {"n": "値"}, "戻り値": ["文字列"],
// "エラー": {"std::runtime_error": "型が違う"}}
const std::string& text(const js::Node& n) {
    if (n.kind != js::Kind::String)
        throw std::runtime_error("文字列ではありません");
    return n.text;
}

// {"責務": {"number": "数値を指定型で取り出す"}, "引数": {"n": "値"}, "戻り値": ["数値"],
// "エラー": {"std::runtime_error": "型や範囲が違う"}}
template <typename T> T number(const js::Node& n) {
    T value{};
    const char* end = n.text.data() + n.text.size();
    const auto result = std::from_chars(n.text.data(), end, value);
    if (n.kind != js::Kind::Number || result.ec != std::errc{} || result.ptr != end)
        throw std::runtime_error("数値が不正です");
    return value;
}

// {"責務": {"index_of": "固定名の添字を返す"}, "引数": {"names": "名前一覧", "n": "文字列値"}, "戻り値": ["添字"],
// "エラー": {"std::runtime_error": "未知の名前"}}
template <std::size_t N> std::size_t index_of(const std::array<std::string_view, N>& names, const js::Node& n) {
    const auto it = std::find(names.begin(), names.end(), text(n));
    if (it == names.end())
        throw std::runtime_error("未知の値です: " + n.text);
    return static_cast<std::size_t>(it - names.begin());
}

// {"責務": {"read_map": "数値の対応を読む"}, "引数": {"n": "オブジェクト"}, "戻り値": ["対応"]}
std::map<std::string, double> read_map(const js::Node& n) {
    std::map<std::string, double> out;
    for (std::size_t i = 0; i < n.keys.size(); ++i)
        out[n.keys[i]] = number<double>(n.values[i]);
    return out;
}

// {"責務": {"read_tally": "成績配列を読む"}, "引数": {"n": "配列"}, "戻り値": ["成績"],
// "エラー": {"std::runtime_error": "要素数が違う"}}
Tally read_tally(const js::Node& n) {
    if (n.values.size() != 3)
        throw std::runtime_error("成績は3要素です");
    return {number<std::uint64_t>(n.values[0]), number<std::uint64_t>(n.values[1]), number<std::uint64_t>(n.values[2])};
}

// {"責務": {"read_model": "モデル参照を読む"}, "引数": {"n": "オブジェクト"}, "戻り値": ["モデル"]}
ArtifactReference read_model(const js::Node& n) {
    return {text(field(n, "id")), text(field(n, "version"))};
}

// {"責務": {"read_evidence": "証拠を読む"}, "引数": {"n": "証拠の値", "source": "元の文書"}, "戻り値": ["証拠"]}
PromotionEvidence read_evidence(const js::Node& n, std::string_view source) {
    PromotionEvidence e;
    const js::Node& gate = field(n, "gate");
    const GateDecision d = deserialize_champion_gate_decision(source.substr(gate.begin, gate.end - gate.begin));
    e.gate = {d.champion, d.candidate, d.thresholds, d.policy};
    for (const js::Node& m : field(n, "matchups").values)
        e.matchups.push_back({static_cast<MatchupCategory>(index_of(kCategories, field(m, "category"))),
                              read_model(field(m, "opponent")), text(field(m, "time_control")),
                              read_tally(field(m, "candidate")), read_tally(field(m, "champion"))});
    for (const js::Node& c : field(n, "regressions").values)
        e.regressions.push_back({text(field(c, "id")),
                                 static_cast<RegressionSeverity>(index_of(kSeverities, field(c, "severity"))),
                                 field(c, "champion_passed").boolean, field(c, "candidate_passed").boolean});
    e.champion_resources = read_map(field(n, "champion_resources"));
    e.candidate_resources = read_map(field(n, "candidate_resources"));
    for (auto [key, target] : {std::pair{"champion_calibration_error", &e.champion_calibration_error},
                               std::pair{"candidate_calibration_error", &e.candidate_calibration_error}})
        if (field(n, key).kind != js::Kind::Null)
            *target = number<double>(field(n, key));
    return e;
}

// {"責務": {"read_policy": "方針を読む"}, "引数": {"n": "方針の値"}, "戻り値": ["方針"]}
PromotionPolicy read_policy(const js::Node& n) {
    PromotionPolicy p;
    p.required_categories.clear();
    for (const js::Node& c : field(n, "required_categories").values)
        p.required_categories.insert(static_cast<MatchupCategory>(index_of(kCategories, c)));
    const auto u = [&n](std::string_view key) { return number<std::uint64_t>(field(n, key)); };
    const auto d = [&n](std::string_view key) { return number<double>(field(n, key)); };
    p.min_time_controls = u("min_time_controls");
    p.min_games_per_matchup = u("min_games_per_matchup");
    p.min_overall_delta = d("min_overall_delta");
    p.confidence_z = d("confidence_z");
    p.min_lower_bound = d("min_lower_bound");
    p.max_matchup_drop = d("max_matchup_drop");
    p.max_minor = u("max_minor");
    p.max_major = u("max_major");
    p.max_critical = u("max_critical");
    p.min_regression_cases = u("min_regression_cases");
    p.max_resource_increase = d("max_resource_increase");
    p.max_calibration_increase = d("max_calibration_increase");
    return p;
}

// {"責務": {"same_tree": "空白を除いてJSON値が一致するかを返す"}, "引数": {"a・b": "値"}, "戻り値": ["一致ならtrue"]}
bool same_tree(const js::Node& a, const js::Node& b) {
    return a.kind == b.kind && a.boolean == b.boolean && a.text == b.text && a.keys == b.keys &&
           std::equal(a.values.begin(), a.values.end(), b.values.begin(), b.values.end(), same_tree);
}

} // namespace

PromotionResult evaluate_promotion(const PromotionEvidence& e, const PromotionPolicy& p) {
    validate(e, p);
    const GateEvaluation gate = evaluate_champion_gate(e.gate);
    require(gate.decision.has_value(),
            "基本ゲートの入力が不正です: " + (gate.issues.empty() ? std::string() : gate.issues.front().message));

    PromotionResult r;
    std::vector<std::string> missing;
    std::vector<std::string> failed;
    if (gate.decision->decision == GateDecisionKind::needs_more_games)
        missing.emplace_back("base_gate:needs_more_games");
    else if (gate.decision->decision == GateDecisionKind::keep_champion)
        failed.emplace_back("base_gate:keep_champion");

    // 相手ごとの差は局数で重み付けせず平均し、直前Championとの大量の対局が結果を支配しないようにする
    std::set<MatchupCategory> categories;
    std::set<std::string> time_controls;
    double sum = 0.0;
    double variance = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < e.matchups.size(); ++i) {
        const Matchup& m = e.matchups[i];
        const bool direct = m.category == MatchupCategory::previous_champion;
        if (games(m.candidate) < p.min_games_per_matchup || (!direct && games(m.champion) < p.min_games_per_matchup)) {
            missing.push_back("matchup_games:" + m.opponent.id + "@" + m.time_control);
            continue;
        }
        categories.insert(m.category);
        time_controls.insert(m.time_control);
        auto [delta, var] = mean_and_variance(m.candidate);
        if (direct) {
            delta -= 0.5;
        } else {
            const auto [base, base_var] = mean_and_variance(m.champion);
            delta -= base;
            var += base_var;
        }
        sum += delta;
        variance += var;
        ++count;
        if (!r.worst_matchup_delta || delta < *r.worst_matchup_delta) {
            r.worst_matchup_delta = delta;
            r.worst_matchup = i;
        }
    }
    for (MatchupCategory c : p.required_categories)
        if (!categories.count(c))
            missing.push_back("category:" + std::string(kCategories[static_cast<std::size_t>(c)]));
    if (time_controls.size() < p.min_time_controls)
        missing.emplace_back("time_controls");
    if (count > 0) {
        r.overall_delta = sum / static_cast<double>(count);
        r.uncertainty = std::sqrt(variance) / static_cast<double>(count);
        if (r.overall_delta < p.min_overall_delta)
            failed.emplace_back("overall_delta");
        if (r.overall_delta - p.confidence_z * r.uncertainty < p.min_lower_bound)
            failed.emplace_back("lower_bound");
        if (*r.worst_matchup_delta < -p.max_matchup_drop)
            failed.emplace_back("worst_matchup");
    }

    // 回帰は公式が解けて候補が解けない局面だけを数える
    std::array<std::uint64_t, 3> by_severity{};
    for (const RegressionCase& c : e.regressions) {
        if (!c.champion_passed || c.candidate_passed)
            continue;
        ++r.regression_count;
        ++by_severity[static_cast<std::size_t>(c.severity)];
        if (!r.max_severity || c.severity > *r.max_severity)
            r.max_severity = c.severity;
    }
    if (e.regressions.size() < p.min_regression_cases)
        missing.emplace_back("regression_cases");
    const std::array<std::uint64_t, 3> limits = {p.max_minor, p.max_major, p.max_critical};
    for (std::size_t s = 0; s < limits.size(); ++s)
        if (by_severity[s] > limits[s])
            failed.push_back("regression:" + std::string(kSeverities[s]));

    for (const auto& [name, base] : e.champion_resources) {
        const auto it = e.candidate_resources.find(name);
        if (it == e.candidate_resources.end()) {
            missing.push_back("resource:" + name);
            continue;
        }
        const double delta = it->second / base - 1.0;
        require(std::isfinite(delta), "資源の増減が有限値になりません: " + name);
        r.resource_delta[name] = delta;
        if (delta > p.max_resource_increase)
            failed.push_back("resource:" + name);
    }
    for (const auto& entry : e.candidate_resources)
        if (!e.champion_resources.count(entry.first))
            missing.push_back("resource:" + entry.first);

    if (e.champion_calibration_error.has_value() != e.candidate_calibration_error.has_value()) {
        missing.emplace_back("calibration");
    } else if (e.champion_calibration_error) {
        r.calibration_delta = *e.candidate_calibration_error - *e.champion_calibration_error;
        if (*r.calibration_delta > p.max_calibration_increase)
            failed.emplace_back("calibration");
    }

    r.outcome = !missing.empty()  ? PromotionOutcome::needs_more_evidence
                : !failed.empty() ? PromotionOutcome::reject
                                  : PromotionOutcome::promote;
    for (const std::string& reason : missing)
        r.reasons.push_back("missing:" + reason);
    for (const std::string& reason : failed)
        r.reasons.push_back("failed:" + reason);
    return r;
}

void PromotionLedger::register_champion(const std::string& role, const ArtifactReference& model, double strength,
                                        const std::map<std::string, double>& resources) {
    require(!role.empty() && !model.id.empty() && !model.version.empty() && std::isfinite(strength),
            "role・モデル・強さが不正です");
    require(!roles_.count(role), "role は登録済みです: " + role);
    check_resources(resources);
    const RoleHolder holder{model, strength, resources, {}};
    for (const auto& [name, other] : roles_) {
        require(distinct_profile(resources, other.resources), "資源 profile が区別できません: " + name);
        require(!dominates(other, holder), "既存の role に支配されています: " + name);
    }
    LedgerEvent event;
    event.kind = LedgerEventKind::register_champion;
    event.role = role;
    event.holder = holder;
    events_.push_back(std::move(event));
    roles_.emplace(role, holder);
}

PromotionResult PromotionLedger::assess(const std::string& role, const PromotionEvidence& evidence,
                                        const PromotionPolicy& policy) {
    const auto it = roles_.find(role);
    require(it != roles_.end(), "role が未登録です: " + role);
    RoleHolder& holder = it->second;
    require(evidence.gate.champion.model.id == holder.model.id &&
                evidence.gate.champion.model.version == holder.model.version &&
                evidence.champion_resources == holder.resources,
            "証拠の公式モデルが role の現保持者と一致しません");
    PromotionResult result = evaluate_promotion(evidence, policy);

    // 過去の保持者がいる role では、その誰かとの対局を必須にして循環的な過適合を防ぐ
    const bool has_history = std::any_of(evidence.matchups.begin(), evidence.matchups.end(), [&](const Matchup& m) {
        return m.category == MatchupCategory::historical_champion &&
               games(m.candidate) >= policy.min_games_per_matchup &&
               games(m.champion) >= policy.min_games_per_matchup &&
               std::any_of(holder.past.begin(), holder.past.end(), [&](const ArtifactReference& past) {
                   return past.id == m.opponent.id && past.version == m.opponent.version;
               });
    });
    if (!holder.past.empty() && !has_history) {
        result.outcome = PromotionOutcome::needs_more_evidence;
        result.reasons.emplace_back("missing:past_champion_of_role");
    }

    LedgerEvent event;
    event.kind = LedgerEventKind::assess;
    event.role = role;
    event.evidence = evidence;
    event.policy = policy;
    event.result = result;
    events_.push_back(std::move(event));
    if (result.outcome == PromotionOutcome::promote) {
        holder.past.push_back(holder.model);
        holder.model = evidence.gate.candidate.model;
        holder.strength = evidence.gate.candidate.rating;
        holder.resources = evidence.candidate_resources;
    }
    return result;
}

void PromotionLedger::set_official_default(const std::string& role) {
    require(roles_.count(role) != 0, "role が未登録です: " + role);
    LedgerEvent event;
    event.kind = LedgerEventKind::set_default;
    event.role = role;
    events_.push_back(std::move(event));
    default_role_ = role;
}

const std::optional<std::string>& PromotionLedger::official_default() const noexcept {
    return default_role_;
}

const std::map<std::string, RoleHolder>& PromotionLedger::roles() const noexcept {
    return roles_;
}

std::vector<std::string> PromotionLedger::dominated_roles() const {
    std::vector<std::string> out;
    for (const auto& [role, holder] : roles_)
        if (std::any_of(roles_.begin(), roles_.end(),
                        [&holder = holder](const auto& other) { return dominates(other.second, holder); }))
            out.push_back(role);
    return out;
}

const std::vector<LedgerEvent>& PromotionLedger::events() const noexcept {
    return events_;
}

std::string serialize_promotion_ledger(const PromotionLedger& ledger) {
    std::vector<std::string> events;
    for (const LedgerEvent& event : ledger.events()) {
        switch (event.kind) {
        case LedgerEventKind::register_champion:
            events.push_back(object({{"type", str("register")},
                                     {"role", str(event.role)},
                                     {"model", model_json(event.holder.model)},
                                     {"strength", num(event.holder.strength)},
                                     {"resources", number_map(event.holder.resources)}}));
            break;
        case LedgerEventKind::assess:
            events.push_back(object({{"type", str("assess")},
                                     {"role", str(event.role)},
                                     {"evidence", evidence_json(event.evidence)},
                                     {"policy", policy_json(event.policy)},
                                     {"result", result_json(event.result)}}));
            break;
        case LedgerEventKind::set_default:
            events.push_back(object({{"type", str("set_default")}, {"role", str(event.role)}}));
            break;
        }
    }
    return object({{"format", str(kPromotionLedgerFormat)},
                   {"version", std::to_string(kPromotionLedgerVersion)},
                   {"events", wrap(events, '[', ']')}});
}

PromotionLedger deserialize_promotion_ledger(std::string_view json) {
    try {
        const js::Node root = js::parse(json);
        if (text(field(root, "format")) != kPromotionLedgerFormat ||
            number<int>(field(root, "version")) != kPromotionLedgerVersion)
            throw std::runtime_error("形式名または版が対応外です");
        PromotionLedger ledger;
        for (const js::Node& event : field(root, "events").values) {
            const std::string& type = text(field(event, "type"));
            const std::string& role = text(field(event, "role"));
            if (type == "register")
                ledger.register_champion(role, read_model(field(event, "model")),
                                         number<double>(field(event, "strength")), read_map(field(event, "resources")));
            else if (type == "assess")
                ledger.assess(role, read_evidence(field(event, "evidence"), json), read_policy(field(event, "policy")));
            else if (type == "set_default")
                ledger.set_official_default(role);
            else
                throw std::runtime_error("未知の操作です: " + type);
        }
        // 再生結果を書き出して文書と比べ、結果の改ざんと未知のキーを拒否する
        if (!same_tree(root, js::parse(serialize_promotion_ledger(ledger))))
            throw std::runtime_error("台帳が再計算結果と一致しません");
        return ledger;
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string("台帳の内容が不正です: ") + error.what());
    } catch (const js::ParseError& error) {
        throw std::runtime_error("JSON構文エラー: " + error.message());
    }
}

void save_promotion_ledger(const PromotionLedger& ledger, const std::filesystem::path& path) {
    // 文書の生成が失敗した時は、ファイルに触れない
    detail::replace_file_durably(path, serialize_promotion_ledger(ledger));
}

PromotionLedger load_promotion_ledger(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("台帳ファイルを開けません: " + path.string());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad())
        throw std::runtime_error("台帳ファイルの読み込みに失敗しました: " + path.string());
    return deserialize_promotion_ledger(text);
}

} // namespace kadoka::best
