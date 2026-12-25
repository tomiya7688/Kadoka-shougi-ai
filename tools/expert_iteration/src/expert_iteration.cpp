#include "kadoka/expert_iteration/expert_iteration.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace kadoka::expert_iteration {

namespace {

/*
{
  "責務": { "trim": "文字列の前後の空白を取り除く" },
  "引数": { "text": "対象の文字列" },
  "戻り値": "前後の空白を除いた文字列"
}
*/
std::string trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos)
        return {};
    const auto last = text.find_last_not_of(" \t\r");
    return std::string(text.substr(first, last - first + 1));
}

/*
{
  "責務": { "split_fields": "区切り文字で分ける。末尾が空でも空の欄として残す" },
  "引数": { "text": "対象の文字列", "sep": "区切り文字" },
  "戻り値": "欄の一覧"
}
*/
std::vector<std::string> split_fields(std::string_view text, char sep) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        const auto pos = text.find(sep, start);
        if (pos == std::string_view::npos) {
            fields.emplace_back(text.substr(start));
            break;
        }
        fields.emplace_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return fields;
}

/*
{
  "責務": { "to_double": "文字列を実数に変換する。全体が数値でなければ例外にする" },
  "引数": { "text": "数値の文字列" },
  "戻り値": "変換した値"
}
*/
double to_double(const std::string& text) {
    std::size_t used = 0;
    double value = 0.0;
    try {
        value = std::stod(text, &used);
    } catch (const std::exception&) {
        throw std::invalid_argument("数値として読めません: " + text);
    }
    if (used != text.size())
        throw std::invalid_argument("数値として読めません: " + text);
    return value;
}

/*
{
  "責務": { "to_u64": "文字列を非負整数に変換する。全体が数値でなければ例外にする" },
  "引数": { "text": "整数の文字列" },
  "戻り値": "変換した値"
}
*/
std::uint64_t to_u64(const std::string& text) {
    std::size_t used = 0;
    unsigned long long value = 0;
    try {
        value = std::stoull(text, &used);
    } catch (const std::exception&) {
        throw std::invalid_argument("整数として読めません: " + text);
    }
    if (used != text.size())
        throw std::invalid_argument("整数として読めません: " + text);
    return static_cast<std::uint64_t>(value);
}

/*
{
  "責務": { "format_double": "実数を、読み直して同じ値になる精度の文字列にする" },
  "引数": { "value": "実数" },
  "戻り値": "文字列"
}
*/
std::string format_double(double value) {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
    return out.str();
}

/*
{
  "責務": { "check_plain_field": "テキスト形式の欄にタブと改行が含まれないことを確かめる" },
  "引数": { "field": "欄の文字列" },
  "戻り値": "なし。含む場合は std::invalid_argument を投げる"
}
*/
void check_plain_field(const std::string& field) {
    if (field.find_first_of("\t\n\r") != std::string::npos)
        throw std::invalid_argument("タブと改行を含む欄は保存できません");
}

/*
{
  "責務": { "clamp01": "値を 0 から 1 の範囲に丸める" },
  "引数": { "value": "値" },
  "戻り値": "丸めた値"
}
*/
double clamp01(double value) {
    return std::clamp(value, 0.0, 1.0);
}

/*
{
  "責務": { "dot": "2つのベクトルの内積を返す（長さは呼び出し側が確かめる）" },
  "引数": { "a": "ベクトル", "b": "ベクトル" },
  "戻り値": "内積"
}
*/
double dot(const std::vector<double>& a, const std::vector<double>& b) {
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i)
        sum += a[i] * b[i];
    return sum;
}

} // namespace

QualityThresholds parse_thresholds(std::string_view text) {
    QualityThresholds thresholds;
    std::istringstream lines{std::string(text)};
    std::string raw;
    while (std::getline(lines, raw)) {
        const auto semicolon = raw.find(';');
        const std::string line = trim(semicolon == std::string::npos ? raw : raw.substr(0, semicolon));
        if (line.empty() || line.front() == '#')
            continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos)
            throw std::invalid_argument("'=' の無い行: " + line);
        const std::string key = trim(line.substr(0, eq));
        const std::string value = trim(line.substr(eq + 1));

        if (key == "shallow_nodes")
            thresholds.shallow_nodes = to_u64(value);
        else if (key == "shallow_weight")
            thresholds.shallow_weight = to_double(value);
        else if (key == "min_weight")
            thresholds.min_weight = to_double(value);
        else if (key == "promote_win_rate")
            thresholds.promote_win_rate = to_double(value);
        else if (key == "min_held_out_win_rate")
            thresholds.min_held_out_win_rate = to_double(value);
        else if (key == "max_regression_rate")
            thresholds.max_regression_rate = to_double(value);
        else if (key == "plateau_window")
            thresholds.plateau_window = static_cast<std::size_t>(to_u64(value));
        else if (key == "plateau_elo_window")
            thresholds.plateau_elo_window = to_double(value);
        else if (key == "plateau_kl_ratio")
            thresholds.plateau_kl_ratio = to_double(value);
        else
            throw std::invalid_argument("未知の閾値キー: " + key);
    }
    return thresholds;
}

std::vector<double> make_soft_policy(const std::vector<double>& visits, double temperature) {
    if (visits.empty())
        return {};
    if (!(temperature > 0.0))
        throw std::invalid_argument("温度は正の値にしてください");

    std::vector<double> policy;
    policy.reserve(visits.size());
    double total = 0.0;
    for (const double visit : visits) {
        if (visit < 0.0)
            throw std::invalid_argument("訪問数は負にできません");
        const double weighted = std::pow(visit, 1.0 / temperature);
        policy.push_back(weighted);
        total += weighted;
    }
    if (!(total > 0.0))
        throw std::invalid_argument("全候補の訪問数が0です");
    for (double& value : policy)
        value /= total;
    return policy;
}

QualityGateResult evaluate_quality(const ImprovedTarget& target, double calibration,
                                   const QualityThresholds& thresholds,
                                   const std::set<std::string>& known_failure_clusters) {
    QualityGateResult result;
    result.recorded_disagreement = clamp01(target.disagreement);

    if (target.candidates.empty()) {
        result.reason = "空候補のため reject";
        return result;
    }
    if (target.soft_policy.size() != target.candidates.size()) {
        result.reason = "soft policy の長さが候補数と一致しないため reject";
        return result;
    }
    double sum = 0.0;
    for (const double p : target.soft_policy) {
        if (p < 0.0) {
            result.reason = "soft policy に負の値があるため reject";
            return result;
        }
        sum += p;
    }
    if (std::abs(sum - 1.0) > 1e-6) {
        result.reason = "soft policy の合計が1ではないため reject";
        return result;
    }

    if (target.forced_move.has_value()) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < target.candidates.size(); ++i) {
            if (target.candidates[i].visits > target.candidates[best].visits)
                best = i;
        }
        if (target.candidates[best].move != *target.forced_move) {
            result.reason = "forced 結果と矛盾するため reject";
            return result;
        }
    }

    // 教師は truth ではない。校正値と確信度の積を基本重みにする。
    double weight = clamp01(calibration) * clamp01(target.confidence);
    if (target.provenance.nodes < thresholds.shallow_nodes)
        weight *= thresholds.shallow_weight;
    if (weight < thresholds.min_weight) {
        result.reason = "重みが下限未満のため reject";
        return result;
    }

    result.accepted = true;
    result.weight = weight;
    result.requery_other_teacher = !target.cluster.empty() && known_failure_clusters.count(target.cluster) > 0;
    result.reason = result.requery_other_teacher ? "採用（既知の失敗クラスタのため再照会が必要）" : "採用";
    return result;
}

std::optional<std::size_t> route_teacher(const std::vector<TeacherProfile>& teachers, const RouteSignals& signals,
                                         double budget) {
    double need = 0.5 * (1.0 - clamp01(signals.student_confidence)) + 0.5 * clamp01(signals.disagreement) +
                  (signals.tactical ? 0.25 : 0.0);
    need = clamp01(need);

    std::optional<std::size_t> best;
    double best_score = -1.0;
    for (std::size_t i = 0; i < teachers.size(); ++i) {
        const auto& teacher = teachers[i];
        if (!teacher.applicable || teacher.cost > budget)
            continue;
        const double score =
            need * teacher.historical_accuracy * signals.expected_info_gain / std::max(teacher.cost, 1e-9);
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

std::vector<std::size_t> select_active_positions(const std::vector<SampleSignals>& signals, std::size_t budget) {
    std::vector<std::pair<double, std::size_t>> ranked;
    ranked.reserve(signals.size());
    for (std::size_t i = 0; i < signals.size(); ++i) {
        const auto& s = signals[i];
        double priority = (1.0 - clamp01(s.student_confidence)) + clamp01(s.disagreement) + s.regret;
        if (s.unseen)
            priority += 0.5;
        if (s.league_repeated_loss)
            priority += 0.5;
        ranked.emplace_back(priority, i);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    std::vector<std::size_t> selected;
    const std::size_t count = std::min(budget, ranked.size());
    selected.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        selected.push_back(ranked[i].second);
    return selected;
}

LinearPolicyValueStudent::LinearPolicyValueStudent(std::size_t candidate_dim, std::size_t state_dim)
    : candidate_dim_(candidate_dim), state_dim_(state_dim), policy_weights_(candidate_dim, 0.0),
      value_weights_(state_dim, 0.0) {}

std::vector<double> LinearPolicyValueStudent::policy(const std::vector<std::vector<double>>& candidate_features) const {
    std::vector<double> scores;
    scores.reserve(candidate_features.size());
    for (const auto& row : candidate_features) {
        if (row.size() != candidate_dim_)
            throw std::invalid_argument("候補特徴量の次元が違います");
        scores.push_back(dot(policy_weights_, row));
    }
    if (scores.empty())
        return {};

    // 最大値を引いてから指数を取り、桁あふれを避ける。
    const double max_score = *std::max_element(scores.begin(), scores.end());
    double total = 0.0;
    for (double& s : scores) {
        s = std::exp(s - max_score);
        total += s;
    }
    for (double& s : scores)
        s /= total;
    return scores;
}

double LinearPolicyValueStudent::value(const std::vector<double>& state_features) const {
    if (state_features.size() != state_dim_)
        throw std::invalid_argument("局面特徴量の次元が違います");
    return std::tanh(dot(value_weights_, state_features));
}

double LinearPolicyValueStudent::train_epoch(const std::vector<StudentExample>& examples, double learning_rate) {
    if (examples.empty())
        return 0.0;

    double loss_sum = 0.0;
    double weight_sum = 0.0;
    for (const auto& ex : examples) {
        if (ex.weight < 0.0)
            throw std::invalid_argument("学習例の重みは負にできません");
        if (ex.soft_policy.size() != ex.candidate_features.size())
            throw std::invalid_argument("soft target の長さが候補数と違います");

        const std::vector<double> p = policy(ex.candidate_features);
        double ce = 0.0;
        for (std::size_t i = 0; i < p.size(); ++i)
            ce -= ex.soft_policy[i] * std::log(std::max(p[i], 1e-12));

        const double v = value(ex.state_features);
        const double err = v - ex.value_target;
        loss_sum += ex.weight * (ce + err * err);
        weight_sum += ex.weight;

        // 方策の勾配は (p − 目標) × 重み。
        for (std::size_t i = 0; i < p.size(); ++i) {
            const double grad = (p[i] - ex.soft_policy[i]) * ex.weight;
            for (std::size_t d = 0; d < candidate_dim_; ++d)
                policy_weights_[d] -= learning_rate * grad * ex.candidate_features[i][d];
        }
        // 価値は tanh の微分を含む二乗誤差の勾配。
        const double value_grad = 2.0 * err * (1.0 - v * v) * ex.weight;
        for (std::size_t d = 0; d < state_dim_; ++d)
            value_weights_[d] -= learning_rate * value_grad * ex.state_features[d];
    }
    if (!(weight_sum > 0.0))
        return 0.0;
    return loss_sum / weight_sum;
}

std::string LinearPolicyValueStudent::weights_text() const {
    std::ostringstream out;
    for (std::size_t i = 0; i < policy_weights_.size(); ++i)
        out << (i == 0 ? "" : " ") << format_double(policy_weights_[i]);
    out << '|';
    for (std::size_t i = 0; i < value_weights_.size(); ++i)
        out << (i == 0 ? "" : " ") << format_double(value_weights_[i]);
    return out.str();
}

void LinearPolicyValueStudent::load_weights(std::string_view text) {
    const auto bar = text.find('|');
    if (bar == std::string_view::npos)
        throw std::invalid_argument("重みの形式が違います（'|' がありません）");

    const auto read_row = [](std::string_view part, std::size_t expected) {
        std::vector<double> values;
        std::istringstream tokens{std::string(part)};
        std::string token;
        while (tokens >> token)
            values.push_back(to_double(token));
        if (values.size() != expected)
            throw std::invalid_argument("重みの次元が違います");
        return values;
    };
    auto policy_weights = read_row(text.substr(0, bar), candidate_dim_);
    auto value_weights = read_row(text.substr(bar + 1), state_dim_);
    policy_weights_ = std::move(policy_weights);
    value_weights_ = std::move(value_weights);
}

double same_compute_win_rate(std::size_t wins, std::size_t draws, std::size_t losses) {
    const std::size_t total = wins + draws + losses;
    if (total == 0)
        throw std::invalid_argument("対局数が0です");
    return (static_cast<double>(wins) + 0.5 * static_cast<double>(draws)) / static_cast<double>(total);
}

std::optional<double> compute_per_elo(double teacher_compute_ms, double elo_gain) {
    if (!(elo_gain > 0.0))
        return std::nullopt;
    return teacher_compute_ms / elo_gain;
}

PromotionDecision decide_promotion(const EvaluationSummary& summary, const QualityThresholds& thresholds) {
    if (summary.win_rate_vs_parent < thresholds.promote_win_rate)
        return {false, "旧世代に対する勝率が閾値未満のため rollback"};
    if (summary.held_out_win_rate < thresholds.min_held_out_win_rate)
        return {false, "held-out 勝率が閾値未満のため rollback"};
    if (summary.regression_rate > thresholds.max_regression_rate)
        return {false, "後退率が上限を超えたため rollback"};
    return {true, "全ての閾値を満たしたため昇格"};
}

std::uint64_t GenerationStore::add_candidate(GenerationRecord record) {
    record.id = static_cast<std::uint64_t>(records_.size()) + 1;
    record.parent = current_;
    record.status = GenerationStatus::Candidate;
    records_.push_back(std::move(record));
    return records_.back().id;
}

PromotionDecision GenerationStore::apply_decision(std::uint64_t id, const EvaluationSummary& evaluation,
                                                  const QualityThresholds& thresholds) {
    if (id == 0 || id > records_.size())
        throw std::invalid_argument("世代 id が存在しません");
    GenerationRecord& record = records_[id - 1];
    if (record.status != GenerationStatus::Candidate)
        throw std::invalid_argument("候補状態の世代ではありません");

    record.evaluation = evaluation;
    const PromotionDecision decision = decide_promotion(evaluation, thresholds);
    record.status = decision.promoted ? GenerationStatus::Promoted : GenerationStatus::RolledBack;
    record.reason = decision.reason;
    if (decision.promoted)
        current_ = id;
    return decision;
}

std::string GenerationStore::serialize() const {
    std::ostringstream out;
    out << "current\t" << (current_ ? std::to_string(*current_) : std::string("none")) << '\n';
    for (const auto& r : records_) {
        const std::string fields[] = {r.student_checkpoint, r.teacher_set_version, r.dataset_snapshot,
                                      r.training_config, r.reason};
        for (const auto& f : fields)
            check_plain_field(f);
        out << "gen\t" << r.id << '\t' << (r.parent ? std::to_string(*r.parent) : std::string("none")) << '\t'
            << static_cast<int>(r.status) << '\t' << r.student_checkpoint << '\t' << r.teacher_set_version << '\t'
            << r.dataset_snapshot << '\t' << r.training_config << '\t' << format_double(r.evaluation.win_rate_vs_parent)
            << '\t' << format_double(r.evaluation.held_out_win_rate) << '\t'
            << format_double(r.evaluation.regression_rate) << '\t' << format_double(r.evaluation.league_rating) << '\t'
            << r.reason << '\n';
    }
    return out.str();
}

GenerationStore GenerationStore::parse(std::string_view text) {
    GenerationStore store;
    std::istringstream lines{std::string(text)};
    std::string line;
    bool header_seen = false;
    while (std::getline(lines, line)) {
        if (line.empty())
            continue;
        const auto fields = split_fields(line, '\t');
        if (!header_seen) {
            if (fields.size() != 2 || fields[0] != "current")
                throw std::invalid_argument("current の行がありません");
            if (fields[1] != "none")
                store.current_ = to_u64(fields[1]);
            header_seen = true;
            continue;
        }
        if (fields.size() != 13 || fields[0] != "gen")
            throw std::invalid_argument("世代の行の欄数が違います");

        GenerationRecord r;
        r.id = to_u64(fields[1]);
        if (fields[2] != "none")
            r.parent = to_u64(fields[2]);
        const auto status = to_u64(fields[3]);
        if (status > 2)
            throw std::invalid_argument("世代の状態が不正です");
        r.status = static_cast<GenerationStatus>(status);
        r.student_checkpoint = fields[4];
        r.teacher_set_version = fields[5];
        r.dataset_snapshot = fields[6];
        r.training_config = fields[7];
        r.evaluation.win_rate_vs_parent = to_double(fields[8]);
        r.evaluation.held_out_win_rate = to_double(fields[9]);
        r.evaluation.regression_rate = to_double(fields[10]);
        r.evaluation.league_rating = to_double(fields[11]);
        r.reason = fields[12];
        if (r.id != store.records_.size() + 1)
            throw std::invalid_argument("世代 id が連番ではありません");
        store.records_.push_back(std::move(r));
    }
    if (!header_seen)
        throw std::invalid_argument("空の checkpoint です");
    if (store.current_) {
        const auto id = *store.current_;
        if (id == 0 || id > store.records_.size() || store.records_[id - 1].status != GenerationStatus::Promoted)
            throw std::invalid_argument("現行世代が昇格済みの世代を指していません");
    }
    return store;
}

PlateauSignal detect_plateau(const std::vector<double>& ratings, const std::vector<double>& disagreements,
                             const std::vector<double>& kl_values, const QualityThresholds& thresholds) {
    PlateauSignal signal;
    const std::size_t window = thresholds.plateau_window;
    if (window < 2 || ratings.size() < window || disagreements.size() < window || kl_values.size() < window)
        return signal;

    const auto rating_tail = ratings.end() - static_cast<std::ptrdiff_t>(window);
    const auto [min_it, max_it] = std::minmax_element(rating_tail, ratings.end());
    signal.rating_plateau = (*max_it - *min_it) < thresholds.plateau_elo_window;

    const double disagreement_first = disagreements[disagreements.size() - window];
    const double disagreement_last = disagreements.back();
    signal.disagreement_drop = disagreement_last < disagreement_first;

    const double kl_first = kl_values[kl_values.size() - window];
    const double kl_last = kl_values.back();
    signal.kl_shrink = kl_last <= thresholds.plateau_kl_ratio * kl_first;

    signal.plateau = signal.rating_plateau && (signal.disagreement_drop || signal.kl_shrink);
    if (signal.plateau) {
        signal.suggested_actions = {
            "別の（より強い、または異なる）Teacher を投入する",
            "adversarial positions を追加する",
            "old checkpoint exploiter を作る",
            "external data を取り込む",
            "exploration を増やす",
        };
    }
    return signal;
}

ReplayBuffer::ReplayBuffer(const std::size_t capacity_per_source) : capacity_per_source_(capacity_per_source) {
    if (capacity_per_source_ == 0)
        throw std::invalid_argument("リプレイバッファの出所ごとの上限は 1 以上が必要です");
}

void ReplayBuffer::add(ReplayEntry entry) {
    // 同じ出所の件数が上限に達していれば、その出所で最も古い件を捨てる。
    const auto same_source = [&entry](const ReplayEntry& stored) { return stored.source == entry.source; };
    const auto same_count = std::count_if(entries_.begin(), entries_.end(), same_source);
    if (static_cast<std::size_t>(same_count) >= capacity_per_source_) {
        const auto oldest = std::find_if(entries_.begin(), entries_.end(), same_source);
        entries_.erase(oldest);
    }
    entries_.push_back(std::move(entry));
}

const std::vector<ReplayEntry>& ReplayBuffer::entries() const {
    return entries_;
}

std::size_t ReplayBuffer::size() const {
    return entries_.size();
}

std::vector<std::size_t> balanced_source_sample(const std::vector<ReplayEntry>& entries, const std::size_t count) {
    // 出所を最初に現れた順に並べ、各出所の添字を新しい順に積む。
    std::vector<std::string> sources;
    std::vector<std::vector<std::size_t>> pools;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        auto found = std::find(sources.begin(), sources.end(), entries[i].source);
        if (found == sources.end()) {
            sources.push_back(entries[i].source);
            pools.emplace_back();
            found = sources.end() - 1;
        }
        pools[static_cast<std::size_t>(found - sources.begin())].push_back(i);
    }
    for (auto& pool : pools)
        std::reverse(pool.begin(), pool.end());

    // 出所を順番に1件ずつ取り出す。全ての出所が尽きるか count 件に達すると止まる。
    std::vector<std::size_t> picked;
    std::vector<std::size_t> cursor(pools.size(), 0);
    bool progressed = true;
    while (picked.size() < count && progressed) {
        progressed = false;
        for (std::size_t source = 0; source < pools.size() && picked.size() < count; ++source) {
            if (cursor[source] < pools[source].size()) {
                picked.push_back(pools[source][cursor[source]]);
                ++cursor[source];
                progressed = true;
            }
        }
    }
    return picked;
}

std::vector<StudentExpertPort> merlin_bidirectional_ports(std::uint64_t generation_id) {
    return {
        StudentExpertPort{"merlin_to_student", "賢者メリースライム", generation_id},
        StudentExpertPort{"student_to_merlin", "賢者メリースライム", generation_id},
    };
}

OfficialAiIdentity official_identity() {
    return OfficialAiIdentity{
        "だから僕は将棋をやめた",
        "#313",
        "汎用 Expert Iteration Preset は #302 の Preset として別に公開する。本AIは Kadoka の Expert "
        "群を使う公式個体である",
    };
}

std::uint64_t run_generation(const ExpertIterationInput& input, LinearPolicyValueStudent& student,
                             GenerationStore& store, const QualityThresholds& thresholds) {
    if (!input.teach || !input.evaluate)
        throw std::invalid_argument("teach と evaluate は必須です");

    // position_budget が 0 なら全局面を再解析対象にする。
    std::vector<SampleSignals> signals;
    signals.reserve(input.positions.size());
    for (const auto& position : input.positions)
        signals.push_back(position.sample_signals);
    std::vector<std::size_t> chosen;
    if (input.position_budget == 0) {
        chosen.resize(input.positions.size());
        for (std::size_t i = 0; i < chosen.size(); ++i)
            chosen[i] = i;
    } else {
        chosen = select_active_positions(signals, input.position_budget);
    }

    std::vector<StudentExample> examples;
    for (const std::size_t index : chosen) {
        const auto& position = input.positions[index];
        RouteSignals route;
        route.student_confidence = position.sample_signals.student_confidence;
        route.disagreement = position.sample_signals.disagreement;
        route.tactical = position.sample_signals.league_repeated_loss;

        const auto teacher_index = route_teacher(input.teachers, route, input.route_budget);
        if (!teacher_index)
            continue;
        const TeacherProfile& teacher = input.teachers[*teacher_index];
        ImprovedTarget target = input.teach(position, teacher);
        if (target.candidates.size() != position.candidate_features.size())
            throw std::invalid_argument("改善 target の候補数が局面の候補数と違います");

        QualityGateResult gate =
            evaluate_quality(target, teacher.historical_accuracy, thresholds, input.failure_clusters);
        if (gate.requery_other_teacher) {
            // 既知の失敗クラスタでは、この教師以外へ再照会する。
            std::vector<TeacherProfile> others;
            for (const auto& t : input.teachers) {
                if (t.teacher_id != teacher.teacher_id)
                    others.push_back(t);
            }
            const auto other_index = route_teacher(others, route, input.route_budget);
            if (other_index) {
                const TeacherProfile& other = others[*other_index];
                target = input.teach(position, other);
                if (target.candidates.size() != position.candidate_features.size())
                    throw std::invalid_argument("改善 target の候補数が局面の候補数と違います");
                gate = evaluate_quality(target, other.historical_accuracy, thresholds, input.failure_clusters);
            }
        }
        if (!gate.accepted)
            continue;

        examples.push_back(StudentExample{position.candidate_features, position.state_features, target.soft_policy,
                                          target.value, gate.weight});
    }

    // 親の重みを壊さないため、学習は複製に対して行う。
    LinearPolicyValueStudent trained = student;
    for (int epoch = 0; epoch < input.epochs; ++epoch)
        trained.train_epoch(examples, input.learning_rate);
    const EvaluationSummary evaluation = input.evaluate(trained);

    GenerationRecord record;
    record.student_checkpoint = trained.weights_text();
    record.teacher_set_version = input.teacher_set_version;
    record.dataset_snapshot = input.dataset_snapshot;
    record.training_config = input.training_config;
    const std::uint64_t id = store.add_candidate(std::move(record));
    const PromotionDecision decision = store.apply_decision(id, evaluation, thresholds);
    if (decision.promoted)
        student = trained;
    return id;
}

} // namespace kadoka::expert_iteration
