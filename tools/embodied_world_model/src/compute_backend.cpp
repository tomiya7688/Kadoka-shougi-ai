#include "kadoka/embodied/compute_backend.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::embodied {

namespace {

/*
{
  "責務": {
    "CpuBackend": "CPU だけで計算する基準実装"
  },
  "処理": [
    "二重ループで行列ベクトル積を計算する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": [
    "GPU 実装の同等性検査の基準になる"
  ]
}
*/
class CpuBackend final : public ComputeBackend {
public:
    BackendKind kind() const override { return BackendKind::Cpu; }

    std::vector<double> matvec(const std::vector<double>& w, std::size_t rows, std::size_t cols,
                               const std::vector<double>& x) const override {
        if (w.size() != rows * cols || x.size() != cols)
            throw std::invalid_argument("matvec: サイズが一致しません");
        std::vector<double> out(rows, 0.0);
        for (std::size_t r = 0; r < rows; ++r) {
            double sum = 0.0;
            for (std::size_t c = 0; c < cols; ++c)
                sum += w[r * cols + c] * x[c];
            out[r] = sum;
        }
        return out;
    }
};

} /* namespace */

std::unique_ptr<ComputeBackend> make_cpu_backend() {
    return std::make_unique<CpuBackend>();
}

#ifndef KADOKA_WITH_CUDA
/* CUDA 無効ビルドでは GPU 実装が無いので常に nullptr を返す */
std::unique_ptr<ComputeBackend> make_cuda_backend() {
    return nullptr;
}
#endif

std::unique_ptr<ComputeBackend> select_backend(BackendSelection* selection) {
    std::unique_ptr<ComputeBackend> gpu = make_cuda_backend();
    BackendSelection result;
    std::unique_ptr<ComputeBackend> chosen;
    if (gpu) {
        result.kind = BackendKind::Cuda;
        result.gpu_detected = true;
        result.reason = "CUDA GPU を検出したため GPU を選択";
        chosen = std::move(gpu);
    } else {
        result.kind = BackendKind::Cpu;
        result.gpu_detected = false;
        result.reason = "GPU 未検出で CPU を選択";
        chosen = make_cpu_backend();
    }
    if (selection)
        *selection = result;
    return chosen;
}

} /* namespace kadoka::embodied */
