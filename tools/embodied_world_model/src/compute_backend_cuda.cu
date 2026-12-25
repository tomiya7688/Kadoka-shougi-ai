#include <cuda_runtime.h>

#include <stdexcept>

#include "kadoka/embodied/compute_backend.hpp"

namespace kadoka::embodied {

namespace {

/*
{
  "責務": {
    "matvec_kernel": "1 スレッドが 1 行の内積を計算する CUDA カーネル"
  },
  "処理": [
    "行 index を求め、範囲内なら内積を out へ書く"
  ],
  "引数": {
    "w": "行優先の行列",
    "rows": "行数",
    "cols": "列数",
    "x": "ベクトル",
    "out": "結果"
  },
  "戻り値": {},
  "副作用": {"out": "デバイスメモリへ書く"},
  "エラー": {}
}
*/
__global__ void matvec_kernel(const double* w, std::size_t rows, std::size_t cols, const double* x, double* out) {
    const std::size_t r = static_cast<std::size_t>(blockIdx.x) * blockDim.x + threadIdx.x;
    if (r >= rows)
        return;
    double sum = 0.0;
    for (std::size_t c = 0; c < cols; ++c)
        sum += w[r * cols + c] * x[c];
    out[r] = sum;
}

/*
{
  "責務": {
    "CudaBackend": "CUDA GPU で計算する実装"
  },
  "処理": [
    "デバイスへ転送し、カーネルを実行し、結果を戻す"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {"GPU": "毎回デバイスメモリを確保・解放する"},
  "エラー": ["CUDA 失敗時は runtime_error"],
  "補足": [
    "転送を毎回行う単純な実装。性能最適化は Issue #331 の GPU 実測後"
  ]
}
*/
class CudaBackend final : public ComputeBackend {
public:
    BackendKind kind() const override { return BackendKind::Cuda; }

    std::vector<double> matvec(const std::vector<double>& w, std::size_t rows, std::size_t cols,
                               const std::vector<double>& x) const override {
        if (w.size() != rows * cols || x.size() != cols)
            throw std::invalid_argument("matvec: サイズが一致しません");
        std::vector<double> out(rows, 0.0);
        if (rows == 0)
            return out;
        double *dw = nullptr, *dx = nullptr, *dout = nullptr;
        bool ok = cudaMalloc(&dw, sizeof(double) * (w.size() + 1)) == cudaSuccess &&
                  cudaMalloc(&dx, sizeof(double) * (x.size() + 1)) == cudaSuccess &&
                  cudaMalloc(&dout, sizeof(double) * rows) == cudaSuccess;
        if (ok) {
            ok = cudaMemcpy(dw, w.data(), sizeof(double) * w.size(), cudaMemcpyHostToDevice) == cudaSuccess &&
                 cudaMemcpy(dx, x.data(), sizeof(double) * x.size(), cudaMemcpyHostToDevice) == cudaSuccess;
        }
        if (ok) {
            const unsigned threads = 128;
            const unsigned blocks = static_cast<unsigned>((rows + threads - 1) / threads);
            matvec_kernel<<<blocks, threads>>>(dw, rows, cols, dx, dout);
            ok = cudaGetLastError() == cudaSuccess &&
                 cudaMemcpy(out.data(), dout, sizeof(double) * rows, cudaMemcpyDeviceToHost) == cudaSuccess;
        }
        cudaFree(dw);
        cudaFree(dx);
        cudaFree(dout);
        if (!ok)
            throw std::runtime_error("CUDA の matvec に失敗しました");
        return out;
    }
};

} /* namespace */

std::unique_ptr<ComputeBackend> make_cuda_backend() {
    int count = 0;
    if (cudaGetDeviceCount(&count) != cudaSuccess || count <= 0)
        return nullptr;
    return std::make_unique<CudaBackend>();
}

} /* namespace kadoka::embodied */
