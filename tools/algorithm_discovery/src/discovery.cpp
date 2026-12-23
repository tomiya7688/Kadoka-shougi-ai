#include "kadoka/algorithm_discovery/discovery.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::algorithm_discovery {
namespace {

/* {
  "責務": "require: 条件が偽なら不正入力として報告する",
  "処理": ["1: 条件が真なら何もしない", "2: 偽なら invalid_argument を送出する"],
  "引数": {"condition": "満たすべき条件", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "条件が偽なら invalid_argument"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {
  "責務": "is_unit_score: 対局得点が0以上1以下の有限値かを判定する",
  "処理": ["1: 有限値か確認する", "2: 0以上1以下か確認する"],
  "引数": {"value": "判定する得点"},
  "戻り値": "範囲内なら true",
  "エラー": "なし"
} */
bool is_unit_score(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": "validate_policy: 比較規則が有効か確認する",
  "処理": ["1: held-out 集合の識別子が空でないか確認する", "2: 最少対局数が1以上か確認する", "3: 最小の差が有限か確認する"],
  "引数": {"policy": "検査する比較規則"},
  "戻り値": "なし",
  "エラー": "不正なら invalid_argument"
} */
void validate_policy(const PromotionPolicy& policy) {
    require(!policy.heldout_set_id.empty(), "held-out 集合の識別子は空にできません");
    require(policy.min_games >= 1, "採用に必要な最少対局数は1以上にしてください");
    require(std::isfinite(policy.min_margin), "最小の差は有限値にしてください");
}

/* {
  "責務": "escape_json: 文字列を JSON の文字列リテラルの中身として escape する",
  "処理": ["1: 引用符と逆斜線を escape する", "2: 制御文字を \\u 形式にする", "3: それ以外はそのまま写す"],
  "引数": {"text": "escape する文字列"},
  "戻り値": "escape 済みの文字列（引用符は含まない）",
  "エラー": "なし"
} */
std::string escape_json(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        if (ch == '"') {
            out += "\\\"";
        } else if (ch == '\\') {
            out += "\\\\";
        } else if (byte < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(byte));
            out += buffer;
        } else {
            out += ch;
        }
    }
    return out;
}

/* {
  "責務": "format_number: 有限の数値を manifest 用の文字列にする（精度を落とさない）",
  "処理": ["1: 17桁の有効数字で書く"],
  "引数": {"value": "有限の数値"},
  "戻り値": "数値の文字列",
  "エラー": "なし"
} */
std::string format_number(const double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

} // namespace

std::string_view family_name(const RuleFamily family) {
    switch (family) {
    case RuleFamily::RegretUpdate:
        return "regret_update";
    case RuleFamily::CandidateWeighting:
        return "candidate_weighting";
    case RuleFamily::ConfidenceCombination:
        return "confidence_combination";
    case RuleFamily::TimeAllocation:
        return "time_allocation";
    case RuleFamily::DatasetSampling:
        return "dataset_sampling";
    }
    throw std::invalid_argument("未知の規則の種類です");
}

void validate_candidate(const RuleCandidate& candidate) {
    require(!candidate.id.empty(), "候補の識別子は空にできません");
    std::set<std::string> names;
    for (const RuleParameter& parameter : candidate.parameters) {
        require(!parameter.name.empty(), "パラメータ名は空にできません");
        require(names.insert(parameter.name).second, "パラメータ名が重複しています: " + parameter.name);
        require(std::isfinite(parameter.value), "パラメータの値は有限値にしてください: " + parameter.name);
    }
}

void validate_space(const RuleSearchSpace& space) {
    require(!space.id_prefix.empty(), "候補識別子の接頭辞は空にできません");
    require(!space.axes.empty(), "探索空間には軸が1つ以上必要です");
    std::set<std::string> names;
    for (const SearchAxis& axis : space.axes) {
        require(!axis.name.empty(), "軸名は空にできません");
        require(names.insert(axis.name).second, "軸名が重複しています: " + axis.name);
        require(!axis.choices.empty(), "軸の取り得る値は1つ以上必要です: " + axis.name);
        for (const double choice : axis.choices)
            require(std::isfinite(choice), "軸の値は有限値にしてください: " + axis.name);
    }
}

EnumerationResult enumerate_candidates(const RuleSearchSpace& space, const std::size_t max_count) {
    validate_space(space);

    // 格子の総数を求め、size_t を超える場合は拒否する（既存の格子探索と同じ規則）。
    std::size_t total = 1;
    for (const SearchAxis& axis : space.axes) {
        const std::size_t size = axis.choices.size();
        if (total > std::numeric_limits<std::size_t>::max() / size)
            throw std::length_error("探索空間の候補数が size_t を超えています");
        total *= size;
    }

    EnumerationResult result;
    result.total = total;
    result.truncated = total > max_count;
    const std::size_t count = result.truncated ? max_count : total;
    result.candidates.reserve(count);

    for (std::size_t index = 0; index < count; ++index) {
        // 混合基数で位置を求める。先頭の軸が最も遅く変わる。
        RuleCandidate candidate;
        candidate.family = space.family;
        candidate.parameters.resize(space.axes.size());
        std::size_t remainder = index;
        for (std::size_t axis_index = space.axes.size(); axis_index > 0; --axis_index) {
            const SearchAxis& axis = space.axes[axis_index - 1];
            const std::size_t digit = remainder % axis.choices.size();
            remainder /= axis.choices.size();
            candidate.parameters[axis_index - 1] = RuleParameter{axis.name, axis.choices[digit]};
        }
        // 識別子は接頭辞と6桁以上の連番で作る（並び順と一致させる）。
        std::string number = std::to_string(index);
        if (number.size() < 6)
            number.insert(0, 6 - number.size(), '0');
        candidate.id = space.id_prefix + "-" + number;
        result.candidates.push_back(std::move(candidate));
    }
    return result;
}

double mean_score(const HeldoutScore& score) {
    require(!score.game_scores.empty(), "held-out 評価には対局が1件以上必要です: " + score.rule_id);
    for (const double value : score.game_scores)
        require(is_unit_score(value), "対局得点は0以上1以下の有限値にしてください: " + score.rule_id);
    const double sum = std::accumulate(score.game_scores.begin(), score.game_scores.end(), 0.0);
    return sum / static_cast<double>(score.game_scores.size());
}

JudgedCandidate judge_candidate(const HeldoutScore& candidate, const double baseline_mean,
                                const PromotionPolicy& policy) {
    validate_policy(policy);
    require(!candidate.rule_id.empty(), "候補の識別子は空にできません");
    require(is_unit_score(baseline_mean), "基準の平均得点は0以上1以下の有限値にしてください");

    JudgedCandidate judged;
    judged.rule_id = candidate.rule_id;
    judged.games = candidate.game_scores.size();
    judged.mean = mean_score(candidate);
    judged.margin = judged.mean - baseline_mean;
    // 対局数と差の両方を満たした候補だけを採用する（差が下限と等しい場合は採用）。
    judged.promoted = judged.games >= policy.min_games && judged.margin >= policy.min_margin;
    return judged;
}

std::optional<std::size_t> select_promoted(std::span<const JudgedCandidate> judged) {
    std::optional<std::size_t> best;
    for (std::size_t position = 0; position < judged.size(); ++position) {
        if (!judged[position].promoted)
            continue;
        // 同じ差の候補は先頭（一覧の前の位置）を残す。
        if (!best || judged[position].margin > judged[*best].margin)
            best = position;
    }
    return best;
}

DiscoveryReport run_discovery(const RuleSearchSpace& space, const std::size_t max_count,
                              const HeldoutScore& baseline, const PromotionPolicy& policy,
                              const CandidateEvaluator& evaluator) {
    validate_policy(policy);
    const double baseline_mean = mean_score(baseline);
    const EnumerationResult enumerated = enumerate_candidates(space, max_count);

    DiscoveryReport report;
    report.total = enumerated.total;
    report.truncated = enumerated.truncated;
    report.judged.reserve(enumerated.candidates.size());
    for (const RuleCandidate& candidate : enumerated.candidates) {
        const HeldoutScore score = evaluator.evaluate_heldout(candidate);
        require(score.rule_id == candidate.id, "評価器の rule_id が候補の識別子と一致しません: " + candidate.id);
        report.judged.push_back(judge_candidate(score, baseline_mean, policy));
    }
    report.best_index = select_promoted(report.judged);
    return report;
}

std::string render_manifest(const RuleCandidate& candidate, const JudgedCandidate& judged,
                            const std::string_view heldout_set_id) {
    validate_candidate(candidate);
    require(candidate.id == judged.rule_id, "候補と判定の識別子が一致しません");
    require(!heldout_set_id.empty(), "held-out 集合の識別子は空にできません");
    require(std::isfinite(judged.mean) && std::isfinite(judged.margin), "判定の数値は有限値にしてください");

    std::ostringstream out;
    out << "{\"schema\":\"kadoka.algorithm_discovery.manifest.v1\"";
    out << ",\"rule_id\":\"" << escape_json(candidate.id) << "\"";
    out << ",\"family\":\"" << family_name(candidate.family) << "\"";
    out << ",\"parameters\":{";
    for (std::size_t position = 0; position < candidate.parameters.size(); ++position) {
        if (position > 0)
            out << ",";
        out << "\"" << escape_json(candidate.parameters[position].name) << "\":"
            << format_number(candidate.parameters[position].value);
    }
    out << "}";
    out << ",\"heldout_set_id\":\"" << escape_json(heldout_set_id) << "\"";
    out << ",\"games\":" << judged.games;
    out << ",\"mean\":" << format_number(judged.mean);
    out << ",\"margin\":" << format_number(judged.margin);
    out << ",\"promoted\":" << (judged.promoted ? "true" : "false");
    out << "}";
    return out.str();
}

} // namespace kadoka::algorithm_discovery
