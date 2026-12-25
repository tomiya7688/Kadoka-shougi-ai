#include "kadoka/yuna/yuna.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// 実数の比較と対数の下限に使う微小値（#316 仮の値・数値安定化用）。
constexpr double kEpsilon = 1e-12;
// 2^53 で割って [0,1) の一様値を作るための係数。
constexpr double kInv53 = 1.0 / 9007199254740992.0;

// {
//   責務: [splitmix64: 種から決定論的な64ビット値を作る],
//   処理: [1: splitmix64の混合を行う],
//   引数: [x: 入力値],
//   戻り値: [混合後の64ビット値]
// }
std::uint64_t splitmix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

// {
//   責務: [hash_uniform: 種・番号・系列から決定論的な[-1,1)の値を作る（教師の誤差に使う）],
//   処理: [1: 種と番号と系列を混ぜて64ビットにする 2: 上位53ビットを[-1,1)へ写す],
//   引数: [seed: 局面の種] [index: 合法手の番号] [salt: 誤差の系列],
//   戻り値: [[-1,1)の値]
// }
double hash_uniform(std::uint64_t seed, std::uint64_t index, std::uint64_t salt) {
    const std::uint64_t h = splitmix64(seed ^ splitmix64(index * 0x100000001B3ULL + salt));
    return 2.0 * (static_cast<double>(h >> 11) * kInv53) - 1.0;
}

// {
//   責務: [next_unit: 乱数器から[-1,1)の値を作る（処理系に依らず規格どおりの出力だけを使う）],
//   処理: [1: mt19937_64の出力の上位53ビットを使う],
//   引数: [rng: 乱数器],
//   戻り値: [[-1,1)の値]
// }
double next_unit(std::mt19937_64& rng) {
    return 2.0 * (static_cast<double>(rng() >> 11) * kInv53) - 1.0;
}

// {
//   責務: [require_finite: 数値列が全て有限であることを確認する],
//   処理: [1: 各値のfiniteを検査する],
//   引数: [values: 検査対象] [name: エラーへ含める名前],
//   戻り値: [],
//   エラー: [非有限値があればstd::invalid_argument]
// }
void require_finite(const std::vector<double>& values, const std::string& name) {
    for (const double v : values)
        if (!std::isfinite(v))
            throw std::invalid_argument(name + " must be finite");
}

// {
//   責務: [softmax: 対数スコアを確率分布へ変換する（最大値を引いて数値を安定させる）],
//   処理: [1: 空でないか検査する 2: 最大値を引いて指数を取り合計で割る],
//   引数: [logits: 対数スコア],
//   戻り値: [合計1の確率分布],
//   エラー: [空または非有限値はstd::invalid_argument]
// }
std::vector<double> softmax(const std::vector<double>& logits) {
    if (logits.empty())
        throw std::invalid_argument("softmax requires at least one candidate");
    require_finite(logits, "logits");
    const double top = *std::max_element(logits.begin(), logits.end());
    std::vector<double> out(logits.size());
    double sum = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        out[i] = std::exp(logits[i] - top);
        sum += out[i];
    }
    for (double& v : out)
        v /= sum;
    return out;
}

// {
//   責務: [kl_divergence: 目標分布から予測分布へのKLを返す],
//   処理: [1: 目標が正の要素だけ t*(log t - log p) を足す],
//   引数: [target: 目標分布] [predicted: 予測分布],
//   戻り値: [KL（0以上）],
//   エラー: [長さ不一致はstd::invalid_argument]
// }
double kl_divergence(const std::vector<double>& target, const std::vector<double>& predicted) {
    if (target.size() != predicted.size())
        throw std::invalid_argument("kl_divergence size mismatch");
    double kl = 0.0;
    for (std::size_t i = 0; i < target.size(); ++i) {
        if (target[i] <= 0.0)
            continue;
        kl += target[i] * (std::log(target[i]) - std::log(std::max(predicted[i], kEpsilon)));
    }
    return std::max(kl, 0.0);
}

// {
//   責務: [normalized_entropy: 分布のエントロピーを候補数の対数で0から1に正規化する],
//   処理: [1: 候補が1つ以下なら0 2: それ以外は正の要素のエントロピーを log(K) で割る],
//   引数: [p: 確率分布],
//   戻り値: [0から1の正規化エントロピー]
// }
double normalized_entropy(const std::vector<double>& p) {
    if (p.size() <= 1)
        return 0.0;
    double h = 0.0;
    for (const double v : p)
        if (v > 0.0)
            h -= v * std::log(v);
    return std::clamp(h / std::log(static_cast<double>(p.size())), 0.0, 1.0);
}

// {
//   責務: [argmax: 最大要素の番号を返す（同点は先頭）],
//   処理: [1: 先頭から最大値を探す],
//   引数: [values: 対象の列],
//   戻り値: [最大要素の番号],
//   エラー: [空はstd::invalid_argument]
// }
std::size_t argmax(const std::vector<double>& values) {
    if (values.empty())
        throw std::invalid_argument("argmax requires values");
    return static_cast<std::size_t>(std::max_element(values.begin(), values.end()) - values.begin());
}

// {
//   責務: [deploy_weight: 合成データで本番特徴量jに掛かる真の重みを返す],
//   処理: [1: 線形に減る固定値を返す],
//   引数: [j: 特徴量の番号],
//   戻り値: [重み]
// }
double deploy_weight(std::size_t j) {
    return 0.8 - 0.3 * static_cast<double>(j);
}

// {
//   責務: [hidden_weight: 合成データで隠し特徴量kに掛かる真の重みを返す],
//   処理: [1: 偶数番号は正、奇数番号は負の固定値を返す],
//   引数: [k: 隠し特徴量の番号],
//   戻り値: [重み]
// }
double hidden_weight(std::size_t k) {
    const double sign = (k % 2 == 0) ? 1.0 : -0.8;
    return sign * (1.0 - 0.1 * static_cast<double>(k));
}

// {
//   責務: [true_utility: 本番と隠しの特徴量から合法手の真の評価を作る（評価専用の正解）],
//   処理: [1: 本番特徴量の重み付き和を足す 2: 隠し特徴量の重み付き和を足す],
//   引数: [deploy: 本番特徴量] [hidden: 隠し特徴量],
//   戻り値: [真の評価]
// }
double true_utility(const std::vector<double>& deploy, const std::vector<double>& hidden) {
    double s = 0.0;
    for (std::size_t j = 0; j < deploy.size(); ++j)
        s += deploy_weight(j) * deploy[j];
    for (std::size_t k = 0; k < hidden.size(); ++k)
        s += hidden_weight(k) * hidden[k];
    return s;
}

// {
//   責務: [validate_sample: 局面の次元・候補数・有限性を検査する],
//   処理: [
//     1: 候補が1つ以上あり、各可視性の列が候補数と一致するか検査する,
//     2: 本番特徴量の次元が揃っているか検査する,
//     3: 全値が有限かを検査する
//   ],
//   引数: [sample: 検査対象],
//   戻り値: [],
//   エラー: [不正な局面はstd::invalid_argument]
// }
void validate_sample(const kadoka::yuna::TeacherSample& sample) {
    const std::size_t k = sample.deploy_candidates.size();
    if (k == 0)
        throw std::invalid_argument("sample must have at least one candidate");
    if (sample.privileged_candidates.size() != k || sample.post_game_candidates.size() != k ||
        sample.evaluation_truth.size() != k)
        throw std::invalid_argument("sample candidate counts differ between visibility groups");
    const std::size_t dim = sample.deploy_candidates[0].values.size();
    if (dim == 0 || sample.deploy_position.values.size() != dim)
        throw std::invalid_argument("deploy position dimension must match candidates");
    for (const auto& c : sample.deploy_candidates) {
        if (c.values.size() != dim)
            throw std::invalid_argument("deploy candidate dimensions differ");
        require_finite(c.values, "deploy candidate");
    }
    require_finite(sample.deploy_position.values, "deploy position");
    for (const auto& c : sample.privileged_candidates)
        require_finite(c.values, "privileged candidate");
    require_finite(sample.privileged_position.values, "privileged position");
    for (const auto& c : sample.post_game_candidates) {
        if (c.values.size() != 1)
            throw std::invalid_argument("post game candidate must hold one reanalysis value");
        require_finite(c.values, "post game candidate");
    }
    require_finite(sample.evaluation_truth, "evaluation truth");
}

// {
//   責務: [validate_teacher_config: 教師設定の範囲を検査する],
//   処理: [1: 温度を正、誤差と係数と強さを0以上の有限値に限る],
//   引数: [config: 検査対象],
//   戻り値: [],
//   エラー: [範囲外はstd::invalid_argument]
// }
void validate_teacher_config(const kadoka::yuna::TeacherConfig& config) {
    const double values[] = {config.deep_noise,          config.expert_noise,    config.shallow_noise,
                             config.disagreement_scale,  config.deep_strength,   config.expert_strength,
                             config.reanalysis_strength, config.shallow_strength};
    for (const double v : values)
        if (!std::isfinite(v) || v < 0.0)
            throw std::invalid_argument("teacher config values must be finite and nonnegative");
    if (!std::isfinite(config.temperature) || config.temperature <= 0.0)
        throw std::invalid_argument("teacher temperature must be positive");
}

// {
//   責務: [member_strength: 教師の合議重みを返す],
//   処理: [1: 教師の識別子から設定の強さを選ぶ 2: 未知の識別子を拒否する],
//   引数: [member: 教師の識別子] [config: 教師設定],
//   戻り値: [合議重み],
//   エラー: [未知の教師名はstd::invalid_argument]
// }
double member_strength(std::string_view member, const kadoka::yuna::TeacherConfig& config) {
    if (member == "deep_search")
        return config.deep_strength;
    if (member == "expert_committee")
        return config.expert_strength;
    if (member == "post_game_reanalysis")
        return config.reanalysis_strength;
    if (member == "shallow_deploy")
        return config.shallow_strength;
    throw std::invalid_argument("unknown teacher member: " + std::string(member));
}

// {
//   責務: [randomize_privileged: 学習時だけの値・対局後の値・評価専用の値を乱数で置き換えた局面を作る],
//   処理: [1: 本番特徴量はそのままにする 2: 隠し・対局後・評価専用の値を乱数で置き換える],
//   引数: [sample: 元の局面] [rng: 乱数器],
//   戻り値: [隠し情報だけ変えた局面]
// }
kadoka::yuna::TeacherSample randomize_privileged(const kadoka::yuna::TeacherSample& sample, std::mt19937_64& rng) {
    kadoka::yuna::TeacherSample out = sample;
    for (double& v : out.privileged_position.values)
        v = next_unit(rng);
    for (auto& c : out.privileged_candidates)
        for (double& v : c.values)
            v = next_unit(rng);
    for (auto& c : out.post_game_candidates)
        for (double& v : c.values)
            v = next_unit(rng);
    for (double& v : out.evaluation_truth)
        v = next_unit(rng);
    out.noise_seed = rng();
    return out;
}

// {
//   責務: [same_output: 2つの出力が完全一致するかを返す],
//   処理: [1: 方策・価値・不確かさ・採用判定を比べる],
//   引数: [a: 比較元] [b: 比較先],
//   戻り値: [完全一致ならtrue]
// }
bool same_output(const kadoka::yuna::StudentOutput& a, const kadoka::yuna::StudentOutput& b) {
    return a.policy == b.policy && a.value == b.value && a.uncertainty == b.uncertainty &&
           a.needs_stronger_expert == b.needs_stronger_expert;
}

} // namespace

namespace kadoka::yuna {

// {
//   責務: [visibility_name: 可視性の識別名を返す],
//   処理: [1: 列挙値ごとに英字の名前を返す],
//   引数: [visibility: 対象の可視性],
//   戻り値: [英字の識別名]
// }
std::string visibility_name(Visibility visibility) {
    switch (visibility) {
    case Visibility::DeployVisible:
        return "DEPLOY_VISIBLE";
    case Visibility::TrainPrivileged:
        return "TRAIN_PRIVILEGED";
    case Visibility::PostGameOnly:
        return "POST_GAME_ONLY";
    case Visibility::TeacherInternal:
        return "TEACHER_INTERNAL";
    case Visibility::TargetOnly:
        return "TARGET_ONLY";
    }
    throw std::invalid_argument("unknown visibility");
}

// {
//   責務: [visibility_violations: 本番特徴量の名前に、特権情報を示す禁止接頭辞があるかを返す],
//   処理: [1: DeployVisibleの名前だけを調べる 2: 禁止接頭辞で始まる名前を集める],
//   引数: [specs: 検査対象の特徴量仕様],
//   戻り値: [禁止接頭辞を持つ本番特徴量名（空なら問題なし）]
// }
std::vector<std::string> visibility_violations(const std::vector<FeatureSpec>& specs) {
    // 未来結果・隠し情報・教師内部・対局後・出典メタデータを示す接頭辞（#316 仮の一覧）。
    static const std::vector<std::string> kForbidden = {"future_",   "hidden_", "teacher_",    "post_game_",
                                                        "opponent_", "source_", "privileged_", "outcome_"};
    std::vector<std::string> bad;
    for (const auto& spec : specs) {
        if (spec.visibility != Visibility::DeployVisible)
            continue;
        for (const auto& prefix : kForbidden) {
            if (spec.name.rfind(prefix, 0) == 0) {
                bad.push_back(spec.name);
                break;
            }
        }
    }
    return bad;
}

// {
//   責務: [make_deploy_signature: 本番特徴量だけで構成した入力仕様を作る],
//   処理: [1: 次元分の本番特徴量を宣言する 2: 禁止名の検査を通す],
//   引数: [deploy_dim: 本番特徴量の次元（局面と候補で同じ次元とする）],
//   戻り値: [入力仕様],
//   エラー: [次元0または禁止名がある場合はstd::invalid_argument]
// }
ModelSignature make_deploy_signature(std::size_t deploy_dim) {
    if (deploy_dim == 0)
        throw std::invalid_argument("deploy dimension must be positive");
    ModelSignature sig;
    sig.schema_version = "deploy_visible_v1";
    for (std::size_t j = 0; j < deploy_dim; ++j)
        sig.inputs.push_back(FeatureSpec{"deploy_" + std::to_string(j), Visibility::DeployVisible});
    if (!visibility_violations(sig.inputs).empty())
        throw std::invalid_argument("deploy signature contains forbidden names");
    return sig;
}

// {
//   責務: [make_student_input: 教師用の局面からStudentが受け取れる入力だけを取り出す],
//   処理: [1: 本番観測の局面と合法手だけをコピーする 2: 隠し情報・対局後情報には触れない],
//   引数: [sample: 元の学習データ],
//   戻り値: [本番入力だけを持つStudentInput]
// }
StudentInput make_student_input(const TeacherSample& sample) {
    return StudentInput{sample.deploy_position, sample.deploy_candidates};
}

// {
//   責務: [StudentModel::predict: 本番入力から方策・価値・不確かさを計算する],
//   処理: [
//     1: 入力の次元と有限性を検証する,
//     2: 合法手ごとの線形スコアをsoftmaxで確率にする,
//     3: 局面の線形値をtanhで-1から1にする,
//     4: 正規化エントロピーから不確かさと信頼度を求める
//   ],
//   引数: [input: 本番入力だけを持つStudentInput],
//   戻り値: [StudentOutput: 方策・価値・根拠],
//   エラー: [次元不一致・空の合法手・非有限値はstd::invalid_argument]
// }
StudentOutput StudentModel::predict(const StudentInput& input) const {
    if (input.candidates.empty())
        throw std::invalid_argument("input must have at least one candidate");
    if (input.position.values.size() != value_weights.size())
        throw std::invalid_argument("position dimension does not match the model");
    require_finite(input.position.values, "position");
    std::vector<double> logits;
    logits.reserve(input.candidates.size());
    for (const auto& c : input.candidates) {
        if (c.values.size() != policy_weights.size())
            throw std::invalid_argument("candidate dimension does not match the model");
        require_finite(c.values, "candidate");
        double z = 0.0;
        for (std::size_t j = 0; j < c.values.size(); ++j)
            z += policy_weights[j] * c.values[j];
        logits.push_back(z);
    }
    StudentOutput out;
    out.policy = softmax(logits);
    double a = 0.0;
    for (std::size_t j = 0; j < input.position.values.size(); ++j)
        a += value_weights[j] * input.position.values[j];
    out.value = std::tanh(a);
    out.uncertainty = normalized_entropy(out.policy);
    out.confidence = 1.0 - out.uncertainty;
    out.needs_stronger_expert = out.uncertainty > uncertainty_threshold;
    out.provenance = provenance;
    out.teacher_gap_estimate = teacher_gap_estimate;
    return out;
}

// {
//   責務: [generate_synthetic_samples: 本番で見える部分と隠し部分を持つ合成局面を決定論的に作る],
//   処理: [
//     1: 乱数種から候補ごとの本番特徴量と隠し特徴量を作る,
//     2: 真の評価（本番と隠しの線形和）を評価専用に保存する,
//     3: 対局後の再解析値を真の評価に誤差を足して作る
//   ],
//   引数: [config: 合成局面の形] [seed: 乱数種] [count: 局面数],
//   戻り値: [TeacherSampleの列],
//   エラー: [次元や候補数が0、または誤差が負の場合はstd::invalid_argument]
// }
std::vector<TeacherSample> generate_synthetic_samples(const SyntheticConfig& config, std::uint64_t seed,
                                                      std::size_t count) {
    if (config.deploy_dim == 0 || config.hidden_dim == 0 || config.candidate_count == 0)
        throw std::invalid_argument("synthetic dimensions and candidate count must be positive");
    if (!std::isfinite(config.reanalysis_noise) || config.reanalysis_noise < 0.0)
        throw std::invalid_argument("reanalysis noise must be finite and nonnegative");

    std::mt19937_64 rng(seed);
    std::vector<TeacherSample> samples;
    samples.reserve(count);
    for (std::size_t s = 0; s < count; ++s) {
        TeacherSample sample;
        sample.noise_seed = rng();
        std::vector<double> deploy_mean(config.deploy_dim, 0.0);
        std::vector<double> hidden_mean(config.hidden_dim, 0.0);
        for (std::size_t i = 0; i < config.candidate_count; ++i) {
            std::vector<double> d(config.deploy_dim);
            std::vector<double> h(config.hidden_dim);
            for (double& v : d)
                v = next_unit(rng);
            for (double& v : h)
                v = next_unit(rng);
            const double truth = true_utility(d, h);
            sample.evaluation_truth.push_back(truth);
            sample.post_game_candidates.push_back(
                PostGameFeatures{{truth + config.reanalysis_noise * hash_uniform(sample.noise_seed, i, 5)}});
            for (std::size_t j = 0; j < d.size(); ++j)
                deploy_mean[j] += d[j] / static_cast<double>(config.candidate_count);
            for (std::size_t k = 0; k < h.size(); ++k)
                hidden_mean[k] += h[k] / static_cast<double>(config.candidate_count);
            sample.deploy_candidates.push_back(DeployFeatures{d});
            sample.privileged_candidates.push_back(PrivilegedFeatures{h});
        }
        sample.deploy_position = DeployFeatures{deploy_mean};
        sample.privileged_position = PrivilegedFeatures{hidden_mean};
        samples.push_back(std::move(sample));
    }
    return samples;
}

// {
//   責務: [member_scores: 指定した教師の合法手ごとの評価を返す],
//   処理: [
//     1: deep_search は隠し情報を使う真の評価に誤差を足す,
//     2: expert_committee は隠し情報を使う別の誤差付き評価を返す,
//     3: post_game_reanalysis は対局後の再解析値を返す,
//     4: shallow_deploy は本番入力だけを使う弱い評価を返す
//   ],
//   引数: [sample: 局面] [member: 教師の識別子] [config: 誤差の設定],
//   戻り値: [合法手ごとの評価],
//   エラー: [未知の教師名はstd::invalid_argument]
// }
std::vector<double> member_scores(const TeacherSample& sample, std::string_view member, const TeacherConfig& config) {
    validate_sample(sample);
    validate_teacher_config(config);
    const std::size_t k = sample.deploy_candidates.size();
    std::vector<double> out(k);
    for (std::size_t i = 0; i < k; ++i) {
        const auto& d = sample.deploy_candidates[i].values;
        const auto& h = sample.privileged_candidates[i].values;
        if (member == "deep_search") {
            out[i] = true_utility(d, h) + config.deep_noise * hash_uniform(sample.noise_seed, i, 1);
        } else if (member == "expert_committee") {
            out[i] = true_utility(d, h) + config.expert_noise * hash_uniform(sample.noise_seed, i, 2);
        } else if (member == "post_game_reanalysis") {
            out[i] = sample.post_game_candidates[i].values[0];
        } else if (member == "shallow_deploy") {
            double s = 0.0;
            for (std::size_t j = 0; j < d.size(); ++j)
                s += deploy_weight(j) * d[j];
            out[i] = s + config.shallow_noise * hash_uniform(sample.noise_seed, i, 4);
        } else {
            throw std::invalid_argument("unknown teacher member: " + std::string(member));
        }
    }
    return out;
}

// {
//   責務: [build_teacher_target: 指定された教師の合議から蒸留目標を作る],
//   処理: [
//     1: 各教師の評価を強さの重みで平均する,
//     2: 教師間の不一致を重み付き分散から求める,
//     3: 平均評価をsoftmaxで方策分布にし、期待値を価値にする,
//     4: 不一致が大きいほど信頼度重みを下げる
//   ],
//   引数: [sample: 局面] [members: 使う教師の識別子（空不可）] [config: 教師の設定],
//   戻り値: [蒸留目標],
//   エラー: [入力不正や未知の教師名はstd::invalid_argument]
// }
TeacherTarget build_teacher_target(const TeacherSample& sample, const std::vector<std::string>& members,
                                   const TeacherConfig& config) {
    validate_sample(sample);
    validate_teacher_config(config);
    if (members.empty())
        throw std::invalid_argument("at least one teacher member is required");

    const std::size_t k = sample.deploy_candidates.size();
    std::vector<std::vector<double>> per_member;
    std::vector<double> weights;
    double wsum = 0.0;
    for (const auto& m : members) {
        per_member.push_back(member_scores(sample, m, config));
        weights.push_back(member_strength(m, config));
        wsum += weights.back();
    }
    if (wsum <= 0.0)
        throw std::invalid_argument("teacher strengths must sum to a positive value");

    // 合議の評価（強さの重み付き平均）。
    std::vector<double> combined(k, 0.0);
    for (std::size_t m = 0; m < per_member.size(); ++m)
        for (std::size_t i = 0; i < k; ++i)
            combined[i] += weights[m] * per_member[m][i] / wsum;

    // 教師間の不一致（重み付き、候補ごとの二乗誤差の平均の平方根）。
    double var = 0.0;
    for (std::size_t m = 0; m < per_member.size(); ++m) {
        double sq = 0.0;
        for (std::size_t i = 0; i < k; ++i) {
            const double diff = per_member[m][i] - combined[i];
            sq += diff * diff;
        }
        var += weights[m] * (sq / static_cast<double>(k)) / wsum;
    }

    TeacherTarget target;
    std::vector<double> scaled(k);
    for (std::size_t i = 0; i < k; ++i)
        scaled[i] = combined[i] / config.temperature;
    target.soft_policy = softmax(scaled);
    double expected = 0.0;
    for (std::size_t i = 0; i < k; ++i)
        expected += target.soft_policy[i] * combined[i];
    target.value = std::tanh(expected);
    target.disagreement = std::sqrt(std::max(var, 0.0));
    target.weight = 1.0 / (1.0 + config.disagreement_scale * target.disagreement);
    target.provenance = members;
    return target;
}

// {
//   責務: [build_deploy_dataset: 教師付きの局面から本番入力だけのデータを書き出す唯一の経路],
//   処理: [1: 各局面をmake_student_inputで本番入力に変換する 2: 指定教師の目標を作る],
//   引数: [samples: 教師用データ] [members: 使う教師] [config: 教師の設定],
//   戻り値: [Studentの学習データ],
//   エラー: [入力不正はstd::invalid_argument]
// }
std::vector<DistillSample> build_deploy_dataset(const std::vector<TeacherSample>& samples,
                                                const std::vector<std::string>& members, const TeacherConfig& config) {
    if (samples.empty())
        throw std::invalid_argument("dataset requires at least one sample");
    std::vector<DistillSample> out;
    out.reserve(samples.size());
    for (const auto& s : samples)
        out.push_back(DistillSample{make_student_input(s), build_teacher_target(s, members, config)});
    return out;
}

// {
//   責務: [validate_student_config: Studentの数値設定が有効かを確認する],
//   処理: [1: 学習率・重み・閾値の範囲を検査する],
//   引数: [config: 検査対象],
//   戻り値: [],
//   エラー: [範囲外はstd::invalid_argument]
// }
void validate_student_config(const StudentConfig& config) {
    if (!std::isfinite(config.learning_rate) || config.learning_rate <= 0.0)
        throw std::invalid_argument("learning_rate must be positive");
    if (!std::isfinite(config.value_weight) || config.value_weight < 0.0)
        throw std::invalid_argument("value_weight must be finite and nonnegative");
    if (!std::isfinite(config.uncertainty_threshold) || config.uncertainty_threshold < 0.0 ||
        config.uncertainty_threshold > 1.0)
        throw std::invalid_argument("uncertainty_threshold must be within [0, 1]");
}

// {
//   責務: [train_student: 本番入力と教師目標からStudentを蒸留する],
//   処理: [
//     1: 学習データと設定を検査し、入力仕様を作る,
//     2: 合法手ごとにsoftmax方策のKL勾配で重みを更新する,
//     3: 局面の価値を教師の価値へ回帰する,
//     4: 学習後の平均KLを教師との差の見積もりとして保存する
//   ],
//   引数: [data: 本番入力と目標の列] [config: 学習設定] [provenance: 教師の識別子],
//   戻り値: [学習済みStudentModel],
//   エラー: [空のデータ・次元不一致・不正設定はstd::invalid_argument]
// }
StudentModel train_student(const std::vector<DistillSample>& data, const StudentConfig& config,
                           const std::vector<std::string>& provenance) {
    validate_student_config(config);
    if (data.empty())
        throw std::invalid_argument("training requires at least one sample");
    const std::size_t dim = data[0].input.candidates.at(0).values.size();
    if (dim == 0 || data[0].input.position.values.size() != dim)
        throw std::invalid_argument("position dimension must equal candidate dimension");
    for (const auto& s : data) {
        const std::size_t k = s.input.candidates.size();
        if (k == 0 || s.target.soft_policy.size() != k)
            throw std::invalid_argument("target size must match candidate count");
        if (s.input.position.values.size() != dim)
            throw std::invalid_argument("training dimensions differ");
        for (const auto& c : s.input.candidates)
            if (c.values.size() != dim)
                throw std::invalid_argument("training dimensions differ");
        if (!std::isfinite(s.target.weight) || s.target.weight <= 0.0 || s.target.weight > 1.0)
            throw std::invalid_argument("target weight must be within (0, 1]");
        if (!std::isfinite(s.target.value))
            throw std::invalid_argument("target value must be finite");
        require_finite(s.target.soft_policy, "target policy");
    }

    StudentModel model;
    model.signature = make_deploy_signature(dim);
    model.policy_weights.assign(dim, 0.0);
    model.value_weights.assign(dim, 0.0);
    model.provenance = provenance;
    model.uncertainty_threshold = config.uncertainty_threshold;

    for (std::size_t epoch = 0; epoch < config.epochs; ++epoch) {
        for (const auto& s : data) {
            const std::size_t k = s.input.candidates.size();
            std::vector<double> logits(k, 0.0);
            for (std::size_t i = 0; i < k; ++i)
                for (std::size_t j = 0; j < dim; ++j)
                    logits[i] += model.policy_weights[j] * s.input.candidates[i].values[j];
            const std::vector<double> p = softmax(logits);

            // 方策: softmaxとKLの勾配 (p - t) * 本番特徴量 を信頼度で重み付けして更新する。
            std::vector<double> grad(dim, 0.0);
            for (std::size_t i = 0; i < k; ++i) {
                const double g = s.target.weight * (p[i] - s.target.soft_policy[i]);
                for (std::size_t j = 0; j < dim; ++j)
                    grad[j] += g * s.input.candidates[i].values[j];
            }

            // 価値: tanh(u・x) を教師の価値へ平均二乗誤差で回帰する。
            double a = 0.0;
            for (std::size_t j = 0; j < dim; ++j)
                a += model.value_weights[j] * s.input.position.values[j];
            const double v = std::tanh(a);
            const double value_grad = s.target.weight * config.value_weight * (v - s.target.value) * (1.0 - v * v);

            for (std::size_t j = 0; j < dim; ++j) {
                model.policy_weights[j] -= config.learning_rate * grad[j];
                model.value_weights[j] -= config.learning_rate * value_grad * s.input.position.values[j];
            }
        }
    }

    double gap = 0.0;
    for (const auto& s : data) {
        const StudentOutput out = model.predict(s.input);
        gap += kl_divergence(s.target.soft_policy, out.policy);
    }
    model.teacher_gap_estimate = gap / static_cast<double>(data.size());
    return model;
}

// {
//   責務: [audit_leakage: 隠し情報・対局後情報を乱数化しても出力が変わらないかを検査する],
//   処理: [
//     1: 元の局面で出力を得る,
//     2: 隠し・対局後・評価専用の値を乱数化した局面で出力を得て比べる,
//     3: 逆順に呼んでも同じ出力になるか（キャッシュ汚染）を比べる
//   ],
//   引数: [predictor: 検査対象] [samples: 局面の列] [seed: 乱数化の種],
//   戻り値: [LeakageReport],
//   エラー: [なし（不一致は報告に入る）]
// }
LeakageReport audit_leakage(const Predictor& predictor, const std::vector<TeacherSample>& samples, std::uint64_t seed) {
    LeakageReport report;
    std::vector<StudentOutput> base;
    base.reserve(samples.size());
    for (const auto& s : samples)
        base.push_back(predictor(s));

    auto record_failure = [&report](std::size_t index) {
        ++report.failed;
        if (!report.first_failed_index)
            report.first_failed_index = index;
    };

    // 隠し情報を乱数化すると出力が変わるなら、Studentの経路へ漏洩している。
    for (std::size_t i = 0; i < samples.size(); ++i) {
        std::mt19937_64 rng(seed ^ splitmix64(static_cast<std::uint64_t>(i)));
        const TeacherSample perturbed = randomize_privileged(samples[i], rng);
        if (!same_output(base[i], predictor(perturbed)))
            record_failure(i);
    }

    // 逆順に呼んでも同じ出力でなければ、呼び出し順に依存するキャッシュ汚染がある。
    for (std::size_t n = samples.size(); n > 0; --n) {
        const std::size_t i = n - 1;
        if (!same_output(base[i], predictor(samples[i])))
            record_failure(i);
    }
    report.checked = samples.size();
    return report;
}

// {
//   責務: [evaluate_truth_kl: 学習済みStudentの方策と評価専用の真の分布とのKLを返す],
//   処理: [1: 真の評価をsoftmaxにする 2: 各局面のKLの平均を取る],
//   引数: [model: 評価対象] [samples: 評価局面] [temperature: 分布の温度],
//   戻り値: [平均KL（0以上）],
//   エラー: [不正入力はstd::invalid_argument]
// }
double evaluate_truth_kl(const StudentModel& model, const std::vector<TeacherSample>& samples, double temperature) {
    if (samples.empty())
        throw std::invalid_argument("evaluation requires at least one sample");
    if (!std::isfinite(temperature) || temperature <= 0.0)
        throw std::invalid_argument("temperature must be positive");
    double total = 0.0;
    for (const auto& s : samples) {
        validate_sample(s);
        std::vector<double> scaled(s.evaluation_truth.size());
        for (std::size_t i = 0; i < scaled.size(); ++i)
            scaled[i] = s.evaluation_truth[i] / temperature;
        const std::vector<double> truth = softmax(scaled);
        total += kl_divergence(truth, model.predict(make_student_input(s)).policy);
    }
    return total / static_cast<double>(samples.size());
}

// {
//   責務: [run_ablation: 教師構成ごとにStudentを同じ設定で学習し、未学習局面で比べる],
//   処理: [
//     1: deep_only、committee_only、post_game_only、combined、本番のみ比較対象の教師で学習する,
//     2: 未学習局面で真の分布とのKLと最善手一致率を測る,
//     3: combinedのKLが本番のみ比較対象より小さいかを判定する
//   ],
//   引数: [train: 学習局面] [test: 未学習局面] [teacher: 教師設定] [student: 学習設定],
//   戻り値: [AblationReport],
//   エラー: [入力不正はstd::invalid_argument]
// }
AblationReport run_ablation(const std::vector<TeacherSample>& train, const std::vector<TeacherSample>& test,
                            const TeacherConfig& teacher, const StudentConfig& student) {
    if (train.empty() || test.empty())
        throw std::invalid_argument("ablation requires training and test samples");
    validate_teacher_config(teacher);
    validate_student_config(student);

    const std::vector<AblationRow> plan = {
        {"deep_only", {"deep_search"}, false, 0.0, 0.0},
        {"committee_only", {"deep_search", "expert_committee"}, false, 0.0, 0.0},
        {"post_game_only", {"post_game_reanalysis"}, false, 0.0, 0.0},
        {"combined", {"deep_search", "expert_committee", "post_game_reanalysis"}, false, 0.0, 0.0},
        {"shallow_deploy_baseline", {"shallow_deploy"}, true, 0.0, 0.0},
    };

    AblationReport report;
    for (AblationRow row : plan) {
        const auto dataset = build_deploy_dataset(train, row.members, teacher);
        const StudentModel model = train_student(dataset, student, row.members);
        row.heldout_kl = evaluate_truth_kl(model, test, teacher.temperature);
        std::size_t hits = 0;
        for (const auto& s : test) {
            const std::vector<double> policy = model.predict(make_student_input(s)).policy;
            if (argmax(policy) == argmax(s.evaluation_truth))
                ++hits;
        }
        row.heldout_top1 = static_cast<double>(hits) / static_cast<double>(test.size());
        report.rows.push_back(row);
    }

    double combined_kl = 0.0;
    double baseline_kl = 0.0;
    for (const auto& row : report.rows) {
        if (row.name == "combined")
            combined_kl = row.heldout_kl;
        if (row.baseline)
            baseline_kl = row.heldout_kl;
    }
    report.strength_gate_passed = combined_kl < baseline_kl;
    return report;
}

} // namespace kadoka::yuna
