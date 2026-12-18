#include "kadoka/expert_iteration/student.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#if defined(__x86_64__) || defined(_M_X64)
#define KADOKA_EI_X86 1
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#endif

namespace kadoka::expert_iteration {

namespace {

// {
//   "責務": "float と 32 bit 整数を、ビットを保ったまま相互に変換する",
//   "引数": {"value": "変換する値"},
//   "戻り値": "同じビット列の値"
// }
std::uint32_t float_bits(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// {
//   "責務": "32 bit 整数のビット列を float に戻す",
//   "引数": {"bits": "ビット列"},
//   "戻り値": "float"
// }
float bits_float(std::uint32_t bits) {
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// {
//   "責務": "64 bit の状態から次の擬似乱数を取り出す（SplitMix64、処理系に依らず再現する）",
//   "引数": {"state": "状態（更新される）"},
//   "戻り値": "次の64 bit 値"
// }
std::uint64_t splitmix_next(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// {
//   "責務": "エポックごとの学習順序を seed と epoch から決める（同じ入力なら常に同じ順序）",
//   "処理": ["1: 0 から n-1 の並びを作る", "2: Fisher-Yates で seed 由来の乱数により並べ替える"],
//   "引数": {"n": "サンプル数", "seed": "種", "epoch": "エポック番号"},
//   "戻り値": "学習に使う添字の順序"
// }
std::vector<std::size_t> epoch_order(std::size_t n, std::uint64_t seed, std::size_t epoch) {
    std::vector<std::size_t> order(n);
    for (std::size_t i = 0; i < n; ++i)
        order[i] = i;
    std::uint64_t state = seed ^ (0xA24BAED4963EE407ULL * (static_cast<std::uint64_t>(epoch) + 1));
    for (std::size_t i = n; i > 1; --i) {
        const std::size_t j = static_cast<std::size_t>(splitmix_next(state) % i);
        std::swap(order[i - 1], order[j]);
    }
    return order;
}

#if defined(KADOKA_EI_X86)

// {
//   "責務": "AVX2 で内積を計算する（8 要素ずつ累積し、末尾はスカラーで足す）",
//   "引数": {"a": "配列 a", "b": "配列 b", "n": "要素数"},
//   "戻り値": "内積"
// }
#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("avx2")))
#endif
float dot_avx2(const float* a, const float* b, std::size_t n) {
    __m256 acc = _mm256_setzero_ps();
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        acc = _mm256_add_ps(acc, _mm256_mul_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i)));
    }
    alignas(32) float lanes[8];
    _mm256_store_ps(lanes, acc);
    float sum = 0.0f;
    for (float lane : lanes)
        sum += lane;
    for (; i < n; ++i)
        sum += a[i] * b[i];
    return sum;
}

// {
//   "責務": "AVX2 で y += alpha·x を計算する（8 要素ずつ、末尾はスカラー）",
//   "引数": {"alpha": "係数", "x": "配列 x", "y": "更新する配列 y", "n": "要素数"},
//   "戻り値": "なし"
// }
#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("avx2")))
#endif
void axpy_avx2(float alpha, const float* x, float* y, std::size_t n) {
    const __m256 va = _mm256_set1_ps(alpha);
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256 vy = _mm256_loadu_ps(y + i);
        _mm256_storeu_ps(y + i, _mm256_add_ps(vy, _mm256_mul_ps(va, _mm256_loadu_ps(x + i))));
    }
    for (; i < n; ++i)
        y[i] += alpha * x[i];
}

#endif

} // namespace

namespace simd {

/*
{
  "責務": "AVX2 が実行環境で使えるかを返す",
  "処理": ["1: GCC・Clang は __builtin_cpu_supports で調べる", "2: MSVC は cpuid と xgetbv で調べる"],
  "戻り値": "使えれば真"
}
*/
bool avx2_available() {
#if defined(KADOKA_EI_X86) && (defined(__GNUC__) || defined(__clang__))
    static const bool available = __builtin_cpu_supports("avx2");
    return available;
#elif defined(KADOKA_EI_X86) && defined(_MSC_VER)
    static const bool available = [] {
        int info[4] = {0, 0, 0, 0};
        __cpuid(info, 1);
        const bool osxsave = (info[2] & (1 << 27)) != 0;
        const bool avx = (info[2] & (1 << 28)) != 0;
        if (!osxsave || !avx)
            return false;
        if ((_xgetbv(0) & 6ULL) != 6ULL)
            return false;
        __cpuidex(info, 7, 0);
        return (info[1] & (1 << 5)) != 0;
    }();
    return available;
#else
    return false;
#endif
}

/*
{
  "責務": "2つの配列の内積をスカラーで計算する（検証の基準）",
  "引数": {"a": "配列 a", "b": "配列 b", "n": "要素数"},
  "戻り値": "内積"
}
*/
float dot_scalar(const float* a, const float* b, std::size_t n) {
    float sum = 0.0f;
    for (std::size_t i = 0; i < n; ++i)
        sum += a[i] * b[i];
    return sum;
}

/*
{
  "責務": "2つの配列の内積を、AVX2 が使えれば SIMD で、無ければスカラーで計算する",
  "処理": ["1: AVX2 の対応を見る", "2: 対応していれば AVX2 版を呼ぶ"],
  "引数": {"a": "配列 a", "b": "配列 b", "n": "要素数"},
  "戻り値": "内積"
}
*/
float dot(const float* a, const float* b, std::size_t n) {
#if defined(KADOKA_EI_X86)
    if (avx2_available())
        return dot_avx2(a, b, n);
#endif
    return dot_scalar(a, b, n);
}

/*
{
  "責務": "y += alpha·x をスカラーで計算する（検証の基準）",
  "引数": {"alpha": "係数", "x": "配列 x", "y": "更新する配列 y", "n": "要素数"},
  "戻り値": "なし"
}
*/
void axpy_scalar(float alpha, const float* x, float* y, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i)
        y[i] += alpha * x[i];
}

/*
{
  "責務": "y += alpha·x を、AVX2 が使えれば SIMD で、無ければスカラーで計算する",
  "処理": ["1: AVX2 の対応を見る", "2: 対応していれば AVX2 版を呼ぶ"],
  "引数": {"alpha": "係数", "x": "配列 x", "y": "更新する配列 y", "n": "要素数"},
  "戻り値": "なし"
}
*/
void axpy(float alpha, const float* x, float* y, std::size_t n) {
#if defined(KADOKA_EI_X86)
    if (avx2_available()) {
        axpy_avx2(alpha, x, y, n);
        return;
    }
#endif
    axpy_scalar(alpha, x, y, n);
}

} // namespace simd

/*
{
  "責務": "線形の方策・価値モデルを、soft target と重みつき SGD で学習する Student",
  "処理": ["1: 構成の次元を検査して重みを0で作る"],
  "引数": {"config": "構成（次元は正であること）"},
  "戻り値": "なし"
}
*/
LinearPolicyValueStudent::LinearPolicyValueStudent(StudentConfig config) : config_(config) {
    if (config_.feature_dim == 0 || config_.policy_size == 0) {
        throw std::invalid_argument("student dimensions must be positive");
    }
    w_.assign(config_.policy_size * config_.feature_dim, 0.0f);
    b_.assign(config_.policy_size, 0.0f);
    v_.assign(config_.feature_dim, 0.0f);
}

/*
{
  "責務": "特徴量から方策の logits と価値を求める",
  "処理": ["1: 各方策行と特徴量の内積に、バイアスを足す", "2: 価値の内積に c を足して tanh を掛ける"],
  "引数": {"features": "入力特徴量", "logits": "出力先", "value": "出力先の価値"},
  "戻り値": "なし"
}
*/
void LinearPolicyValueStudent::forward(const std::vector<float>& features, std::vector<float>& logits,
                                       float& value) const {
    const std::size_t f = config_.feature_dim;
    logits.assign(config_.policy_size, 0.0f);
    for (std::size_t i = 0; i < config_.policy_size; ++i) {
        logits[i] = simd::dot(&w_[i * f], features.data(), f) + b_[i];
    }
    value = std::tanh(simd::dot(v_.data(), features.data(), f) + c_);
}

/*
{
  "責務": "1サンプルで重みつき SGD を1回行い、損失を返す",
  "処理": ["1: forward で予測する", "2: softmax と soft target の差、価値の誤差から勾配を取る", "3: 重みを更新する"],
  "引数": {"example": "学習サンプル"},
  "戻り値": "重みを掛ける前の損失"
}
*/
StepLoss LinearPolicyValueStudent::train_one(const TrainExample& example) {
    const std::size_t f = config_.feature_dim;
    const std::size_t p = config_.policy_size;
    std::vector<float> logits;
    float value = 0.0f;
    forward(example.features, logits, value);

    const float max_logit = *std::max_element(logits.begin(), logits.end());
    double denom = 0.0;
    for (float l : logits)
        denom += std::exp(static_cast<double>(l - max_logit));
    const double log_denom = std::log(denom);

    StepLoss loss;
    std::vector<float> grad(p, 0.0f);
    for (std::size_t i = 0; i < p; ++i) {
        const double log_prob = static_cast<double>(logits[i] - max_logit) - log_denom;
        const double prob = std::exp(log_prob);
        const float t = example.target[i];
        if (t > 0.0f)
            loss.policy_loss -= static_cast<double>(t) * log_prob;
        grad[i] = static_cast<float>(prob) - t;
    }

    const double diff = static_cast<double>(value) - static_cast<double>(example.value_target);
    loss.value_loss = diff * diff;
    const float value_grad =
        static_cast<float>(2.0 * diff * (1.0 - static_cast<double>(value) * value)) * config_.value_weight;

    const float step = config_.learning_rate * example.weight;
    for (std::size_t i = 0; i < p; ++i) {
        const float g = step * grad[i];
        simd::axpy(-g, example.features.data(), &w_[i * f], f);
        b_[i] -= g;
    }
    simd::axpy(-step * value_grad, example.features.data(), v_.data(), f);
    c_ -= step * value_grad;
    return loss;
}

/*
{
  "責務": "完了エポック数から続きのエポックを学習し、各エポックの損失を返す",
  "処理": ["1: 完了済みから total_epochs まで繰り返す", "2: 各エポックの順序を決め、サンプルを1つずつ学習する", "3: 平均損失を作り、完了数を進める"],
  "引数": {"examples": "学習サンプル", "total_epochs": "目標のエポック数", "seed": "順序を決める種"},
  "戻り値": "実行したエポックの損失"
}
*/
std::vector<EpochReport> LinearPolicyValueStudent::train_epochs(const std::vector<TrainExample>& examples,
                                                                std::size_t total_epochs, std::uint64_t seed) {
    std::vector<EpochReport> reports;
    while (completed_epochs_ < total_epochs) {
        const std::size_t epoch = completed_epochs_;
        EpochReport report;
        report.epoch = epoch;
        if (!examples.empty()) {
            for (std::size_t idx : epoch_order(examples.size(), seed, epoch)) {
                const StepLoss loss = train_one(examples[idx]);
                report.policy_loss += loss.policy_loss;
                report.value_loss += loss.value_loss;
            }
            report.policy_loss /= static_cast<double>(examples.size());
            report.value_loss /= static_cast<double>(examples.size());
        }
        reports.push_back(report);
        ++completed_epochs_;
    }
    return reports;
}

/*
{
  "責務": "重みと完了エポック数をテキストへ書き出す（ビット単位で往復する）",
  "処理": ["1: 見出しと構成を書く", "2: 重みを IEEE754 のビット列で書く", "3: 完了エポック数を書く"],
  "引数": {"path": "保存先のパス", "error": "失敗理由の出力先"},
  "戻り値": "成功なら真"
}
*/
bool LinearPolicyValueStudent::save(const std::string& path, std::string* error) const {
    std::ofstream out(path, std::ios::trunc);
    if (!out) {
        if (error)
            *error = "open_failed";
        return false;
    }
    auto write_words = [&out](const char* tag, const std::vector<float>& values) {
        out << tag;
        for (float v : values)
            out << ' ' << std::hex << std::setw(8) << std::setfill('0') << float_bits(v);
        out << std::dec << '\n';
    };
    out << "KADOKA_EXIT_STUDENT_V1\n";
    out << "feature_dim " << config_.feature_dim << '\n';
    out << "policy_size " << config_.policy_size << '\n';
    out << "learning_rate " << std::hex << std::setw(8) << std::setfill('0') << float_bits(config_.learning_rate)
        << '\n';
    out << "value_weight " << std::hex << std::setw(8) << std::setfill('0') << float_bits(config_.value_weight) << '\n';
    out << std::dec << "completed_epochs " << completed_epochs_ << '\n';
    write_words("w", w_);
    write_words("b", b_);
    write_words("v", v_);
    out << "c " << std::hex << std::setw(8) << std::setfill('0') << float_bits(c_) << std::dec << '\n';
    out.flush();
    if (!out) {
        if (error)
            *error = "write_failed";
        return false;
    }
    return true;
}

/*
{
  "責務": "save で書いた形式を読み込み、構成・重み・完了エポック数を復元する",
  "処理": ["1: 見出しと構成を読む", "2: 次元と個数を照合する", "3: 重みを復元する"],
  "引数": {"path": "読み込むパス", "out": "復元先", "error": "失敗理由の出力先"},
  "戻り値": "成功なら真"
}
*/
bool LinearPolicyValueStudent::load(const std::string& path, LinearPolicyValueStudent& out, std::string* error) {
    auto fail = [error](const char* reason) {
        if (error)
            *error = reason;
        return false;
    };
    std::ifstream in(path);
    if (!in)
        return fail("open_failed");
    std::string line;
    if (!std::getline(in, line) || line != "KADOKA_EXIT_STUDENT_V1")
        return fail("bad_header");

    StudentConfig config;
    std::uint64_t epochs = 0;
    std::map<std::string, std::string> fields;
    std::map<std::string, std::vector<std::string>> words;
    while (std::getline(in, line)) {
        std::istringstream row(line);
        std::string key;
        row >> key;
        if (key.empty())
            continue;
        if (key == "w" || key == "b" || key == "v") {
            std::vector<std::string> tokens;
            std::string token;
            while (row >> token)
                tokens.push_back(token);
            words[key] = tokens;
        } else {
            std::string value;
            row >> value;
            fields[key] = value;
        }
    }

    try {
        config.feature_dim = static_cast<std::size_t>(std::stoull(fields.at("feature_dim")));
        config.policy_size = static_cast<std::size_t>(std::stoull(fields.at("policy_size")));
        config.learning_rate =
            bits_float(static_cast<std::uint32_t>(std::stoul(fields.at("learning_rate"), nullptr, 16)));
        config.value_weight =
            bits_float(static_cast<std::uint32_t>(std::stoul(fields.at("value_weight"), nullptr, 16)));
        epochs = std::stoull(fields.at("completed_epochs"));
    } catch (const std::exception&) {
        return fail("bad_field");
    }
    if (config.feature_dim == 0 || config.policy_size == 0)
        return fail("bad_dimensions");

    LinearPolicyValueStudent loaded(config);
    auto restore = [&](const char* key, std::vector<float>& dst) {
        const auto it = words.find(key);
        if (it == words.end() || it->second.size() != dst.size())
            return false;
        for (std::size_t i = 0; i < dst.size(); ++i) {
            dst[i] = bits_float(static_cast<std::uint32_t>(std::stoul(it->second[i], nullptr, 16)));
        }
        return true;
    };
    if (!restore("w", loaded.w_) || !restore("b", loaded.b_) || !restore("v", loaded.v_))
        return fail("bad_weights");
    const auto c_it = fields.find("c");
    if (c_it == fields.end())
        return fail("bad_weights");
    loaded.c_ = bits_float(static_cast<std::uint32_t>(std::stoul(c_it->second, nullptr, 16)));
    loaded.completed_epochs_ = static_cast<std::size_t>(epochs);
    out = loaded;
    return true;
}

/*
{
  "責務": "重みと完了数の指紋（FNV-1a 64 bit、16進）を返す。世代記録の sha に使う",
  "処理": ["1: 重みのビット列と完了数を順に畳み込む", "2: 16進16桁にする"],
  "戻り値": "16進16桁の指紋"
}
*/
std::string LinearPolicyValueStudent::checksum() const {
    std::uint64_t h = 0xCBF29CE484222325ULL;
    auto mix = [&h](std::uint64_t word) {
        for (int shift = 0; shift < 64; shift += 8) {
            h ^= (word >> shift) & 0xFFULL;
            h *= 0x100000001B3ULL;
        }
    };
    for (float v : w_)
        mix(float_bits(v));
    for (float v : b_)
        mix(float_bits(v));
    for (float v : v_)
        mix(float_bits(v));
    mix(float_bits(c_));
    mix(static_cast<std::uint64_t>(completed_epochs_));
    std::ostringstream hex;
    hex << std::hex << std::setw(16) << std::setfill('0') << h;
    return hex.str();
}

/*
{
  "責務": "品質ゲートを通ったサンプルを、学習用の TrainExample へ変換する",
  "処理": ["1: soft policy を作る", "2: 特徴量と価値をコピーし、ゲートの重みを付ける"],
  "引数": {"sample": "受理済みのサンプル", "decision": "品質ゲートの判定", "policy_size": "方策空間の大きさ", "source": "出所の種類"},
  "戻り値": "学習サンプル"
}
*/
TrainExample make_train_example(const ExItSample& sample, const GateDecision& decision, std::size_t policy_size,
                                const std::string& source) {
    TrainExample example;
    example.features = sample.features;
    example.target = dense_soft_policy(sample, policy_size);
    example.value_target = static_cast<float>(sample.value_target);
    example.weight = static_cast<float>(decision.weight);
    example.source = source;
    return example;
}

/*
{
  "責務": "自己リーグのサンプルを品質ゲートで選別し、Student を目標エポックまで学習する1ステップを行う",
  "処理": ["1: 名簿で出所を判定し、校正の無い教師を拒否する", "2: 品質ゲートで受理と重みを決める", "3: 受理分を学習する", "4: 拒否理由と結果を返す"],
  "引数": {"student": "学習する Student", "samples": "教師のサンプル", "roster": "自己リーグの名簿", "gate": "閾値", "teacher_accuracy": "教師IDと過去精度", "total_epochs": "目標エポック数", "seed": "学習順序の種"},
  "戻り値": "学習結果"
}
*/
LoopReport run_exit_step(LinearPolicyValueStudent& student, const std::vector<ExItSample>& samples,
                         const LeagueRoster& roster, const GateConfig& gate,
                         const std::vector<std::pair<std::string, double>>& teacher_accuracy, std::size_t total_epochs,
                         std::uint64_t seed) {
    const StudentConfig& config = student.config();
    std::unordered_map<std::string, double> accuracy_of;
    for (const auto& entry : teacher_accuracy)
        accuracy_of[entry.first] = entry.second;

    LoopReport report;
    std::map<std::string, std::size_t> reasons;
    std::vector<TrainExample> examples;
    for (const ExItSample& sample : samples) {
        const ValidationResult own = accept_for_own_league(sample, roster);
        if (!own.ok) {
            ++reasons[own.reason];
            continue;
        }
        const auto it = accuracy_of.find(sample.provenance.teacher_id);
        if (it == accuracy_of.end()) {
            ++reasons["uncalibrated_teacher"];
            continue;
        }
        const GateDecision decision =
            evaluate_teacher_sample(sample, gate, it->second, config.policy_size, config.feature_dim);
        if (!decision.accepted) {
            ++reasons[decision.reject_reason];
            continue;
        }
        examples.push_back(make_train_example(sample, decision, config.policy_size, "own_league"));
    }

    report.accepted = examples.size();
    for (const auto& r : reasons) {
        report.rejected += r.second;
        report.reject_reasons.emplace_back(r.first, r.second);
    }
    if (!examples.empty())
        report.epochs = student.train_epochs(examples, total_epochs, seed);
    report.student_checksum = student.checksum();
    return report;
}

} // namespace kadoka::expert_iteration
