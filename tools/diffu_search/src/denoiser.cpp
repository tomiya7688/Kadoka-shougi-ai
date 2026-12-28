#include "kadoka/diffu_search/denoiser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <istream>
#include <numeric>
#include <ostream>
#include <stdexcept>
#include <string>

namespace kadoka::diffu_search {
namespace {

/*
{ "責務": { "Offsets": "平坦な重み配列内の各行列の開始位置" },
  "フィールド": { "token・slot・ply・time": "埋め込み表", "q・k・v・o": "attention の射影", "w1・b1・w2": "FFN", "out・bias": "出力層", "total": "全要素数" } }
*/
struct Offsets {
    std::size_t token, slot, ply, time, q, k, v, o, w1, b1, w2, out, bias, total;

    /*
    { "責務": { "Offsets": "設定の寸法から開始位置を決める" }, "処理": ["行列の大きさを順に積む"],
      "引数": { "c": "モデル設定" }, "戻り値": [] }
    */
    explicit Offsets(const ModelConfig& c) {
        const auto d = static_cast<std::size_t>(c.width);
        const auto h = static_cast<std::size_t>(c.hidden);
        std::size_t at = 0;
        const auto take = [&](std::size_t size) {
            const std::size_t start = at;
            at += size;
            return start;
        };
        token = take(kVocabSize * d);
        slot = take(kSlotKinds * d);
        ply = take(kPlyKinds * d);
        time = take(static_cast<std::size_t>(c.diffusion_steps + 1) * d);
        q = take(d * d);
        k = take(d * d);
        v = take(d * d);
        o = take(d * d);
        w1 = take(d * h);
        b1 = take(h);
        w2 = take(h * d);
        out = take(kVocabSize * d);
        bias = take(kVocabSize);
        total = at;
    }
};

using Matrix = std::vector<double>;

/*
{ "責務": { "multiply": "行優先の行列積 A(n x m) B(m x p)" }, "処理": ["out に加算する"],
  "引数": { "a・b": "入力", "out": "加算先", "n・m・p": "寸法" }, "戻り値": [] }
*/
void multiply(const double* a, const double* b, double* out, std::size_t n, std::size_t m, std::size_t p) {
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t x = 0; x < m; ++x) {
            const double value = a[i * m + x];
            for (std::size_t j = 0; j < p; ++j)
                out[i * p + j] += value * b[x * p + j];
        }
}

/*
{ "責務": { "multiply_left_transposed": "A^T B を out に加算する。A は n x m、B は n x p" }, "処理": ["行ごとに加算する"],
  "引数": { "a・b": "入力", "out": "m x p の加算先", "n・m・p": "寸法" }, "戻り値": [] }
*/
void multiply_left_transposed(const double* a, const double* b, double* out, std::size_t n, std::size_t m,
                              std::size_t p) {
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t x = 0; x < m; ++x)
            for (std::size_t j = 0; j < p; ++j)
                out[x * p + j] += a[i * m + x] * b[i * p + j];
}

/*
{ "責務": { "multiply_right_transposed": "A B^T を out に加算する。A は n x m、B は p x m" }, "処理": ["内積を加算する"],
  "引数": { "a・b": "入力", "out": "n x p の加算先", "n・m・p": "寸法" }, "戻り値": [] }
*/
void multiply_right_transposed(const double* a, const double* b, double* out, std::size_t n, std::size_t m,
                               std::size_t p) {
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < p; ++j) {
            double sum = 0.0;
            for (std::size_t x = 0; x < m; ++x)
                sum += a[i * m + x] * b[j * m + x];
            out[i * p + j] += sum;
        }
}

/*
{ "責務": { "Forward": "順伝播の中間値" }, "フィールド": { "tokens": "入力token", "x・q・k・v・attention・c・h・f・g": "各層の値" } }
*/
struct Forward {
    std::vector<int> tokens;
    Matrix x, q, k, v, attention, c, h, f, g;
};

/*
{ "責務": { "run_forward": "埋め込みから FFN の残差までを計算する" },
  "処理": ["token・位置・手数・時刻の埋め込みを足す", "全位置を相互に見る attention を掛ける", "tanh の FFN を残差で足す"],
  "引数": { "config": "設定", "params": "重み", "slots": "位置の意味", "condition": "条件", "future": "破損した未来", "t": "時刻" },
  "戻り値": { "forward": "中間値" }, "エラー": { "std::invalid_argument": "長さ・時刻・token が不正" } }
*/
Forward run_forward(const ModelConfig& config, const std::vector<double>& params, const std::vector<Slot>& slots,
                    const std::vector<int>& condition, const std::vector<int>& future, int t) {
    if (condition.size() + future.size() != slots.size() || t < 1 || t > config.diffusion_steps) {
        throw std::invalid_argument("diffu_search: 系列の長さか時刻が不正です");
    }
    const Offsets at(config);
    const auto n = slots.size();
    const auto d = static_cast<std::size_t>(config.width);
    const auto h = static_cast<std::size_t>(config.hidden);
    Forward w;
    w.tokens = condition;
    w.tokens.insert(w.tokens.end(), future.begin(), future.end());
    w.x.assign(n * d, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        if (w.tokens[i] < 0 || w.tokens[i] >= kVocabSize)
            throw std::invalid_argument("diffu_search: token が不正です");
        for (std::size_t j = 0; j < d; ++j) {
            w.x[i * d + j] = params[at.token + static_cast<std::size_t>(w.tokens[i]) * d + j] +
                             params[at.slot + static_cast<std::size_t>(slots[i].kind) * d + j] +
                             params[at.ply + static_cast<std::size_t>(slots[i].ply) * d + j] +
                             params[at.time + static_cast<std::size_t>(t) * d + j];
        }
    }
    w.q.assign(n * d, 0.0);
    w.k.assign(n * d, 0.0);
    w.v.assign(n * d, 0.0);
    multiply(w.x.data(), &params[at.q], w.q.data(), n, d, d);
    multiply(w.x.data(), &params[at.k], w.k.data(), n, d, d);
    multiply(w.x.data(), &params[at.v], w.v.data(), n, d, d);
    w.attention.assign(n * n, 0.0);
    multiply_right_transposed(w.q.data(), w.k.data(), w.attention.data(), n, d, n);
    const double scale = 1.0 / std::sqrt(static_cast<double>(d));
    for (std::size_t i = 0; i < n; ++i) {
        double* row = &w.attention[i * n];
        const double top = *std::max_element(row, row + n);
        double total = 0.0;
        for (std::size_t j = 0; j < n; ++j)
            total += row[j] = std::exp((row[j] - top) * scale);
        for (std::size_t j = 0; j < n; ++j)
            row[j] /= total;
    }
    w.c.assign(n * d, 0.0);
    multiply(w.attention.data(), w.v.data(), w.c.data(), n, n, d);
    w.h = w.x;
    multiply(w.c.data(), &params[at.o], w.h.data(), n, d, d);
    w.f.assign(n * h, 0.0);
    multiply(w.h.data(), &params[at.w1], w.f.data(), n, d, h);
    for (std::size_t i = 0; i < n * h; ++i)
        w.f[i] = std::tanh(w.f[i] + params[at.b1 + i % h]);
    w.g = w.h;
    multiply(w.f.data(), &params[at.w2], w.g.data(), n, h, d);
    return w;
}

/*
{ "責務": { "softmax_row": "出力層で候補内の分布を求める" }, "処理": ["内積とバイアスの softmax を取る"],
  "引数": { "params": "重み", "at": "開始位置", "g": "1位置の特徴", "d": "幅", "tokens": "候補の語彙ID" },
  "戻り値": { "probability": "候補順の分布" } }
*/
std::vector<double> softmax_row(const std::vector<double>& params, const Offsets& at, const double* g, std::size_t d,
                                const std::vector<int>& tokens) {
    std::vector<double> p(tokens.size());
    for (std::size_t c = 0; c < tokens.size(); ++c) {
        const auto token = static_cast<std::size_t>(tokens[c]);
        p[c] = std::inner_product(g, g + d, &params[at.out + token * d], params[at.bias + token]);
    }
    const double top = *std::max_element(p.begin(), p.end());
    double total = 0.0;
    for (double& value : p)
        total += value = std::exp(value - top);
    for (double& value : p)
        value /= total;
    return p;
}

} // namespace

Denoiser::Denoiser(const ModelConfig& config)
    : config_(config), slots_(sequence_slots(config.spec)), offset_(condition_slots(config.spec).size()),
      schedule_(config.diffusion_steps) {
    if (config.width < 1 || config.hidden < 1 || config.width > 1024 || config.hidden > 4096 ||
        config.diffusion_steps > 1000 || !(config.learning_rate > 0.0) || !(config.current_action_weight > 0.0) ||
        (config.one_step && (config.spec.horizon != 1 || config.spec.layout == Layout::state_action_value))) {
        throw std::invalid_argument("diffu_search: モデル設定が不正です");
    }
    params_.resize(Offsets(config).total);
    accumulated_.assign(params_.size(), 0.0);
    std::mt19937_64 rng(config.seed);
    for (double& value : params_)
        value = (uniform01(rng) - 0.5) * 0.2;
}

std::vector<int> Denoiser::future_range(std::size_t i) const {
    const auto range = slot_range(slots_.at(offset_ + i).kind);
    std::vector<int> tokens(static_cast<std::size_t>(range[1]));
    std::iota(tokens.begin(), tokens.end(), range[0]);
    tokens.push_back(kEnd);
    return tokens;
}

std::vector<int> Denoiser::corrupt_future(const std::vector<int>& future, int t, std::mt19937_64& rng) const {
    if (future.size() != future_size())
        throw std::invalid_argument("diffu_search: 未来の長さが不正です");
    std::vector<int> noisy(future.size(), kMask);
    if (config_.one_step)
        return noisy;
    for (std::size_t i = 0; i < future.size(); ++i) {
        const auto range = future_range(i);
        const auto found = std::find(range.begin(), range.end(), future[i]);
        if (found == range.end())
            throw std::invalid_argument("diffu_search: 未来の token が範囲外です");
        const int index =
            schedule_.corrupt(static_cast<int>(found - range.begin()), static_cast<int>(range.size()), t, rng);
        noisy[i] = range[static_cast<std::size_t>(index)];
    }
    return noisy;
}

std::vector<std::vector<double>> Denoiser::predict(const std::vector<int>& condition,
                                                   const std::vector<int>& noisy_future, int t) const {
    const Forward w = run_forward(config_, params_, slots_, condition, noisy_future, t);
    const Offsets at(config_);
    const auto d = static_cast<std::size_t>(config_.width);
    std::vector<std::vector<double>> result;
    for (std::size_t i = 0; i < future_size(); ++i) {
        result.push_back(softmax_row(params_, at, &w.g[(offset_ + i) * d], d, future_range(i)));
    }
    return result;
}

double Denoiser::loss_and_gradient(const Example& example, const std::vector<int>& noisy_future, int t,
                                   std::vector<double>* gradient) const {
    if (example.future.size() != future_size())
        throw std::invalid_argument("diffu_search: 未来の長さが不正です");
    const Forward w = run_forward(config_, params_, slots_, example.condition, noisy_future, t);
    const Offsets at(config_);
    const auto n = slots_.size();
    const auto d = static_cast<std::size_t>(config_.width);
    const auto h = static_cast<std::size_t>(config_.hidden);
    Matrix dg(n * d, 0.0);
    if (gradient)
        gradient->assign(params_.size(), 0.0);

    double total_weight = 0.0;
    for (std::size_t i = 0; i < future_size(); ++i) {
        total_weight += i < kActionTokens ? config_.current_action_weight : 1.0;
    }
    double loss = 0.0;
    for (std::size_t i = 0; i < future_size(); ++i) {
        const double weight = (i < kActionTokens ? config_.current_action_weight : 1.0) / total_weight;
        const auto tokens = future_range(i);
        const double* g = &w.g[(offset_ + i) * d];
        const auto p = softmax_row(params_, at, g, d, tokens);
        for (std::size_t c = 0; c < tokens.size(); ++c) {
            const bool target = tokens[c] == example.future[i];
            if (target)
                loss -= weight * std::log(std::max(p[c], 1e-300));
            if (!gradient)
                continue;
            const double delta = weight * (p[c] - (target ? 1.0 : 0.0));
            const auto token = static_cast<std::size_t>(tokens[c]);
            (*gradient)[at.bias + token] += delta;
            for (std::size_t j = 0; j < d; ++j) {
                (*gradient)[at.out + token * d + j] += delta * g[j];
                dg[(offset_ + i) * d + j] += delta * params_[at.out + token * d + j];
            }
        }
    }
    if (!gradient)
        return loss;
    std::vector<double>& grad = *gradient;

    // FFN
    multiply_left_transposed(w.f.data(), dg.data(), &grad[at.w2], n, h, d);
    Matrix df(n * h, 0.0);
    multiply_right_transposed(dg.data(), &params_[at.w2], df.data(), n, d, h);
    for (std::size_t i = 0; i < n * h; ++i) {
        df[i] *= 1.0 - w.f[i] * w.f[i];
        grad[at.b1 + i % h] += df[i];
    }
    multiply_left_transposed(w.h.data(), df.data(), &grad[at.w1], n, d, h);
    Matrix dh = dg;
    multiply_right_transposed(df.data(), &params_[at.w1], dh.data(), n, h, d);

    // attention
    multiply_left_transposed(w.c.data(), dh.data(), &grad[at.o], n, d, d);
    Matrix dc(n * d, 0.0);
    multiply_right_transposed(dh.data(), &params_[at.o], dc.data(), n, d, d);
    Matrix dv(n * d, 0.0);
    multiply_left_transposed(w.attention.data(), dc.data(), dv.data(), n, n, d);
    Matrix ds(n * n, 0.0);
    multiply_right_transposed(dc.data(), w.v.data(), ds.data(), n, d, n);
    const double scale = 1.0 / std::sqrt(static_cast<double>(d));
    for (std::size_t i = 0; i < n; ++i) {
        double mean = 0.0;
        for (std::size_t j = 0; j < n; ++j)
            mean += w.attention[i * n + j] * ds[i * n + j];
        for (std::size_t j = 0; j < n; ++j) {
            ds[i * n + j] = w.attention[i * n + j] * (ds[i * n + j] - mean) * scale;
        }
    }
    Matrix dq(n * d, 0.0);
    multiply(ds.data(), w.k.data(), dq.data(), n, n, d);
    Matrix dk(n * d, 0.0);
    multiply_left_transposed(ds.data(), w.q.data(), dk.data(), n, n, d);
    multiply_left_transposed(w.x.data(), dq.data(), &grad[at.q], n, d, d);
    multiply_left_transposed(w.x.data(), dk.data(), &grad[at.k], n, d, d);
    multiply_left_transposed(w.x.data(), dv.data(), &grad[at.v], n, d, d);

    // 埋め込み
    Matrix dx = dh;
    multiply_right_transposed(dq.data(), &params_[at.q], dx.data(), n, d, d);
    multiply_right_transposed(dk.data(), &params_[at.k], dx.data(), n, d, d);
    multiply_right_transposed(dv.data(), &params_[at.v], dx.data(), n, d, d);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < d; ++j) {
            const double value = dx[i * d + j];
            grad[at.token + static_cast<std::size_t>(w.tokens[i]) * d + j] += value;
            grad[at.slot + static_cast<std::size_t>(slots_[i].kind) * d + j] += value;
            grad[at.ply + static_cast<std::size_t>(slots_[i].ply) * d + j] += value;
            grad[at.time + static_cast<std::size_t>(t) * d + j] += value;
        }
    }
    return loss;
}

double Denoiser::train_epoch(const std::vector<Example>& examples, std::mt19937_64& rng) {
    if (examples.empty())
        throw std::invalid_argument("diffu_search: 学習例がありません");
    std::vector<std::size_t> order(examples.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    for (std::size_t i = order.size(); i > 1; --i)
        std::swap(order[i - 1], order[rng() % i]);
    double total = 0.0;
    std::vector<double> gradient;
    for (const std::size_t index : order) {
        const Example& example = examples[index];
        const int t = config_.one_step ? config_.diffusion_steps
                                       : 1 + static_cast<int>(rng() % static_cast<std::uint64_t>(schedule_.steps()));
        total += loss_and_gradient(example, corrupt_future(example.future, t, rng), t, &gradient);
        for (std::size_t i = 0; i < params_.size(); ++i) {
            if (gradient[i] == 0.0)
                continue;
            accumulated_[i] += gradient[i] * gradient[i];
            params_[i] -= config_.learning_rate * gradient[i] / std::sqrt(accumulated_[i] + 1e-8);
        }
    }
    return total / static_cast<double>(examples.size());
}

void Denoiser::save(std::ostream& output) const {
    char buffer[64];
    const auto number = [&](double value) {
        std::snprintf(buffer, sizeof buffer, "%a", value);
        return std::string(buffer);
    };
    output << "kadoka.diffu_search.model 1\n"
           << static_cast<int>(config_.spec.layout) << ' ' << config_.spec.horizon << ' ' << config_.spec.history << ' '
           << config_.width << ' ' << config_.hidden << ' ' << config_.diffusion_steps << ' ' << config_.one_step << ' '
           << number(config_.learning_rate) << ' ' << number(config_.current_action_weight) << ' ' << config_.seed
           << '\n'
           << params_.size() << '\n';
    for (const double value : params_)
        output << number(value) << '\n';
}

Denoiser Denoiser::load(std::istream& input) {
    const auto fail = [] { throw std::invalid_argument("diffu_search: モデルの形式が不正です"); };
    std::string magic, version, rate, weight;
    ModelConfig c;
    int layout = 0;
    if (!(input >> magic >> version >> layout >> c.spec.horizon >> c.spec.history >> c.width >> c.hidden >>
          c.diffusion_steps >> c.one_step >> rate >> weight >> c.seed) ||
        magic != "kadoka.diffu_search.model" || version != "1" || layout < 0 || layout > 2) {
        fail();
    }
    c.spec.layout = static_cast<Layout>(layout);
    c.learning_rate = std::strtod(rate.c_str(), nullptr);
    c.current_action_weight = std::strtod(weight.c_str(), nullptr);
    Denoiser model(c);
    std::size_t count = 0;
    if (!(input >> count) || count != model.params_.size())
        fail();
    for (double& value : model.params_) {
        std::string text;
        if (!(input >> text))
            fail();
        char* end = nullptr;
        value = std::strtod(text.c_str(), &end);
        if (end != text.c_str() + text.size() || !std::isfinite(value))
            fail();
    }
    return model;
}

} // namespace kadoka::diffu_search
