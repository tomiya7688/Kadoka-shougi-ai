#include "kadoka/egoguitar/tuning.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <limits>
#include <locale>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace kadoka::shogi::egoguitar {

namespace {

// 自動調整の 1 規則の範囲（下限・上限）。候補の作成で切り取る
constexpr std::size_t kMinInitialCandidates = 1;
constexpr std::size_t kMaxInitialCandidates = 64;
constexpr std::uint32_t kMinRolloutCap = 1;
constexpr std::uint32_t kMaxRolloutCap = 256;
constexpr double kMinCVisit = 0.0;
constexpr double kMaxCVisit = 1000.0;
constexpr double kMinCScale = 0.01;
constexpr double kMaxCScale = 100.0;

// 固定の候補規則の数（4 つの数値 × 増やす・減らす）
constexpr std::uint64_t kTuningRuleCount = 8;

// 教師の合計が 1 からずれてよい許容差
constexpr double kTeacherSumTolerance = 1e-9;

// 1 世代の試行数の上限は有効局数の何倍か（違法手や例外が多いときに止めるため）
constexpr std::uint64_t kMaxAttemptFactor = 2;

// 初期重みの振れ幅（seed から (-0.01, 0.01) の値を作る）
constexpr double kInitialWeightScale = 0.02;

/*
{
  "責務": { "validate_tunable_numbers": "自動調整の数値が仕様の範囲内かを確かめる" },
  "処理": [
    "initial_candidates と rollout_cap が 1 未満なら例外",
    "c_visit が負または非有限なら例外",
    "c_scale が正の有限値でなければ例外"
  ],
  "引数": { "numbers": "確かめる数値" },
  "副作用": { "なし": "値は変更しない" },
  "エラー": { "std::invalid_argument": "範囲外の値がある場合" }
}
*/
void validate_tunable_numbers(const TunableNumbers& numbers) {
    if (numbers.initial_candidates < 1) {
        throw std::invalid_argument("egoguitar tuning initial_candidates must be at least 1");
    }
    if (numbers.rollout_cap < 1) {
        throw std::invalid_argument("egoguitar tuning rollout_cap must be at least 1");
    }
    if (!std::isfinite(numbers.c_visit) || numbers.c_visit < 0.0) {
        throw std::invalid_argument("egoguitar tuning c_visit must be a non-negative finite value");
    }
    if (!std::isfinite(numbers.c_scale) || numbers.c_scale <= 0.0) {
        throw std::invalid_argument("egoguitar tuning c_scale must be a positive finite value");
    }
}

/*
{
  "責務": { "validate_options": "対局数と判定の定数が仕様の範囲内かを確かめる" },
  "処理": [
    "games が 2 未満なら例外（標準誤差が求まらないため）",
    "z_value が正の有限値でなければ例外",
    "adoption_threshold が有限でなければ例外"
  ],
  "引数": { "options": "確かめる設定" },
  "副作用": { "なし": "値は変更しない" },
  "エラー": { "std::invalid_argument": "範囲外の値がある場合" }
}
*/
void validate_options(const TuningOptions& options) {
    if (options.games < 2) {
        throw std::invalid_argument("egoguitar tuning games must be at least 2");
    }
    if (!std::isfinite(options.z_value) || options.z_value <= 0.0) {
        throw std::invalid_argument("egoguitar tuning z_value must be a positive finite value");
    }
    if (!std::isfinite(options.adoption_threshold)) {
        throw std::invalid_argument("egoguitar tuning adoption_threshold must be finite");
    }
}

/*
{
  "責務": { "clamp_double": "実数を範囲へ切り取る" },
  "引数": { "value": "切り取る値", "low": "下限", "high": "上限" },
  "戻り値": { "clamped": "下限以上・上限以下の値" }
}
*/
double clamp_double(double value, double low, double high) {
    return std::clamp(value, low, high);
}

/*
{
  "責務": { "unit_from_bits": "64 ビットの乱数から (0,1) の開区間の実数を作る" },
  "処理": ["上位 53 ビットに 0.5 を足して 2^53 で割る。0 と 1 を取らない"],
  "引数": { "bits": "一様な 64 ビットの乱数" },
  "戻り値": { "unit": "(0,1) の実数" }
}
*/
double unit_from_bits(std::uint64_t bits) {
    return (static_cast<double>(bits >> 11) + 0.5) / 9007199254740992.0;
}

/*
{
  "責務": { "split_lines": "テキストを改行で分ける。末尾の改行で生じる空の行は含めない" },
  "引数": { "text": "分ける文字列" },
  "戻り値": { "lines": "行の一覧" }
}
*/
std::vector<std::string> split_lines(std::string_view text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            lines.emplace_back(text.substr(start));
            break;
        }
        lines.emplace_back(text.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

/*
{
  "責務": { "parse_unsigned": "10 進の非負整数を、余りなく読む" },
  "引数": { "text": "読む文字列", "name": "項目名（エラー文に使う）" },
  "戻り値": { "value": "読んだ値" },
  "エラー": { "std::invalid_argument": "数字だけでない、空、または 64 ビットを超える場合" }
}
*/
std::uint64_t parse_unsigned(const std::string& text, const char* name) {
    std::uint64_t value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (text.empty() || ec != std::errc{} || ptr != end) {
        throw std::invalid_argument(std::string("egoguitar checkpoint ") + name + " is not an unsigned integer");
    }
    return value;
}

/*
{
  "責務": { "parse_double": "実数を、ロケールに依らず余りなく読む" },
  "引数": { "text": "読む文字列", "name": "項目名（エラー文に使う）" },
  "戻り値": { "value": "読んだ有限の値" },
  "エラー": { "std::invalid_argument": "実数として読めない、余りがある、または有限でない場合" }
}
*/
double parse_double(const std::string& text, const char* name) {
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    double value = 0.0;
    if (!(input >> value) || !(input >> std::ws).eof() || !std::isfinite(value)) {
        throw std::invalid_argument(std::string("egoguitar checkpoint ") + name + " is not a finite number");
    }
    return value;
}

/*
{
  "責務": { "softmax_of": "logit の列から softmax の確率を作る（最大値を引いて安定に計算する）" },
  "引数": { "logits": "手ごとの logit" },
  "戻り値": { "probabilities": "手ごとの確率（合計 1）" }
}
*/
std::vector<double> softmax_of(std::span<const double> logits) {
    const double max_logit = *std::max_element(logits.begin(), logits.end());
    std::vector<double> probabilities(logits.size());
    double denominator = 0.0;
    for (std::size_t index = 0; index < logits.size(); ++index) {
        probabilities[index] = std::exp(logits[index] - max_logit);
        denominator += probabilities[index];
    }
    for (double& probability : probabilities) {
        probability /= denominator;
    }
    return probabilities;
}

/*
{
  "責務": { "logits_of": "1 局面の手ごとの logit を、重みと素性の内積で作る" },
  "引数": {
    "features": "手ごとの素性",
    "weights": "重み"
  },
  "戻り値": { "logits": "手ごとの logit" }
}
*/
std::vector<double> logits_of(const std::vector<std::vector<double>>& features, const std::vector<double>& weights) {
    std::vector<double> logits(features.size(), 0.0);
    for (std::size_t move = 0; move < features.size(); ++move) {
        double dot = 0.0;
        for (std::size_t column = 0; column < weights.size(); ++column) {
            dot += weights[column] * features[move][column];
        }
        logits[move] = dot;
    }
    return logits;
}

/*
{
  "責務": { "mean_loss": "使うサンプル全体の交差エントロピーの平均を、現在の重みで求める" },
  "引数": {
    "samples": "教師のある（空でない）サンプル",
    "weights": "現在の重み"
  },
  "戻り値": { "loss": "平均損失" },
  "エラー": { "std::invalid_argument": "教師が不正な場合（visit_cross_entropy と同じ）" }
}
*/
double mean_loss(const std::vector<const PriorSample*>& samples, const std::vector<double>& weights) {
    double total = 0.0;
    for (const PriorSample* sample : samples) {
        const std::vector<double> logits = logits_of(sample->features, weights);
        total += visit_cross_entropy(logits, sample->teacher);
    }
    return total / static_cast<double>(samples.size());
}

} // namespace

/*
{
  "責務": { "valid_games": "有効な結果（勝ち・引き分け・負け）の件数を返す" },
  "戻り値": { "games": "有効局数" }
}
*/
std::uint64_t LeagueTally::valid_games() const {
    return wins + draws + losses;
}

/*
{
  "責務": { "candidate_for_generation": "世代番号から、固定規則で候補の数値を決める（乱数は使わない）" },
  "処理": [
    "世代番号 mod 8 で規則を選ぶ。偶数は増やす向き、奇数は減らす向き",
    "規則の番号 / 2 で数値を選ぶ。initial_candidates は ±2、rollout_cap は ±16、c_visit は ±10、c_scale は ×1.25 か ÷1.25",
    "範囲の下限と上限で切る"
  ],
  "引数": {
    "current": "現在の数値",
    "generation": "完了済みの世代数"
  },
  "戻り値": { "candidate": "候補の数値。切り取りで現在と同じになることがある" },
  "エラー": { "std::invalid_argument": "current の値が範囲外" }
}
*/
TunableNumbers candidate_for_generation(const TunableNumbers& current, std::uint64_t generation) {
    validate_tunable_numbers(current);
    const std::uint64_t rule = generation % kTuningRuleCount;
    const bool increase = rule % 2 == 0;
    const std::uint64_t knob = rule / 2;
    TunableNumbers candidate = current;
    if (knob == 0) {
        const double moved = static_cast<double>(current.initial_candidates) + (increase ? 2.0 : -2.0);
        candidate.initial_candidates = static_cast<std::size_t>(clamp_double(
            moved, static_cast<double>(kMinInitialCandidates), static_cast<double>(kMaxInitialCandidates)));
    } else if (knob == 1) {
        const double moved = static_cast<double>(current.rollout_cap) + (increase ? 16.0 : -16.0);
        candidate.rollout_cap = static_cast<std::uint32_t>(
            clamp_double(moved, static_cast<double>(kMinRolloutCap), static_cast<double>(kMaxRolloutCap)));
    } else if (knob == 2) {
        const double moved = current.c_visit + (increase ? 10.0 : -10.0);
        candidate.c_visit = clamp_double(moved, kMinCVisit, kMaxCVisit);
    } else {
        const double moved = current.c_scale * (increase ? 1.25 : 1.0 / 1.25);
        candidate.c_scale = clamp_double(moved, kMinCScale, kMaxCScale);
    }
    return candidate;
}

/*
{
  "責務": { "decide_adoption": "有効局の得点率の信頼区間の下限が閾値を超えたときだけ候補を採用する" },
  "処理": [
    "得点率は勝ち 1、引き分け 0.5、負け 0。平均と標本分散から標準誤差を求める",
    "有効局が options.games に届かなければ採用しない（insufficient_games）",
    "下限 = 平均 − z × 標準誤差 が閾値を超えたら採用。超えなければ不採用（below_threshold）"
  ],
  "引数": {
    "tally": "対局結果の集計",
    "options": "対局数と判定の定数"
  },
  "戻り値": { "decision": "採用の判定" },
  "エラー": { "std::invalid_argument": "options が範囲外" }
}
*/
AdoptionDecision decide_adoption(const LeagueTally& tally, const TuningOptions& options) {
    validate_options(options);
    AdoptionDecision decision;
    const std::uint64_t games = tally.valid_games();
    decision.valid_games = games;
    if (games > 0) {
        const double count = static_cast<double>(games);
        const double wins = static_cast<double>(tally.wins);
        const double draws = static_cast<double>(tally.draws);
        // 得点の和と、得点の 2 乗の和（勝ち 1、引き分け 0.25、負け 0 を分ける）
        const double score_sum = wins + 0.5 * draws;
        const double squared_sum = wins + 0.25 * draws;
        decision.mean = score_sum / count;
        if (games >= 2) {
            const double sample_variance =
                std::max(0.0, (squared_sum - count * decision.mean * decision.mean) / (count - 1.0));
            const double standard_error = std::sqrt(sample_variance / count);
            decision.lower_bound = decision.mean - options.z_value * standard_error;
        }
    }
    if (games < options.games) {
        decision.reason = "insufficient_games";
        return decision;
    }
    if (decision.lower_bound > options.adoption_threshold) {
        decision.adopted = true;
        decision.reason = "adopted";
    } else {
        decision.reason = "below_threshold";
    }
    return decision;
}

/*
{
  "責務": { "run_tuning_generation": "1 世代のリーグ対局を行い、候補の採用を判定して次の版を作る" },
  "処理": [
    "候補を candidate_for_generation で決める",
    "有効局が options.games に届くか、試行数が 2 × games に達するまで play を呼ぶ",
    "play が例外を投げたら exception、違法手は illegal_move として数え、有効局には数えない",
    "decide_adoption で判定し、採用なら候補の数値を、不採用なら現在の数値を次の版に入れる",
    "採用の有無に関わらず世代番号を 1 増やす"
  ],
  "引数": {
    "current": "現在の版",
    "options": "対局数と判定の定数",
    "play": "1 局を進める処理"
  },
  "戻り値": { "report": "次の版、候補、集計、判定" },
  "副作用": { "なし": "current は変更しない。対局の副作用は play が持つ" },
  "エラー": { "std::invalid_argument": "options が不正、current の数値が範囲外、または play が空" }
}
*/
GenerationReport run_tuning_generation(const TuningCheckpoint& current, const TuningOptions& options,
                                       const GamePlayer& play) {
    validate_options(options);
    validate_tunable_numbers(current.numbers);
    if (!play) {
        throw std::invalid_argument("egoguitar tuning game player must not be empty");
    }
    GenerationReport report;
    report.candidate = candidate_for_generation(current.numbers, current.generation);
    const std::uint64_t max_attempts = options.games * kMaxAttemptFactor;
    std::uint64_t attempts = 0;
    while (report.tally.valid_games() < options.games && attempts < max_attempts) {
        GameKind kind = GameKind::exception;
        try {
            kind = play(report.candidate, current.numbers, attempts);
        } catch (const std::exception&) {
            kind = GameKind::exception;
        }
        switch (kind) {
        case GameKind::win:
            report.tally.wins += 1;
            break;
        case GameKind::draw:
            report.tally.draws += 1;
            break;
        case GameKind::loss:
            report.tally.losses += 1;
            break;
        case GameKind::illegal_move:
            report.tally.illegal_moves += 1;
            break;
        case GameKind::exception:
            report.tally.exceptions += 1;
            break;
        }
        ++attempts;
    }
    report.decision = decide_adoption(report.tally, options);
    report.next.generation = current.generation + 1;
    report.next.numbers = report.decision.adopted ? report.candidate : current.numbers;
    return report;
}

/*
{
  "責務": { "serialize_tuning_checkpoint": "チェックポイントをテキスト形式（版番号付き）に変換する" },
  "処理": [
    "1 行目は「文書形式名 版番号」。以降は「項目名 値」を generation、initial_candidates、rollout_cap、c_visit、c_scale の順に書く",
    "実数は 17 桁で書き、読み直すと同じ値になる（ロケールに依らない）"
  ],
  "引数": { "checkpoint": "保存する版" },
  "戻り値": { "text": "テキスト形式の内容" },
  "エラー": { "std::invalid_argument": "数値が範囲外" }
}
*/
std::string serialize_tuning_checkpoint(const TuningCheckpoint& checkpoint) {
    validate_tunable_numbers(checkpoint.numbers);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17);
    out << kTuningCheckpointFormat << ' ' << kTuningCheckpointVersion << '\n';
    out << "generation " << checkpoint.generation << '\n';
    out << "initial_candidates " << checkpoint.numbers.initial_candidates << '\n';
    out << "rollout_cap " << checkpoint.numbers.rollout_cap << '\n';
    out << "c_visit " << checkpoint.numbers.c_visit << '\n';
    out << "c_scale " << checkpoint.numbers.c_scale << '\n';
    return out.str();
}

/*
{
  "責務": { "deserialize_tuning_checkpoint": "テキスト形式のチェックポイントを読む。読めない版は読み込まない" },
  "処理": [
    "1 行目が文書形式名と版番号 1 でなければ拒否する（未知の版）",
    "項目が欠ける・順序が違う・余分な行がある・数値として読めない・範囲外の場合は拒否する"
  ],
  "引数": { "text": "テキスト形式の内容" },
  "戻り値": { "checkpoint": "読み込んだ版" },
  "エラー": { "std::invalid_argument": "上の拒否の条件のいずれかに当たる場合（理由を含む）" }
}
*/
TuningCheckpoint deserialize_tuning_checkpoint(std::string_view text) {
    const std::vector<std::string> lines = split_lines(text);
    const std::string header = std::string(kTuningCheckpointFormat) + " " + std::to_string(kTuningCheckpointVersion);
    if (lines.empty() || lines[0] != header) {
        throw std::invalid_argument("egoguitar checkpoint version is not supported");
    }
    constexpr std::size_t kItemCount = 5;
    const char* const keys[kItemCount] = {"generation", "initial_candidates", "rollout_cap", "c_visit", "c_scale"};
    if (lines.size() != kItemCount + 1) {
        throw std::invalid_argument("egoguitar checkpoint must have exactly five items after the header");
    }
    std::vector<std::string> values;
    for (std::size_t index = 0; index < kItemCount; ++index) {
        const std::string prefix = std::string(keys[index]) + " ";
        const std::string& line = lines[index + 1];
        if (line.rfind(prefix, 0) != 0) {
            throw std::invalid_argument(std::string("egoguitar checkpoint item is missing or out of order: ") +
                                        keys[index]);
        }
        values.push_back(line.substr(prefix.size()));
    }
    TuningCheckpoint checkpoint;
    checkpoint.generation = parse_unsigned(values[0], keys[0]);
    checkpoint.numbers.initial_candidates = static_cast<std::size_t>(parse_unsigned(values[1], keys[1]));
    const std::uint64_t rollout_cap = parse_unsigned(values[2], keys[2]);
    if (rollout_cap > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument("egoguitar checkpoint rollout_cap is out of range");
    }
    checkpoint.numbers.rollout_cap = static_cast<std::uint32_t>(rollout_cap);
    checkpoint.numbers.c_visit = parse_double(values[3], keys[3]);
    checkpoint.numbers.c_scale = parse_double(values[4], keys[4]);
    validate_tunable_numbers(checkpoint.numbers);
    return checkpoint;
}

/*
{
  "責務": { "apply_tuning": "基の探索規則へ自動調整の数値を反映した規則を作る" },
  "処理": ["基の規則をコピーし、4 つの数値だけを差し替える。seed・budget・score_scale_cp は変えない"],
  "引数": {
    "base": "基の探索規則",
    "numbers": "反映する数値"
  },
  "戻り値": { "config": "反映後の探索規則" },
  "エラー": { "std::invalid_argument": "数値が範囲外" }
}
*/
EgoGuitarConfig apply_tuning(const EgoGuitarConfig& base, const TunableNumbers& numbers) {
    validate_tunable_numbers(numbers);
    EgoGuitarConfig config = base;
    config.initial_candidates = numbers.initial_candidates;
    config.rollout_cap = numbers.rollout_cap;
    config.c_visit = numbers.c_visit;
    config.c_scale = numbers.c_scale;
    return config;
}

/*
{
  "責務": { "visit_teacher": "根の探索が各手に割り当てた訪問回数を、合計 1 の分布（教師）に正規化する" },
  "処理": [
    "各手の visits を合計で割る。手の順は outcome.arms と同じ",
    "合計が 0（予算 0、終局、合法手なし）なら空を返す。空の教師の局面は学習に使わない"
  ],
  "引数": { "outcome": "根探索の結果" },
  "戻り値": { "teacher": "手ごとの教師の確率。空なら学習に使わない" },
  "副作用": { "なし": "outcome は変更しない" }
}
*/
std::vector<double> visit_teacher(const GumbelOutcome& outcome) {
    std::uint64_t total = 0;
    for (const GumbelArmStats& arm : outcome.arms) {
        total += arm.visits;
    }
    if (total == 0) {
        return {};
    }
    std::vector<double> teacher;
    teacher.reserve(outcome.arms.size());
    for (const GumbelArmStats& arm : outcome.arms) {
        teacher.push_back(static_cast<double>(arm.visits) / static_cast<double>(total));
    }
    return teacher;
}

/*
{
  "責務": { "visit_cross_entropy": "手ごとの logit から softmax を作り、教師との交差エントロピーを返す" },
  "処理": ["log-softmax を最大値で安定に計算し、−Σ teacher × log p を返す"],
  "引数": {
    "logits": "手ごとの logit",
    "teacher": "手ごとの教師の確率（合計 1）"
  },
  "戻り値": { "loss": "交差エントロピー（0 以上）" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "長さが違う、空、教師が負・非有限・合計 1 でない、logit が非有限" }
}
*/
double visit_cross_entropy(std::span<const double> logits, std::span<const double> teacher) {
    if (logits.empty() || logits.size() != teacher.size()) {
        throw std::invalid_argument("egoguitar teacher and logits must be non-empty and of the same length");
    }
    double teacher_sum = 0.0;
    for (const double probability : teacher) {
        if (!std::isfinite(probability) || probability < 0.0) {
            throw std::invalid_argument("egoguitar teacher must be non-negative and finite");
        }
        teacher_sum += probability;
    }
    if (std::fabs(teacher_sum - 1.0) > kTeacherSumTolerance) {
        throw std::invalid_argument("egoguitar teacher must sum to 1");
    }
    for (const double logit : logits) {
        if (!std::isfinite(logit)) {
            throw std::invalid_argument("egoguitar logits must be finite");
        }
    }
    const double max_logit = *std::max_element(logits.begin(), logits.end());
    double denominator = 0.0;
    for (const double logit : logits) {
        denominator += std::exp(logit - max_logit);
    }
    const double log_denominator = std::log(denominator) + max_logit;
    double loss = 0.0;
    for (std::size_t index = 0; index < logits.size(); ++index) {
        if (teacher[index] > 0.0) {
            loss -= teacher[index] * (logits[index] - log_denominator);
        }
    }
    return loss;
}

/*
{
  "責務": { "train_prior_by_visits": "探索の訪問分布を教師として、線形 softmax の事前分布を決定的に学習する" },
  "処理": [
    "重みを seed から小さな値で初期化する",
    "各エポックで全サンプルの勾配（softmax − 教師）を足し、サンプル数で割って重みを減らす（全体の勾配降下）",
    "教師が空のサンプルは学習にも損失の平均にも使わない",
    "サンプルの順は渡された順のまま。乱数は初期化だけに使う"
  ],
  "引数": {
    "samples": "学習データ",
    "dimension": "素性の次元",
    "options": "学習の設定"
  },
  "戻り値": { "result": "学習後の重みと損失" },
  "副作用": { "なし": "samples は変更しない" },
  "エラー": { "std::invalid_argument": "次元が 0、素性や教師の長さが不一致、値が非有限、学習率が正でない" }
}
*/
PriorTrainResult train_prior_by_visits(std::span<const PriorSample> samples, std::size_t dimension,
                                       const PriorTrainOptions& options) {
    if (dimension == 0) {
        throw std::invalid_argument("egoguitar prior dimension must be at least 1");
    }
    if (!std::isfinite(options.learning_rate) || options.learning_rate <= 0.0) {
        throw std::invalid_argument("egoguitar prior learning_rate must be a positive finite value");
    }
    std::vector<const PriorSample*> used;
    for (const PriorSample& sample : samples) {
        if (sample.teacher.empty()) {
            continue;
        }
        if (sample.features.size() != sample.teacher.size()) {
            throw std::invalid_argument("egoguitar features and teacher must have the same number of moves");
        }
        for (const std::vector<double>& row : sample.features) {
            if (row.size() != dimension) {
                throw std::invalid_argument("egoguitar feature row must match the prior dimension");
            }
            for (const double value : row) {
                if (!std::isfinite(value)) {
                    throw std::invalid_argument("egoguitar features must be finite");
                }
            }
        }
        used.push_back(&sample);
    }

    // 初期重みは seed から作る。同じ seed なら同じ重みになる
    PriorTrainResult result;
    result.weights.assign(dimension, 0.0);
    std::mt19937_64 engine(options.seed);
    for (double& weight : result.weights) {
        weight = (unit_from_bits(engine()) - 0.5) * kInitialWeightScale;
    }
    if (used.empty()) {
        return result;
    }
    result.loss_before = mean_loss(used, result.weights);
    const double count = static_cast<double>(used.size());
    for (unsigned epoch = 0; epoch < options.epochs; ++epoch) {
        std::vector<double> gradient(dimension, 0.0);
        for (const PriorSample* sample : used) {
            const std::vector<double> probabilities = softmax_of(logits_of(sample->features, result.weights));
            for (std::size_t move = 0; move < sample->features.size(); ++move) {
                const double difference = probabilities[move] - sample->teacher[move];
                for (std::size_t column = 0; column < dimension; ++column) {
                    gradient[column] += difference * sample->features[move][column];
                }
            }
        }
        for (std::size_t column = 0; column < dimension; ++column) {
            result.weights[column] -= options.learning_rate * gradient[column] / count;
        }
    }
    result.loss_after = mean_loss(used, result.weights);
    return result;
}

} // namespace kadoka::shogi::egoguitar
