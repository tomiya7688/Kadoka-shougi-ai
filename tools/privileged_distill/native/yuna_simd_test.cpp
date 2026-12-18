// ユナの SIMD カーネルの検査（AVX2 とスカラーの一致、端数、速度の計測）（Issue #316、D-54）。
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "yuna_simd.h"

namespace {

// {
//   "責務": {"check": "条件が偽なら失敗を表示して 1 を返す"},
//   "処理": ["条件を確かめ、失敗時に名前を表示する"],
//   "引数": {"cond": "条件", "name": "検査名"},
//   "戻り値": {"failed": "失敗なら 1、成功なら 0"}
// }
int check(bool cond, const char* name) {
    if (!cond) std::printf("FAIL: %s\n", name);
    return cond ? 0 : 1;
}

// {
//   "責務": {"reference_dot": "基準の内積（倍精度）を行ごとに計算する"},
//   "処理": ["行ごとに倍精度で積和する"],
//   "引数": {"p": "行列 p", "q": "行列 q", "n": "行数", "d": "列数"},
//   "戻り値": {"out": "行ごとの内積"}
// }
std::vector<double> reference_dot(const std::vector<float>& p, const std::vector<float>& q, int64_t n, int64_t d) {
    std::vector<double> out(static_cast<size_t>(n), 0.0);
    for (int64_t i = 0; i < n; ++i)
        for (int64_t j = 0; j < d; ++j) out[static_cast<size_t>(i)] += static_cast<double>(p[i * d + j]) * q[i * d + j];
    return out;
}

}  // namespace

// {
//   "責務": {"main": "カーネルの一致・端数・不正引数・速度を検査する"},
//   "処理": ["ランダム行列で基準と比べ、速度を表示する"],
//   "引数": {},
//   "戻り値": {"status": "全て合格なら 0"}
// }
int main() {
    int failed = 0;
    std::printf("backend=%s\n", yuna_backend());
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    // 端数（d が 8 の倍数でない）を含む形で一致を確かめる
    for (int64_t d : {1, 7, 8, 13, 64, 6561}) {
        const int64_t n = 37;
        std::vector<float> p(static_cast<size_t>(n * d)), q(p.size());
        for (auto& x : p) x = dist(rng);
        for (auto& x : q) x = dist(rng);
        std::vector<float> out(static_cast<size_t>(n));
        failed += check(yuna_dot_rows(p.data(), q.data(), n, d, out.data()) == 0, "dot status");
        const auto ref = reference_dot(p, q, n, d);
        double worst = 0.0;
        for (int64_t i = 0; i < n; ++i) worst = std::fmax(worst, std::fabs(out[i] - ref[static_cast<size_t>(i)]));
        failed += check(worst < 1e-4, "dot matches reference");
    }
    // 混合: 正規化した重みで加重平均になる
    {
        const int64_t k = 3, n = 5, d = 11;
        std::vector<float> pol(static_cast<size_t>(k * n * d));
        for (auto& x : pol) x = dist(rng);
        const float w[3] = {1.0f, 2.0f, 1.0f};
        std::vector<float> out(static_cast<size_t>(n * d));
        failed += check(yuna_mix_rows(w, pol.data(), k, n, d, out.data()) == 0, "mix status");
        double worst = 0.0;
        for (int64_t x = 0; x < n * d; ++x) {
            double ref = 0.0;
            for (int64_t c = 0; c < k; ++c) ref += w[c] / 4.0 * pol[c * n * d + x];
            worst = std::fmax(worst, std::fabs(out[x] - ref));
        }
        failed += check(worst < 1e-5, "mix matches reference");
    }
    // 不正引数は -1
    {
        float a = 1.0f, out = 0.0f;
        failed += check(yuna_dot_rows(nullptr, &a, 1, 1, &out) == -1, "dot rejects null");
        const float neg[1] = {-1.0f};
        failed += check(yuna_mix_rows(neg, &a, 1, 1, 1, &out) == -1, "mix rejects negative weight");
    }
    // 速度（参考値の表示のみ。合否には使わない）
    {
        const int64_t n = 2048, d = 6561;
        std::vector<float> p(static_cast<size_t>(n * d)), q(p.size()), out(static_cast<size_t>(n));
        for (auto& x : p) x = dist(rng);
        for (auto& x : q) x = dist(rng);
        const auto start = std::chrono::steady_clock::now();
        for (int r = 0; r < 5; ++r) yuna_dot_rows(p.data(), q.data(), n, d, out.data());
        const auto stop = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(stop - start).count() / 5.0;
        std::printf("bench dot_rows n=%lld d=%lld backend=%s ms=%.3f\n", static_cast<long long>(n), static_cast<long long>(d), yuna_backend(), ms);
    }
    std::printf(failed == 0 ? "yuna_simd_test: OK\n" : "yuna_simd_test: NG\n");
    return failed == 0 ? 0 : 1;
}
