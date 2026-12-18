#include "kadoka/trap_nezumi/trap_nezumi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::trap {

namespace {

// 保存形式の版番号。形式を変えたら上げる。
constexpr const char* kProfileHeader = "trap_nezumi_profile v1";

// {
//   責務: "require_finite: 数値が有限であることを検査する",
//   引数: { "value": "検査する値", "name": "エラーに出す項目名" },
//   エラー: { "std::invalid_argument": "NaN または無限大" }
// }
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限値である必要があります");
    }
}

// {
//   責務: "require_text: 保存形式を壊す区切り文字を含まないことを検査する",
//   引数: { "text": "検査する識別子・キー", "name": "エラーに出す項目名" },
//   エラー: { "std::invalid_argument": "タブまたは改行を含む" }
// }
void require_text(const std::string& text, const char* name) {
    if (text.find_first_of("\t\n\r") != std::string::npos) {
        throw std::invalid_argument(std::string(name) + " にタブまたは改行を含めることはできません");
    }
}

// {
//   責務: "make_context_key: 文脈と思考時間から文脈キーを作る（観測と予測で同じ規則を使う）",
//   処理: ["use_timing が false なら文脈をそのまま返す", "思考時間が無ければ |none を付ける", "slow_ms 以上なら |slow、未満なら |fast を付ける"],
//   引数: { "context": "局面の文脈", "think_ms": "思考時間（省略可）", "config": "特徴の設定" },
//   戻り値: { "key": "文脈キー" }
// }
std::string make_context_key(const std::string& context, const std::optional<double>& think_ms,
                             const ModelConfig& config) {
    if (!config.use_timing) {
        return context;
    }
    if (!think_ms.has_value()) {
        return context + "|none";
    }
    require_finite(*think_ms, "think_ms");
    return context + (*think_ms >= config.timing_slow_ms ? "|slow" : "|fast");
}

// {
//   責務: "fnv1a64: 文字列の FNV-1a 64bit ハッシュを返す",
//   引数: { "text": "ハッシュする文字列" },
//   戻り値: { "hash": "64bit ハッシュ値" }
// }
std::uint64_t fnv1a64(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: "format_double: 数値を往復可能な固定書式の文字列にする",
//   引数: { "value": "変換する値" },
//   戻り値: { "text": "%.17g の文字列" }
// }
std::string format_double(const double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

// {
//   責務: "validate_model: 相手モデルの設定値の範囲を検査する",
//   引数: { "config": "検査する設定" },
//   エラー: { "std::invalid_argument": "範囲外の値" }
// }
void validate_model(const ModelConfig& config) {
    require_finite(config.temperature_cp, "temperature_cp");
    require_finite(config.prior_strength, "prior_strength");
    require_finite(config.confidence_scale, "confidence_scale");
    require_finite(config.mistake_gap_cp, "mistake_gap_cp");
    require_finite(config.calibration_ece_limit, "calibration_ece_limit");
    require_finite(config.calibration_no_data, "calibration_no_data");
    require_finite(config.timing_slow_ms, "timing_slow_ms");
    if (config.temperature_cp <= 0.0 || config.confidence_scale <= 0.0 || config.calibration_ece_limit <= 0.0) {
        throw std::invalid_argument(
            "temperature_cp・confidence_scale・calibration_ece_limit は正の値である必要があります");
    }
    if (config.prior_strength < 0.0 || config.mistake_gap_cp < 0.0 || config.timing_slow_ms < 0.0) {
        throw std::invalid_argument("prior_strength・mistake_gap_cp・timing_slow_ms は0以上である必要があります");
    }
    if (config.calibration_no_data < 0.0 || config.calibration_no_data > 1.0) {
        throw std::invalid_argument("calibration_no_data は0以上1以下である必要があります");
    }
}

// {
//   責務: "validate_policy: 搾取方針の値の範囲を検査する",
//   引数: { "policy": "検査する方針" },
//   エラー: { "std::invalid_argument": "範囲外の値" }
// }
void validate_policy(const PolicyConfig& policy) {
    require_finite(policy.max_loss_cp, "max_loss_cp");
    require_finite(policy.gain_cap_cp, "gain_cap_cp");
    require_finite(policy.min_confidence, "min_confidence");
    if (policy.max_loss_cp < 0.0 || policy.gain_cap_cp < 0.0) {
        throw std::invalid_argument("max_loss_cp と gain_cap_cp は0以上である必要があります");
    }
    if (policy.min_confidence < 0.0 || policy.min_confidence > 1.0) {
        throw std::invalid_argument("min_confidence は0以上1以下である必要があります");
    }
}

// {
//   責務: "validate_move: 候補手1つの数値と識別子を検査する",
//   引数: { "move": "検査する候補手" },
//   エラー: { "std::invalid_argument": "NaN・無限大・識別子の区切り文字混入" }
// }
void validate_move(const MoveCandidate& move) {
    require_text(move.move_id, "move_id");
    require_finite(move.base_value_cp, "base_value_cp");
    for (const ReplyCandidate& reply : move.replies) {
        require_text(reply.reply_id, "reply_id");
        require_text(reply.reply_key, "reply_key");
        require_finite(reply.value_cp, "value_cp");
    }
}

// {
//   責務: "worst_reply_cp: 候補手の最悪応手の評価を返す（応手が無ければ基準評価）",
//   引数: { "move": "候補手" },
//   戻り値: { "worst": "最悪応手の評価（cp）" }
// }
double worst_reply_cp(const MoveCandidate& move) {
    double worst = move.base_value_cp;
    for (const ReplyCandidate& reply : move.replies) {
        worst = std::min(worst, reply.value_cp);
    }
    return worst;
}

// {
//   責務: "robust_cp: 候補手の守りの評価（基準評価と最悪応手の小さい方）を返す",
//   引数: { "move": "候補手" },
//   戻り値: { "robust": "守りの評価（cp）" }
// }
double robust_cp(const MoveCandidate& move) {
    return std::min(move.base_value_cp, worst_reply_cp(move));
}

// {
//   責務: "pick_best: robust 値が最大の候補を選ぶ（同点は move_id 昇順）",
//   引数: { "moves": "候補手の一覧", "indices": "対象の添字" },
//   戻り値: { "index": "選んだ添字" }
// }
std::size_t pick_best(const std::vector<MoveCandidate>& moves, const std::vector<std::size_t>& indices) {
    std::size_t best = indices.front();
    for (const std::size_t index : indices) {
        const double value = robust_cp(moves[index]);
        const double best_value = robust_cp(moves[best]);
        if (value > best_value || (value == best_value && moves[index].move_id < moves[best].move_id)) {
            best = index;
        }
    }
    return best;
}

} // namespace

// {
//   責務: "to_string: 選択理由を固定の識別子文字列へ変換する",
//   引数: { "reason": "選択理由" },
//   戻り値: { "name": "trace に出す識別子" }
// }
std::string to_string(const SelectReason reason) {
    switch (reason) {
    case SelectReason::baseline_best:
        return "baseline_best";
    case SelectReason::exploit_selected:
        return "exploit_selected";
    case SelectReason::unknown_opponent:
        return "unknown_opponent";
    case SelectReason::low_confidence:
        return "low_confidence";
    case SelectReason::cancelled:
        return "cancelled";
    case SelectReason::all_forced_loss:
        return "all_forced_loss";
    }
    return "unknown";
}

// {
//   責務: "expected_calibration_error: 予測確率と実際の出現率の差を件数で重み付けした平均（ECE）を返す",
//   処理: ["件数が0なら nullopt を返す", "各ビンの |予測合計 - 出現合計| を全件数で割って合計する"],
//   戻り値: { "ece": "0以上の校正誤差。データが無ければ nullopt" }
// }
std::optional<double> CalibrationStats::expected_calibration_error() const {
    if (samples == 0) {
        return std::nullopt;
    }
    double total = 0.0;
    for (std::size_t bin = 0; bin < bin_count.size(); ++bin) {
        total += std::fabs(bin_predicted_sum[bin] - bin_hit_sum[bin]);
    }
    return total / static_cast<double>(samples);
}

// {
//   責務: "OpponentProfile: 相手ID を指定して空のプロファイルを作る",
//   引数: { "opponent_id": "相手の識別子（タブ・改行を含まない）" },
//   エラー: { "std::invalid_argument": "識別子が区切り文字を含む" }
// }
OpponentProfile::OpponentProfile(std::string opponent_id) : opponent_id_(std::move(opponent_id)) {
    require_text(opponent_id_, "opponent_id");
}

// {
//   責務: "observe: 1手の観測で応手の件数・ミス・校正を更新する",
//   処理: [
//     "opponent_id が一致するか検査する",
//     "文脈キーを作り、区切り文字を検査する",
//     "応手の件数を1増やす",
//     "gap_cp が mistake_gap_cp 以上ならミスとして集計する",
//     "outcomes の予測確率を10分割のビンへ加える"
//   ],
//   引数: { "observation": "観測1件", "config": "文脈キーとミス閾値の設定" },
//   戻り値: [],
//   副作用: { "profile": "件数・ミス・校正の集計を更新する" },
//   エラー: { "std::invalid_argument": "opponent_id が不一致、区切り文字混入、NaN・無限大・負の gap_cp、または予測確率が 0 から 1 の範囲外" }
// }
void OpponentProfile::observe(const Observation& observation, const ModelConfig& config) {
    validate_model(config);
    if (observation.opponent_id != opponent_id_) {
        throw std::invalid_argument("observation の opponent_id が profile と一致しません");
    }
    require_text(observation.context, "context");
    require_text(observation.observed_key, "observed_key");
    require_finite(observation.gap_cp, "gap_cp");
    if (observation.gap_cp < 0.0) {
        throw std::invalid_argument("gap_cp は0以上である必要があります");
    }
    for (const Observation::Outcome& outcome : observation.outcomes) {
        require_finite(outcome.predicted, "predicted");
        if (outcome.predicted < 0.0 || outcome.predicted > 1.0) {
            throw std::invalid_argument("predicted は0以上1以下である必要があります");
        }
    }

    // 文脈キー（思考時間の特徴を含む）へ集計する
    const std::string key = make_context_key(observation.context, observation.think_ms, config);
    ContextStats& stats = contexts_[key];
    stats.counts[observation.observed_key] += 1;
    stats.total += 1;

    // 基準評価から大きく外れた応手をミスとして数える
    if (observation.gap_cp >= config.mistake_gap_cp) {
        stats.mistakes += 1;
        stats.mistake_gap_sum_cp += observation.gap_cp;
    }

    // 予測と実際の一致を校正ビンへ加える（ビン番号は 0 から 9）
    for (const Observation::Outcome& outcome : observation.outcomes) {
        const double predicted = std::clamp(outcome.predicted, 0.0, 1.0);
        const auto bin = static_cast<std::size_t>(std::min(9.0, std::floor(predicted * 10.0)));
        calibration_.samples += 1;
        calibration_.bin_count[bin] += 1;
        calibration_.bin_predicted_sum[bin] += predicted;
        calibration_.bin_hit_sum[bin] += outcome.observed ? 1.0 : 0.0;
    }
}

// {
//   責務: "find: 文脈キーの統計を返す。未観測なら nullptr を返す",
//   引数: { "context_key": "文脈キー（思考時間特徴の付与後）" },
//   戻り値: { "stats": "統計への参照。無ければ nullptr" }
// }
const ContextStats* OpponentProfile::find(const std::string& context_key) const {
    const auto found = contexts_.find(context_key);
    return found == contexts_.end() ? nullptr : &found->second;
}

// {
//   責務: "serialize: プロファイルを版番号付きのテキストへ変換する",
//   処理: ["版の行を書く", "相手IDを書く", "文脈ごとに統計行を書く", "応手の件数を書く", "校正のビンを書く"],
//   戻り値: { "text": "保存用テキスト（タブ区切り、キー順）" }
// }
std::string OpponentProfile::serialize() const {
    std::ostringstream out;
    out << kProfileHeader << '\n';
    out << "opponent\t" << opponent_id_ << '\n';
    for (const auto& [key, stats] : contexts_) {
        out << "context\t" << key << '\t' << stats.total << '\t' << stats.mistakes << '\t'
            << format_double(stats.mistake_gap_sum_cp) << '\n';
        for (const auto& [reply_key, count] : stats.counts) {
            out << "count\t" << key << '\t' << reply_key << '\t' << count << '\n';
        }
    }
    out << "calibration\t" << calibration_.samples << '\n';
    for (std::size_t bin = 0; bin < calibration_.bin_count.size(); ++bin) {
        out << "bin\t" << bin << '\t' << calibration_.bin_count[bin] << '\t'
            << format_double(calibration_.bin_predicted_sum[bin]) << '\t'
            << format_double(calibration_.bin_hit_sum[bin]) << '\n';
    }
    return out.str();
}

// {
//   責務: "parse: serialize の出力からプロファイルを復元する",
//   処理: ["版の行を検査する", "1行ずつタブ区切りで読み、種類ごとに値を戻す", "未知の行や欠けた値は拒否する"],
//   引数: { "text": "serialize の出力" },
//   戻り値: { "profile": "復元したプロファイル" },
//   エラー: { "std::invalid_argument": "版が違う、または形式が壊れている" }
// }
OpponentProfile OpponentProfile::parse(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != kProfileHeader) {
        throw std::invalid_argument("profile の版が未対応です");
    }
    std::string opponent_id;
    bool has_opponent = false;
    OpponentProfile profile{""};
    while (std::getline(in, line)) {
        std::vector<std::string> fields;
        std::istringstream row(line);
        std::string field;
        while (std::getline(row, field, '\t')) {
            fields.push_back(field);
        }
        if (fields.empty()) {
            throw std::invalid_argument("空の行は保存形式にありません");
        }
        const std::string& kind = fields[0];
        try {
            if (kind == "opponent" && fields.size() == 2) {
                profile = OpponentProfile{fields[1]};
                has_opponent = true;
            } else if (kind == "context" && fields.size() == 5) {
                ContextStats& stats = profile.contexts_[fields[1]];
                stats.total = std::stoull(fields[2]);
                stats.mistakes = std::stoull(fields[3]);
                stats.mistake_gap_sum_cp = std::stod(fields[4]);
            } else if (kind == "count" && fields.size() == 4) {
                profile.contexts_[fields[1]].counts[fields[2]] = std::stoull(fields[3]);
            } else if (kind == "calibration" && fields.size() == 2) {
                profile.calibration_.samples = std::stoull(fields[1]);
            } else if (kind == "bin" && fields.size() == 5) {
                const std::size_t bin = std::stoull(fields[1]);
                if (bin >= profile.calibration_.bin_count.size()) {
                    throw std::invalid_argument("校正ビンの番号が範囲外です");
                }
                profile.calibration_.bin_count[bin] = std::stoull(fields[2]);
                profile.calibration_.bin_predicted_sum[bin] = std::stod(fields[3]);
                profile.calibration_.bin_hit_sum[bin] = std::stod(fields[4]);
            } else {
                throw std::invalid_argument("未知の行があります: " + kind);
            }
        } catch (const std::logic_error&) {
            throw std::invalid_argument("profile の数値が壊れています");
        }
    }
    if (!has_opponent) {
        throw std::invalid_argument("opponent の行がありません");
    }
    return profile;
}

// {
//   責務: "TrapNezumi: 相手モデル・方針・モデル版を受け取り、設定値を検査する",
//   引数: { "model": "相手モデルの設定", "policy": "搾取方針", "model_version": "相手モデルの版" },
//   エラー: { "std::invalid_argument": "設定値が範囲外" }
// }
TrapNezumi::TrapNezumi(ModelConfig model, PolicyConfig policy, std::string model_version)
    : model_(model), policy_(policy), model_version_(std::move(model_version)) {
    validate_model(model_);
    validate_policy(policy_);
    require_text(model_version_, "model_version");
}

// {
//   責務: "context_key: 文脈と思考時間から、観測と予測で共通の文脈キーを作る",
//   引数: { "context": "局面の文脈", "think_ms": "思考時間（無ければ省略）" },
//   戻り値: { "key": "文脈キー" }
// }
std::string TrapNezumi::context_key(const std::string& context, const std::optional<double>& think_ms) const {
    return make_context_key(context, think_ms, model_);
}

// {
//   責務: "confidence: 文脈の観測数と校正から信頼度（0以上1以下）を求める",
//   処理: [
//     "観測数 n から n / (n + C0) を求める",
//     "校正誤差 ECE があれば 1 - ECE / 上限 を、無ければ calibration_no_data を校正係数とする",
//     "両者の積を 0 以上 1 以下に収めて返す"
//   ],
//   引数: { "profile": "相手のプロファイル", "key": "文脈キー" },
//   戻り値: { "confidence": "0以上1以下" }
// }
double TrapNezumi::confidence(const OpponentProfile& profile, const std::string& key) const {
    const ContextStats* stats = profile.find(key);
    const double n = stats ? static_cast<double>(stats->total) : 0.0;
    const double sample_factor = n / (n + model_.confidence_scale);

    const std::optional<double> ece = profile.calibration().expected_calibration_error();
    const double calibration_factor =
        ece.has_value() ? std::max(0.0, 1.0 - *ece / model_.calibration_ece_limit) : model_.calibration_no_data;

    return std::clamp(sample_factor * calibration_factor, 0.0, 1.0);
}

// {
//   責務: "predict: 候補手の応手ごとに、相手が指す確率を縮約推定で求める",
//   処理: [
//     "応手の評価から一般 prior（温度つき softmax）を作る",
//     "同じ reply_key の prior 質量 q を求める",
//     "相手別の件数 c と κ·q を足して縮約し、キーごとの質量を正規化する",
//     "各応手の確率を、その質量を q で按分して求める",
//     "合計が 1 になるよう最後に正規化する"
//   ],
//   引数: { "move": "候補手", "profile": "相手のプロファイル", "key": "文脈キー" },
//   戻り値: { "probabilities": "move.replies と同じ順の確率。応手が無ければ空" }
// }
std::vector<double> TrapNezumi::predict(const MoveCandidate& move, const OpponentProfile& profile,
                                        const std::string& key) const {
    const std::size_t count = move.replies.size();
    if (count == 0) {
        return {};
    }

    // 一般 prior: 相手にとって良い応手（自分側の評価が低い応手）ほど指されやすい（温度 temperature_cp）
    double worst = move.replies.front().value_cp;
    for (const ReplyCandidate& reply : move.replies) {
        worst = std::min(worst, reply.value_cp);
    }
    std::vector<double> prior(count);
    double weight_sum = 0.0;
    for (std::size_t index = 0; index < count; ++index) {
        prior[index] = std::exp((worst - move.replies[index].value_cp) / model_.temperature_cp);
        weight_sum += prior[index];
    }
    for (double& value : prior) {
        value /= weight_sum;
    }

    // 同じ応手キーの prior 質量 q
    std::map<std::string, double> prior_mass;
    for (std::size_t index = 0; index < count; ++index) {
        prior_mass[move.replies[index].reply_key] += prior[index];
    }

    // 相手別の件数 c を κ·q で縮約し、キーごとの質量を正規化する
    const ContextStats* stats = profile.find(key);
    std::map<std::string, double> posterior_mass;
    double total_mass = 0.0;
    for (const auto& [reply_key, mass] : prior_mass) {
        double observed = 0.0;
        if (stats != nullptr) {
            const auto found = stats->counts.find(reply_key);
            if (found != stats->counts.end()) {
                observed = static_cast<double>(found->second);
            }
        }
        posterior_mass[reply_key] = observed + model_.prior_strength * mass;
        total_mass += posterior_mass[reply_key];
    }

    // 各応手の確率は、キーの質量を q で按分した値
    std::vector<double> probabilities(count, 0.0);
    double sum = 0.0;
    for (std::size_t index = 0; index < count; ++index) {
        const std::string& reply_key = move.replies[index].reply_key;
        const double mass = prior_mass[reply_key];
        if (mass > 0.0 && total_mass > 0.0) {
            probabilities[index] = (posterior_mass[reply_key] / total_mass) * (prior[index] / mass);
        }
        sum += probabilities[index];
    }
    if (sum > 0.0) {
        for (double& value : probabilities) {
            value /= sum;
        }
    }
    return probabilities;
}

// {
//   責務: "decide: 安全条件を満たす候補から、信頼度で重みづけした効用が最大の手を選ぶ",
//   処理: [
//     "候補が空なら例外を送出する",
//     "数値と識別子を検査し、move_id の重複を拒否する",
//     "強制負けの手を除外し、残りが無ければ all_forced_loss として基準評価最大の手を返す",
//     "robust 値の最大から max_loss_cp 以上悪い手を除外する",
//     "基準手（robust 最大）を求める",
//     "停止要求があれば基準手を cancelled で返す",
//     "文脈キーと信頼度を求め、観測が無ければ unknown_opponent、信頼度が低ければ low_confidence として基準手を返す",
//     "安全な各候補の期待評価 E を求め、gain_cap_cp で抑えて効用 (1-c)*robust + c*E を計算する",
//     "効用最大の手を選ぶ（同点は move_id 昇順）"
//   ],
//   引数: { "input": "候補・文脈・思考時間", "profile": "相手のプロファイル", "stop": "停止要求の判定（省略可）" },
//   戻り値: { "decision": "選んだ手と trace" },
//   副作用: { "なし": "入力とプロファイルを変更しない" },
//   エラー: { "std::invalid_argument": "候補が空、値が NaN・無限大、または move_id が重複する" },
//   補足: ["相手が最善を指す最悪ケースは robust で守り、搾取の利益は信頼度でだけ加える"]
// }
Decision TrapNezumi::decide(const DecisionInput& input, const OpponentProfile& profile, const StopFlag& stop) const {
    if (input.moves.empty()) {
        throw std::invalid_argument("候補手が空です");
    }
    require_text(input.context, "context");
    std::set<std::string> seen;
    for (const MoveCandidate& move : input.moves) {
        validate_move(move);
        if (!seen.insert(move.move_id).second) {
            throw std::invalid_argument("move_id が重複しています: " + move.move_id);
        }
    }

    const std::vector<MoveCandidate>& moves = input.moves;
    Decision decision;
    decision.opponent_id = profile.opponent_id();
    decision.model_version = model_version_;

    // 強制負けの手は搾取の候補から必ず除外する
    std::vector<std::size_t> pool;
    std::vector<std::size_t> forced;
    for (std::size_t index = 0; index < moves.size(); ++index) {
        (moves[index].forced_loss ? forced : pool).push_back(index);
    }
    if (pool.empty()) {
        // 全候補が強制負け。基準評価最大の手を返す
        const std::size_t best = pick_best(moves, forced);
        decision.move_id = moves[best].move_id;
        decision.baseline_move_id = decision.move_id;
        decision.reason = SelectReason::all_forced_loss;
        decision.utility_cp = moves[best].base_value_cp;
        decision.worst_cp = worst_reply_cp(moves[best]);
        decision.expected_cp = moves[best].base_value_cp;
        for (const std::size_t index : forced) {
            decision.excluded_moves.push_back(moves[index].move_id);
        }
        std::sort(decision.excluded_moves.begin(), decision.excluded_moves.end());
        return decision;
    }

    // robust 値が最善から許容損失以上悪い手を除外する
    double best_robust = robust_cp(moves[pick_best(moves, pool)]);
    std::vector<std::size_t> safe;
    for (const std::size_t index : pool) {
        if (robust_cp(moves[index]) >= best_robust - policy_.max_loss_cp) {
            safe.push_back(index);
        } else {
            decision.excluded_moves.push_back(moves[index].move_id);
        }
    }
    for (const std::size_t index : forced) {
        decision.excluded_moves.push_back(moves[index].move_id);
    }
    std::sort(decision.excluded_moves.begin(), decision.excluded_moves.end());
    decision.evaluated_moves = safe.size();

    // 基準手は、搾取を使わない場合に選ぶ手（robust 最大）
    const std::size_t baseline = pick_best(moves, safe);
    decision.baseline_move_id = moves[baseline].move_id;
    decision.move_id = decision.baseline_move_id;
    decision.utility_cp = robust_cp(moves[baseline]);
    decision.worst_cp = worst_reply_cp(moves[baseline]);
    decision.expected_cp = decision.utility_cp;

    if (stop && stop()) {
        decision.reason = SelectReason::cancelled;
        return decision;
    }

    const std::string key = make_context_key(input.context, input.think_ms, model_);
    decision.context_key = key;
    const ContextStats* stats = profile.find(key);
    decision.sample_count = stats ? stats->total : 0;
    decision.confidence = confidence(profile, key);
    if (decision.sample_count == 0) {
        decision.reason = SelectReason::unknown_opponent;
        return decision;
    }
    if (decision.confidence < policy_.min_confidence) {
        decision.reason = SelectReason::low_confidence;
        return decision;
    }

    // 安全な候補ごとに効用を求める: (1-c)*robust + c*min(E, robust + gain_cap)
    const double confidence_value = decision.confidence;
    std::size_t winner = baseline;
    double winner_utility = -std::numeric_limits<double>::infinity();
    double winner_expected = 0.0;
    double winner_gain = 0.0;
    double winner_worst = 0.0;
    for (const std::size_t index : safe) {
        if (stop && stop()) {
            decision.reason = SelectReason::cancelled;
            return decision;
        }
        const MoveCandidate& move = moves[index];
        const double robust = robust_cp(move);
        double expected = robust;
        const std::vector<double> probabilities = predict(move, profile, key);
        for (std::size_t reply = 0; reply < probabilities.size(); ++reply) {
            expected += probabilities[reply] * (move.replies[reply].value_cp - robust);
        }
        const double capped = std::min(expected, robust + policy_.gain_cap_cp);
        const double utility = (1.0 - confidence_value) * robust + confidence_value * capped;
        const bool better = utility > winner_utility + 1e-12;
        const bool tie = std::abs(utility - winner_utility) <= 1e-12 && move.move_id < moves[winner].move_id;
        if (better || tie) {
            winner = index;
            winner_utility = utility;
            winner_expected = capped;
            winner_gain = capped - robust;
            winner_worst = worst_reply_cp(move);
        }
    }

    decision.move_id = moves[winner].move_id;
    decision.exploit_used = decision.move_id != decision.baseline_move_id;
    decision.reason = decision.exploit_used ? SelectReason::exploit_selected : SelectReason::baseline_best;
    decision.utility_cp = winner_utility;
    decision.expected_cp = winner_expected;
    decision.worst_cp = winner_worst;
    decision.exploit_gain_cp = winner_gain;
    return decision;
}

// {
//   責務: "weakness: 文脈ごとの相手の弱点（ミス確率・ミスの大きさ・よく指す応手）を返す",
//   処理: ["文脈の統計を探す", "ミス確率と平均ミス幅を求める", "件数の多い応手を上位3件選ぶ（同数はキー昇順）", "信頼度を求める"],
//   引数: { "profile": "相手のプロファイル", "key": "文脈キー" },
//   戻り値: { "weakness": "弱点の表現。観測が無ければ確率と件数は 0" }
// }
OpponentWeakness TrapNezumi::weakness(const OpponentProfile& profile, const std::string& key) const {
    OpponentWeakness result;
    result.context_key = key;
    result.confidence = confidence(profile, key);
    const ContextStats* stats = profile.find(key);
    if (stats == nullptr || stats->total == 0) {
        return result;
    }
    result.sample_count = stats->total;
    result.mistake_probability = static_cast<double>(stats->mistakes) / static_cast<double>(stats->total);
    if (stats->mistakes > 0) {
        result.mistake_severity_cp = stats->mistake_gap_sum_cp / static_cast<double>(stats->mistakes);
    }
    std::vector<std::pair<std::uint64_t, std::string>> ranked;
    for (const auto& [reply_key, count] : stats->counts) {
        ranked.emplace_back(count, reply_key);
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.first != rhs.first ? lhs.first > rhs.first : lhs.second < rhs.second;
    });
    for (std::size_t index = 0; index < ranked.size() && index < 3; ++index) {
        result.likely_responses.push_back(ranked[index].second);
    }
    return result;
}

// {
//   責務: "config_hash: モデル・方針・特徴の設定から 16 進の FNV-1a ハッシュを作る（manifest への記録用）",
//   処理: ["設定値を固定順・固定書式の文字列にする", "use_timing を 0 か 1 で含める", "FNV-1a 64bit を計算して 16 桁の 16 進にする"],
//   戻り値: { "hash": "16文字の小文字 16 進文字列" }
// }
std::string TrapNezumi::config_hash() const {
    std::ostringstream canonical;
    canonical << "model_version=" << model_version_ << ';' << "temperature_cp=" << format_double(model_.temperature_cp)
              << ';' << "prior_strength=" << format_double(model_.prior_strength) << ';'
              << "confidence_scale=" << format_double(model_.confidence_scale) << ';'
              << "mistake_gap_cp=" << format_double(model_.mistake_gap_cp) << ';'
              << "calibration_ece_limit=" << format_double(model_.calibration_ece_limit) << ';'
              << "calibration_no_data=" << format_double(model_.calibration_no_data) << ';'
              << "timing_slow_ms=" << format_double(model_.timing_slow_ms) << ';'
              << "use_timing=" << (model_.use_timing ? 1 : 0) << ';'
              << "max_loss_cp=" << format_double(policy_.max_loss_cp) << ';'
              << "gain_cap_cp=" << format_double(policy_.gain_cap_cp) << ';'
              << "min_confidence=" << format_double(policy_.min_confidence);
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(fnv1a64(canonical.str())));
    return buffer;
}

// {
//   責務: "adapt_risk: 局面の形勢と持ち時間から、搾取の方針を一時的に調整する（設定は変えず、新しい値を返す）",
//   処理: [
//     "値の有限性と残り割合の範囲を検査する",
//     "形勢が +300cp 以上なら許容損失と利益上限を半分にする（堅さを優先）",
//     "形勢が -300cp 以下なら許容損失と利益上限を1.5倍にする（逆転を優先）",
//     "持ち時間の残り割合が 0.1 未満なら利益上限を 0 にして搾取を止める（計算量の抑制）"
//   ],
//   引数: { "base": "基準の方針", "score_cp": "自分側から見た形勢（cp）", "remaining_ratio": "自分の持ち時間の残り割合（0以上1以下）" },
//   戻り値: { "policy": "調整後の方針" },
//   エラー: { "std::invalid_argument": "値が NaN・無限大、または残り割合が範囲外" }
// }
PolicyConfig adapt_risk(const PolicyConfig& base, const double score_cp, const double remaining_ratio) {
    validate_policy(base);
    require_finite(score_cp, "score_cp");
    require_finite(remaining_ratio, "remaining_ratio");
    if (remaining_ratio < 0.0 || remaining_ratio > 1.0) {
        throw std::invalid_argument("remaining_ratio は0以上1以下である必要があります");
    }
    PolicyConfig adjusted = base;
    if (score_cp >= 300.0) {
        adjusted.max_loss_cp *= 0.5;
        adjusted.gain_cap_cp *= 0.5;
    } else if (score_cp <= -300.0) {
        adjusted.max_loss_cp *= 1.5;
        adjusted.gain_cap_cp *= 1.5;
    }
    if (remaining_ratio < 0.1) {
        adjusted.gain_cap_cp = 0.0;
    }
    return adjusted;
}

// {
//   責務: "accept_expert_budget: telemetry が予算の採用条件を満たすかを判定する",
//   処理: ["信頼度が min_confidence 以上か確かめる", "搾取の利益が min_exploit_gain_cp 以上か確かめる", "追加遅延が max_extra_latency_ms 以下か確かめる"],
//   引数: { "telemetry": "トラップネズミの telemetry", "budget": "上位 Meta-AI の予算" },
//   戻り値: { "accepted": "3条件すべて満たせば true" }
// }
bool accept_expert_budget(const ExpertTelemetry& telemetry, const ExpertBudget& budget) {
    return telemetry.confidence >= budget.min_confidence && telemetry.exploit_gain_cp >= budget.min_exploit_gain_cp &&
           telemetry.extra_latency_ms <= budget.max_extra_latency_ms;
}

// {
//   責務: "summarize: 対局記録を系統別・全体別に集計し、held-out の分離を検査する",
//   処理: [
//     "得点の範囲を検査する",
//     "系統ごとに ON/OFF の件数・平均・分散を集計する",
//     "差の95%区間を正規近似で求める",
//     "全体の gain、最悪の回帰、搾取の失敗率を求める",
//     "held-out の ID が training_ids に含まれないか検査する"
//   ],
//   引数: { "records": "対局記録", "training_ids": "学習側に使った相手 ID の集合" },
//   戻り値: { "summary": "集計結果" },
//   エラー: { "std::invalid_argument": "得点が 0 以上 1 以下の範囲外" }
// }
EvaluationSummary summarize(const std::vector<MatchRecord>& records, const std::set<std::string>& training_ids) {
    struct Accumulator {
        std::uint64_t n = 0;
        double sum = 0.0;
        double sum_sq = 0.0;
    };
    struct Pair {
        Accumulator on;
        Accumulator off;
    };
    std::map<std::string, Pair> by_family;
    Pair all;
    EvaluationSummary summary;
    std::uint64_t exploit_games = 0;
    std::uint64_t trap_failures = 0;

    for (const MatchRecord& record : records) {
        require_finite(record.score, "score");
        if (record.score < 0.0 || record.score > 1.0) {
            throw std::invalid_argument("score は0以上1以下である必要があります");
        }
        Pair& pair = by_family[record.opponent_family];
        Accumulator& side = record.model_on ? pair.on : pair.off;
        Accumulator& total_side = record.model_on ? all.on : all.off;
        for (Accumulator* acc : {&side, &total_side}) {
            acc->n += 1;
            acc->sum += record.score;
            acc->sum_sq += record.score * record.score;
        }
        if (record.heldout && training_ids.count(record.opponent_id) != 0) {
            summary.heldout_split_ok = false;
        }
        if (record.exploit_used) {
            exploit_games += 1;
            if (record.trap_failed) {
                trap_failures += 1;
            }
        }
    }

    // 平均と分散（標本分散）から、ON/OFF の差と95%区間を求める
    const auto mean = [](const Accumulator& acc) { return acc.n == 0 ? 0.0 : acc.sum / static_cast<double>(acc.n); };
    const auto variance = [](const Accumulator& acc) {
        if (acc.n < 2) {
            return 0.0;
        }
        const double n = static_cast<double>(acc.n);
        return std::max(0.0, (acc.sum_sq - acc.sum * acc.sum / n) / (n - 1.0));
    };
    bool first_comparable = true;
    for (const auto& [family, pair] : by_family) {
        FamilySummary row;
        row.opponent_family = family;
        row.games_on = pair.on.n;
        row.games_off = pair.off.n;
        row.comparable = pair.on.n > 0 && pair.off.n > 0;
        if (row.comparable) {
            row.win_on = mean(pair.on);
            row.win_off = mean(pair.off);
            row.gain = row.win_on - row.win_off;
            const double se = std::sqrt(variance(pair.on) / static_cast<double>(pair.on.n) +
                                        variance(pair.off) / static_cast<double>(pair.off.n));
            row.ci_low = row.gain - 1.96 * se;
            row.ci_high = row.gain + 1.96 * se;
            if (first_comparable || row.gain < summary.worst_regression) {
                summary.worst_regression = row.gain;
            }
            first_comparable = false;
        }
        summary.families.push_back(row);
    }
    if (all.on.n > 0 && all.off.n > 0) {
        summary.overall_gain = mean(all.on) - mean(all.off);
    }
    if (exploit_games > 0) {
        summary.trap_failure_rate = static_cast<double>(trap_failures) / static_cast<double>(exploit_games);
    }
    return summary;
}

} // namespace kadoka::trap
