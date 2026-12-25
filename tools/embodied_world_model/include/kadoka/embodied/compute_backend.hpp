#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::embodied {

/*
{
  "責務": {
    "BackendKind": "計算バックエンドの種別（CPU か CUDA GPU）を表す"
  },
  "処理": [],
  "フィールド": {
    "Cpu": "CPU 実装",
    "Cuda": "CUDA GPU 実装"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
enum class BackendKind { Cpu, Cuda };

/*
{
  "責務": {
    "BackendSelection": "バックエンド選択の結果と、その理由を保持する"
  },
  "処理": [
    "選ばれた種別、GPU 検出の有無、理由文を保持する"
  ],
  "フィールド": {
    "kind": "選ばれた種別",
    "gpu_detected": "実行時に使える CUDA GPU を検出したか",
    "reason": "選択理由（ログ・検査用）"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "GPU 未検出なら必ず Cpu になる"
  ]
}
*/
struct BackendSelection {
    BackendKind kind = BackendKind::Cpu;
    bool gpu_detected = false;
    std::string reason;
};

/*
{
  "責務": {
    "ComputeBackend": "world model が使う数値計算の差し替え境界（CPU 実装と GPU 実装の共通 I/F）"
  },
  "処理": [
    "行列ベクトル積を実装ごとに提供する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": [
    "計算は double。CPU と GPU の結果は許容誤差内で一致させる"
  ]
}
*/
class ComputeBackend {
public:
    virtual ~ComputeBackend() = default;

    /*
    {
      "責務": {
        "kind": "この実装の種別を返す"
      },
      "処理": [],
      "引数": {},
      "戻り値": {"BackendKind": "実装の種別"},
      "副作用": {},
      "エラー": {}
    }
    */
    virtual BackendKind kind() const = 0;

    /*
    {
      "責務": {
        "matvec": "行優先の行列 w（rows x cols）とベクトル x の積を返す"
      },
      "処理": [
        "各行と x の内積を計算する"
      ],
      "引数": {
        "w": "行優先の行列（rows*cols 個）",
        "rows": "行数",
        "cols": "列数",
        "x": "ベクトル（cols 個）"
      },
      "戻り値": {"std": ":vector<double>: rows 個の結果"},
      "副作用": {},
      "エラー": [
        "サイズ不一致なら invalid_argument"
      ]
    }
    */
    virtual std::vector<double> matvec(const std::vector<double>& w, std::size_t rows, std::size_t cols,
                                       const std::vector<double>& x) const = 0;
};

/*
{
  "責務": {
    "make_cpu_backend": "CPU 実装のバックエンドを作る"
  },
  "処理": [
    "CpuBackend を生成して返す"
  ],
  "引数": {},
  "戻り値": {"std": ":unique_ptr<ComputeBackend>: CPU 実装"},
  "副作用": {},
  "エラー": {}
}
*/
std::unique_ptr<ComputeBackend> make_cpu_backend();

/*
{
  "責務": {
    "make_cuda_backend": "CUDA 実装のバックエンドを作る（CUDA 無効ビルドや GPU 無しでは null）"
  },
  "処理": [
    "CUDA 付きビルドで GPU が使えるなら CudaBackend を返す",
    "それ以外は nullptr を返す"
  ],
  "引数": {},
  "戻り値": {"std": ":unique_ptr<ComputeBackend>: CUDA 実装、または nullptr"},
  "副作用": {},
  "エラー": {}
}
*/
std::unique_ptr<ComputeBackend> make_cuda_backend();

/*
{
  "責務": {
    "select_backend": "GPU の有無で CPU と GPU を自動選択する"
  },
  "処理": [
    "make_cuda_backend で GPU を探す",
    "見つかれば CUDA、無ければ CPU に落とす",
    "選択結果と理由を selection へ書く"
  ],
  "引数": {
    "selection": "選択結果の出力先（nullptr 可）"
  },
  "戻り値": {"std": ":unique_ptr<ComputeBackend>: 選ばれた実装（常に非 null）"},
  "副作用": {},
  "エラー": {}
}
*/
std::unique_ptr<ComputeBackend> select_backend(BackendSelection* selection = nullptr);

} /* namespace kadoka::embodied */
