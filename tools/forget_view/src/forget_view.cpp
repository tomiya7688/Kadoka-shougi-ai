#include "kadoka/forget_view/forget_view.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>

namespace kadoka::forget_view {

namespace {

/*
{
  "責務": { "mix64": "64bit 値を混ぜ合わせ、決定的な擬似乱数の種を作る（splitmix64 の仕上げ部）" },
  "引数": { "x": "混ぜる値" },
  "戻り値": { "mixed": "混ぜた値。同じ入力なら同じ値" }
}
*/
std::uint64_t mix64(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

/*
{
  "責務": { "double_bits": "double のビット表現を 64bit 整数として取り出す（設定の識別値に使う）" },
  "引数": { "value": "変換する値" },
  "戻り値": { "bits": "同じ値のビット表現" }
}
*/
std::uint64_t double_bits(double value) {
    return std::bit_cast<std::uint64_t>(value);
}

/*
{
  "責務": { "require": "条件が偽なら引数エラーにする" },
  "引数": {
    "condition": "成立を要求する条件",
    "message": "例外の説明"
  },
  "エラー": { "std::invalid_argument": "条件が偽のとき" }
}
*/
void require(bool condition, const char* message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/*
{
  "責務": { "clamp_unit": "値を [0, 1] に丸める" },
  "引数": { "value": "丸める値（有限値）" },
  "戻り値": { "clamped": "[0, 1] の値" }
}
*/
double clamp_unit(double value) {
    return std::clamp(value, 0.0, 1.0);
}

/*
{
  "責務": { "require_valid_candidate": "候補番号が評価値の候補数の範囲内かを確かめる" },
  "引数": {
    "view_scores": "検査済みの評価値",
    "candidate": "候補番号"
  },
  "エラー": { "std::invalid_argument": "候補番号が範囲外のとき" }
}
*/
void require_valid_candidate(const ViewScores& view_scores, std::size_t candidate) {
    require(candidate < view_scores.scores.front().size(), "候補番号が範囲外です");
}

/*
{
  "責務": { "require_masked_view": "忘却 view の番号が 1 以上かつ範囲内かを確かめる" },
  "引数": {
    "view_scores": "検査済みの評価値",
    "view": "忘却 view の番号"
  },
  "エラー": { "std::invalid_argument": "view が 1 未満または範囲外のとき" }
}
*/
void require_masked_view(const ViewScores& view_scores, std::size_t view) {
    require(view >= 1 && view < view_scores.scores.size(), "忘却 view の番号が範囲外です");
}

/*
{
  "責務": { "mask_hides": "view の mask が区分を隠すかを、severity の範囲を検査して判定する" },
  "引数": { "view": "判定する view", "field": "忘却可能な区分" },
  "戻り値": { "hidden": "mask の区分が一致し severity が 0 より大きければ true（仮の値 #392）" },
  "エラー": { "std::invalid_argument": "severity が [0, 1] の外・非有限のとき" }
}
*/
bool mask_hides(const MaskedView& view, StateField field) {
    if (!view.mask.has_value())
        return false;
    const double severity = view.mask->severity;
    require(std::isfinite(severity) && severity >= 0.0 && severity <= 1.0,
            "severity は [0, 1] の有限値である必要があります");
    return severity > 0.0 && !field_visible(view, field);
}

} // namespace

bool is_rule_critical(StateField field) {
    switch (field) {
    case StateField::CanonicalBoard:
    case StateField::Hands:
    case StateField::SideToMove:
    case StateField::PromotionState:
    case StateField::RepetitionState:
    case StateField::LegalMoveValidation:
    case StateField::ClockContract:
        return true;
    default:
        return false;
    }
}

StateField field_for(ForgetType type) {
    switch (type) {
    case ForgetType::Region:
        return StateField::BoardRegion;
    case ForgetType::History:
        return StateField::HistoryContext;
    case ForgetType::PieceValue:
        return StateField::PieceValueFeature;
    case ForgetType::Control:
        return StateField::ControlFeature;
    case ForgetType::Mobility:
        return StateField::MobilityFeature;
    case ForgetType::KingSafetyFeature:
        return StateField::KingSafetyFeature;
    case ForgetType::MaterialFeature:
        return StateField::MaterialFeature;
    case ForgetType::OpeningKnowledge:
        return StateField::OpeningKnowledge;
    case ForgetType::RetrievalMemory:
        return StateField::RetrievalMemory;
    case ForgetType::SearchEvidenceDetail:
        return StateField::SearchEvidenceDetail;
    }
    throw std::invalid_argument("未知の忘却の種類です");
}

MaskCheck validate_mask(const InformationMask& mask) {
    if (is_rule_critical(mask.field))
        return MaskCheck::RuleCriticalField;
    if (field_for(mask.type) != mask.field)
        return MaskCheck::FieldTypeMismatch;
    if (!std::isfinite(mask.severity) || mask.severity <= 0.0 || mask.severity > 1.0)
        return MaskCheck::SeverityOutOfRange;
    return MaskCheck::Ok;
}

const char* mask_check_name(MaskCheck result) {
    switch (result) {
    case MaskCheck::Ok:
        return "ok";
    case MaskCheck::RuleCriticalField:
        return "rule_critical_field";
    case MaskCheck::FieldTypeMismatch:
        return "field_type_mismatch";
    case MaskCheck::SeverityOutOfRange:
        return "severity_out_of_range";
    }
    return "unknown";
}

std::uint64_t hash_forget_config(const ForgetConfig& config) {
    std::uint64_t h = mix64(config.max_views);
    h = mix64(h ^ double_bits(config.severity_cap));
    h = mix64(h ^ static_cast<std::uint64_t>(config.enabled_types.size()));
    for (const ForgetType type : config.enabled_types)
        h = mix64(h ^ (static_cast<std::uint64_t>(type) + 1));
    h = mix64(h ^ config.history_cut_plies);
    h = mix64(h ^ config.region_count);
    return h;
}

void validate_config(const ForgetConfig& config) {
    require(config.max_views >= 1, "max_views は 1 以上である必要があります");
    require(std::isfinite(config.severity_cap) && config.severity_cap > 0.0 && config.severity_cap <= 1.0,
            "severity_cap は (0, 1] の有限値である必要があります");
    require(!config.enabled_types.empty(), "enabled_types は空にできません");
    require(config.history_cut_plies >= 1, "history_cut_plies は 1 以上である必要があります");
    require(config.region_count >= 1, "region_count は 1 以上である必要があります");
    for (const ForgetType type : config.enabled_types)
        require(!is_rule_critical(field_for(type)), "rule-critical な区分は忘却の種類に使えません");
}

MaskSet generate_mask_set(std::uint64_t position_key, const ForgetConfig& config, std::uint64_t seed) {
    validate_config(config);
    MaskSet set;
    set.version = kMaskSetVersion;
    set.position_key = position_key;
    set.config_hash = hash_forget_config(config);
    set.seed = seed;
    // views[0] は full view。忘却を一切適用しない。
    set.views.push_back(MaskedView{});

    std::uint64_t root = mix64(position_key);
    root = mix64(root ^ set.config_hash);
    root = mix64(root ^ seed);
    root = mix64(root ^ kMaskSetVersion);

    for (std::uint32_t index = 1; index < config.max_views; ++index) {
        const std::uint64_t h = mix64(root ^ mix64(index));
        const ForgetType type = config.enabled_types[static_cast<std::size_t>(h % config.enabled_types.size())];

        InformationMask mask;
        mask.type = type;
        mask.field = field_for(type);
        mask.severity = config.severity_cap;
        mask.seed = mix64(h ^ 0x5bd1e995ULL);
        switch (type) {
        case ForgetType::Region:
            mask.target = static_cast<std::uint32_t>(mix64(h ^ 0x27d4eb2fULL) % config.region_count);
            break;
        case ForgetType::History:
            mask.target = config.history_cut_plies;
            break;
        default:
            mask.target = 0;
            break;
        }
        // 生成規則の不整合を早く見つけるため、作った mask を必ず検査する。
        if (validate_mask(mask) != MaskCheck::Ok)
            throw std::logic_error(std::string("生成した mask が検査に失敗しました: ") +
                                   mask_check_name(validate_mask(mask)));
        set.views.push_back(MaskedView{mask});
    }
    return set;
}

void validate_view_scores(const ViewScores& view_scores) {
    require(!view_scores.scores.empty(), "view は 1 つ以上必要です");
    const std::size_t candidates = view_scores.scores.front().size();
    require(candidates >= 1, "候補は 1 つ以上必要です");
    for (const auto& row : view_scores.scores) {
        require(row.size() == candidates, "全 view の候補数は同じである必要があります");
        for (const double value : row)
            require(std::isfinite(value), "評価値は有限値である必要があります");
    }
}

std::vector<std::size_t> competition_ranks(const std::vector<double>& scores) {
    std::vector<std::size_t> ranks(scores.size(), 1);
    for (std::size_t a = 0; a < scores.size(); ++a) {
        std::size_t greater = 0;
        for (std::size_t b = 0; b < scores.size(); ++b) {
            require(std::isfinite(scores[b]), "評価値は有限値である必要があります");
            if (scores[b] > scores[a])
                ++greater;
        }
        ranks[a] = 1 + greater;
    }
    return ranks;
}

double invariance(const ViewScores& view_scores, std::size_t candidate) {
    validate_view_scores(view_scores);
    require_valid_candidate(view_scores, candidate);
    const std::size_t n = view_scores.scores.front().size();
    if (n <= 1 || view_scores.scores.size() == 1)
        return 1.0;

    const std::vector<std::size_t> full = competition_ranks(view_scores.scores.front());
    double deviation_sum = 0.0;
    for (std::size_t v = 1; v < view_scores.scores.size(); ++v) {
        const std::vector<std::size_t> ranks = competition_ranks(view_scores.scores[v]);
        const double diff = static_cast<double>(ranks[candidate]) - static_cast<double>(full[candidate]);
        deviation_sum += std::fabs(diff);
    }
    const double mean_deviation = deviation_sum / static_cast<double>(view_scores.scores.size() - 1);
    return clamp_unit(1.0 - mean_deviation / static_cast<double>(n - 1));
}

double collapse_sensitivity(const ViewScores& view_scores, std::size_t view) {
    validate_view_scores(view_scores);
    require_masked_view(view_scores, view);
    const std::size_t n = view_scores.scores.front().size();
    if (n <= 1)
        return 0.0;

    const std::vector<std::size_t> full = competition_ranks(view_scores.scores.front());
    const std::vector<std::size_t> ranks = competition_ranks(view_scores.scores[view]);
    double footrule = 0.0;
    for (std::size_t a = 0; a < n; ++a)
        footrule += std::fabs(static_cast<double>(ranks[a]) - static_cast<double>(full[a]));
    // 順位の並べ替えで取りうる最大の合計（floor(n^2 / 2)）で割り、[0, 1] へ写す。
    const double maximum = static_cast<double>((n * n) / 2);
    return clamp_unit(footrule / maximum);
}

std::vector<double> forgotten_consensus(const ViewScores& view_scores) {
    validate_view_scores(view_scores);
    const std::size_t n = view_scores.scores.front().size();
    std::vector<double> consensus(n, 0.0);
    const std::size_t masked = view_scores.scores.size() - 1;
    if (masked == 0)
        return consensus;

    for (std::size_t v = 1; v < view_scores.scores.size(); ++v) {
        const std::vector<std::size_t> ranks = competition_ranks(view_scores.scores[v]);
        for (std::size_t a = 0; a < n; ++a) {
            if (ranks[a] == 1)
                consensus[a] += 1.0;
        }
    }
    for (double& value : consensus)
        value /= static_cast<double>(masked);
    return consensus;
}

std::vector<double> robust_forget_scores(const ViewScores& view_scores, const RobustConfig& config) {
    validate_view_scores(view_scores);
    require(std::isfinite(config.lambda) && config.lambda >= 0.0, "lambda は 0 以上の有限値である必要があります");
    require(std::isfinite(config.mu) && config.mu >= 0.0, "mu は 0 以上の有限値である必要があります");

    const std::size_t n = view_scores.scores.front().size();
    // 忘却 view が無いときは full view の値を平均とし、分散と合意は 0 とする。
    const std::size_t first = view_scores.scores.size() > 1 ? 1 : 0;
    const std::size_t count = view_scores.scores.size() - first;
    const std::vector<double> consensus = forgotten_consensus(view_scores);

    std::vector<double> scores(n, 0.0);
    for (std::size_t a = 0; a < n; ++a) {
        double sum = 0.0;
        for (std::size_t v = first; v < view_scores.scores.size(); ++v)
            sum += view_scores.scores[v][a];
        const double mean = sum / static_cast<double>(count);

        double squared = 0.0;
        for (std::size_t v = first; v < view_scores.scores.size(); ++v) {
            const double diff = view_scores.scores[v][a] - mean;
            squared += diff * diff;
        }
        const double variance = squared / static_cast<double>(count);
        scores[a] = mean - config.lambda * variance + config.mu * consensus[a];
    }
    return scores;
}

std::vector<double> final_scores(const std::vector<double>& base, const ViewScores& view_scores,
                                 const RobustConfig& config) {
    validate_view_scores(view_scores);
    require(base.size() == view_scores.scores.front().size(), "基礎評価値の候補数が一致しません");
    for (const double value : base)
        require(std::isfinite(value), "基礎評価値は有限値である必要があります");
    require(std::isfinite(config.bounded_weight) && config.bounded_weight >= 0.0 && config.bounded_weight <= 1.0,
            "bounded_weight は [0, 1] の有限値である必要があります");

    const std::vector<double> robust = robust_forget_scores(view_scores, config);
    std::vector<double> result(base.size(), 0.0);
    for (std::size_t a = 0; a < base.size(); ++a) {
        const double clamped = std::clamp(robust[a], -1.0, 1.0);
        result[a] = base[a] + config.bounded_weight * clamped;
    }
    return result;
}

const char* pure_reference_name(PureReference reference) {
    switch (reference) {
    case PureReference::RegionForgetting:
        return "pure_region_forgetting_v1";
    case PureReference::FeatureForgetting:
        return "pure_feature_forgetting_v1";
    case PureReference::HistoryForgetting:
        return "pure_history_forgetting_v1";
    case PureReference::SearchDetailForgetting:
        return "pure_search_detail_forgetting_v1";
    case PureReference::ForgottenConsensus:
        return "pure_forgotten_consensus_v1";
    case PureReference::ForgetInvariance:
        return "pure_forget_invariance_v1";
    }
    return "unknown";
}

bool field_visible(const MaskedView& view, StateField field) {
    if (is_rule_critical(field))
        return true;
    if (view.mask.has_value() && view.mask->field == field)
        return false;
    return true;
}

/*
{
  "責務": { "observe_value": "見える観測値を返し、隠した区分は欠損（std::nullopt）にする" },
  "引数": { "view": "判定する view", "field": "観測する区分", "value": "有限の観測値" },
  "戻り値": { "observation": "見えれば値、隠れていれば std::nullopt" },
  "エラー": { "std::invalid_argument": "value が有限値でないとき" }
}
*/
std::optional<double> observe_value(const MaskedView& view, StateField field, double value) {
    require(std::isfinite(value), "観測値は有限値である必要があります");
    if (!field_visible(view, field))
        return std::nullopt;
    return value;
}

bool within_budget(const MaskSet& mask_set, const ForgetConfig& config) {
    validate_config(config);
    if (mask_set.config_hash != hash_forget_config(config))
        return false;
    if (mask_set.views.empty() || mask_set.views.size() > config.max_views)
        return false;
    if (mask_set.views.front().mask.has_value())
        return false;
    for (std::size_t v = 1; v < mask_set.views.size(); ++v) {
        const std::optional<InformationMask>& mask = mask_set.views[v].mask;
        if (!mask.has_value())
            return false;
        if (validate_mask(*mask) != MaskCheck::Ok)
            return false;
        if (std::find(config.enabled_types.begin(), config.enabled_types.end(), mask->type) ==
            config.enabled_types.end())
            return false;
        if (mask->severity > config.severity_cap)
            return false;
    }
    return true;
}

MaskedEvaluatorView masked_evaluator_view(const MaskedView& view, double material_value) {
    require(std::isfinite(material_value), "駒価値の観測値は有限値である必要があります");
    if (view.mask.has_value()) {
        const double severity = view.mask->severity;
        require(std::isfinite(severity) && severity >= 0.0 && severity <= 1.0,
                "severity は [0, 1] の有限値である必要があります");
    }

    // severity 0 は完全可視。0 より大きい値は、部分的な隠し方が未定義のため欠損として隠す（仮の値 #392）。
    const bool hidden =
        view.mask.has_value() && view.mask->severity > 0.0 && !field_visible(view, kEvaluatorInputField);
    MaskedEvaluatorView result;
    result.hidden_field_count = hidden ? 1 : 0;
    if (!hidden)
        result.material = material_value;
    return result;
}

std::uint64_t mask_set_id(const MaskSet& mask_set) {
    std::uint64_t h = mix64(mask_set.version);
    h = mix64(h ^ mask_set.position_key);
    h = mix64(h ^ mask_set.config_hash);
    h = mix64(h ^ mask_set.seed);
    return h;
}

ForgetTelemetry forget_telemetry(const MaskSet& mask_set, const ForgetConfig& config,
                                 const MaskedEvaluatorView& masked) {
    ForgetTelemetry telemetry;
    telemetry.mask_set_id = mask_set_id(mask_set);
    telemetry.hidden_field_count = masked.hidden_field_count;
    telemetry.within_budget = within_budget(mask_set, config);
    return telemetry;
}

std::uint32_t board_region_of(std::size_t cell) {
    require(cell < kBoardCellCount, "マスの添字が範囲外です");
    return static_cast<std::uint32_t>((cell / 9 / 3) * 3 + (cell % 9) / 3);
}

MaskedBoard apply_region_forgetting(const MaskedView& view, const BoardCells& cells) {
    const bool hidden = mask_hides(view, StateField::BoardRegion);
    if (hidden)
        require(view.mask->target < kBoardRegionCount, "Region の target が範囲外です");
    MaskedBoard result{};
    for (std::size_t cell = 0; cell < kBoardCellCount; ++cell) {
        if (!hidden || board_region_of(cell) != view.mask->target)
            result[cell] = cells[cell];
    }
    return result;
}

MaskedFeatures apply_feature_forgetting(const MaskedView& view, const EvaluatorFeatures& features) {
    /*
    {
      "責務": { "observe": "1 群の値を検査し、隠す場合は欠損にする" },
      "引数": { "field": "群の区分", "value": "観測値" },
      "戻り値": { "observation": "値または欠損" }
    }
    */
    const auto observe = [&view](StateField field, double value) -> std::optional<double> {
        require(std::isfinite(value), "観測値は有限値である必要があります");
        if (mask_hides(view, field))
            return std::nullopt;
        return value;
    };
    MaskedFeatures result;
    result.material = observe(StateField::MaterialFeature, features.material);
    result.control = observe(StateField::ControlFeature, features.control);
    result.mobility = observe(StateField::MobilityFeature, features.mobility);
    result.king_safety = observe(StateField::KingSafetyFeature, features.king_safety);
    return result;
}

std::vector<std::uint64_t> apply_history_forgetting(const MaskedView& view, const std::vector<std::uint64_t>& history) {
    if (!mask_hides(view, StateField::HistoryContext) || history.size() <= view.mask->target)
        return history;
    return {history.end() - static_cast<std::ptrdiff_t>(view.mask->target), history.end()};
}

SearchEvidence apply_search_detail_forgetting(const MaskedView& view, const SearchEvidence& evidence) {
    require(std::isfinite(evidence.shallow_score) &&
                (!evidence.deep_score.has_value() || std::isfinite(*evidence.deep_score)),
            "探索の評価値は有限値である必要があります");
    SearchEvidence result = evidence;
    if (mask_hides(view, StateField::SearchEvidenceDetail)) {
        result.deep_score.reset();
        result.deep_line.clear();
    }
    return result;
}

ViewScores score_with_shared_masks(const MaskSet& mask_set, std::size_t candidate_count,
                                   const CandidateEvaluator& evaluator) {
    require(!mask_set.views.empty() && candidate_count >= 1, "view と候補は 1 つ以上必要です");
    require(static_cast<bool>(evaluator), "評価の呼び出し口が空です");
    ViewScores result;
    result.scores.reserve(mask_set.views.size());
    for (const MaskedView& view : mask_set.views) {
        std::vector<double> row;
        row.reserve(candidate_count);
        for (std::size_t candidate = 0; candidate < candidate_count; ++candidate)
            row.push_back(evaluator(view, candidate));
        result.scores.push_back(std::move(row));
    }
    validate_view_scores(result);
    return result;
}

DiagnosticReport diagnose_forgetting(const MaskSet& mask_set, const ViewScores& view_scores,
                                     const std::vector<StateField>& unnecessary_fields, double value_tolerance) {
    validate_view_scores(view_scores);
    require(view_scores.scores.size() == mask_set.views.size(), "評価値の行数が view 数と一致しません");
    require(std::isfinite(value_tolerance) && value_tolerance >= 0.0, "許容値は 0 以上の有限値である必要があります");
    for (const StateField field : unnecessary_fields)
        require(!is_rule_critical(field), "rule-critical な区分は診断の対象にできません");

    const std::vector<double>& full = view_scores.scores.front();
    const std::vector<std::size_t> full_ranks = competition_ranks(full);
    const auto full_best = std::max_element(full.begin(), full.end()) - full.begin();
    const std::uint64_t id = mask_set_id(mask_set);

    DiagnosticReport report;
    // 区分ごとの sensitivity の合計と件数。map により出力は区分の順になる。
    std::map<StateField, std::pair<double, std::size_t>> totals;
    for (std::size_t v = 1; v < mask_set.views.size(); ++v) {
        require(mask_set.views[v].mask.has_value(), "忘却 view に mask がありません");
        const std::vector<double>& row = view_scores.scores[v];
        DiagnosticRecord record;
        record.mask_set_id = id;
        record.view = v;
        record.field = mask_set.views[v].mask->field;
        record.target = mask_set.views[v].mask->target;
        record.decision_stable = std::max_element(row.begin(), row.end()) - row.begin() == full_best;
        record.value_stable = std::equal(row.begin(), row.end(), full.begin(), [value_tolerance](double a, double b) {
            return std::fabs(a - b) <= value_tolerance;
        });
        record.policy_stable = competition_ranks(row) == full_ranks;
        record.sensitivity = collapse_sensitivity(view_scores, v);
        totals[record.field].first += record.sensitivity;
        ++totals[record.field].second;
        report.records.push_back(record);
    }
    for (const auto& [field, total] : totals) {
        FieldDiagnosis diagnosis;
        diagnosis.field = field;
        diagnosis.importance = total.first / static_cast<double>(total.second);
        if (std::find(unnecessary_fields.begin(), unnecessary_fields.end(), field) != unnecessary_fields.end())
            diagnosis.shortcut_risk = diagnosis.importance;
        report.fields.push_back(diagnosis);
    }
    return report;
}

} // namespace kadoka::forget_view
