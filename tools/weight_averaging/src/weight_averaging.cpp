#include "kadoka/training/weight_averaging.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::training {

/* {
  "責務": "WeightAverager の構成を検査し、平均器を作る",
  "処理": [
    "1: parameter_count が 0 でないことを確かめる",
    "2: EMAなら ema_decay が (0,1) の開区間の有限値であることを確かめる",
    "3: 検査済みの構成を保持し、平均重みは空のままにする"
  ],
  "引数": {
    "config": "平均の構成"
  },
  "戻り値": [],
  "エラー": "構成が不正なら invalid_argument"
} */
WeightAverager::WeightAverager(AveragingConfig config) : config_(config), update_count_(0) {
    if (config_.parameter_count == 0)
        throw std::invalid_argument("weight averaging: parameter_count must be at least one");
    if (config_.method == AveragingMethod::ema) {
        const double decay = config_.ema_decay;
        if (!(std::isfinite(decay) && decay > 0.0 && decay < 1.0))
            throw std::invalid_argument("weight averaging: ema_decay must be finite and in (0, 1)");
    }
}

/* {
  "責務": "1つの重みを平均に反映する。不正な入力では状態を変えない",
  "処理": [
    "1: 重み件数と各値の有限性を検査する",
    "2: 1件目は重みをそのまま平均にする",
    "3: EMAは指数移動平均、SWAは n 件目の等重み平均として更新する",
    "4: update_count を1増やす"
  ],
  "引数": {
    "weights": "parameter_count 件の有限な重み"
  },
  "戻り値": [],
  "エラー": "件数不一致または非有限値なら invalid_argument"
} */
void WeightAverager::update(const std::vector<double>& weights) {
    if (weights.size() != config_.parameter_count)
        throw std::invalid_argument("weight averaging: weight count differs from parameter_count");
    for (const double value : weights) {
        if (!std::isfinite(value))
            throw std::invalid_argument("weight averaging: weights must be finite");
    }

    if (update_count_ == 0) {
        averaged_ = weights;
    } else if (config_.method == AveragingMethod::ema) {
        const double decay = config_.ema_decay;
        for (std::size_t i = 0; i < averaged_.size(); ++i)
            averaged_[i] = decay * averaged_[i] + (1.0 - decay) * weights[i];
    } else {
        const double count = static_cast<double>(update_count_ + 1);
        for (std::size_t i = 0; i < averaged_.size(); ++i)
            averaged_[i] += (weights[i] - averaged_[i]) / count;
    }
    ++update_count_;
}

/* {
  "責務": "現在の平均重みを返す",
  "引数": [],
  "戻り値": "平均重みへの参照",
  "エラー": "update が0回なら logic_error"
} */
const std::vector<double>& WeightAverager::averaged() const {
    if (update_count_ == 0)
        throw std::logic_error("weight averaging: no weights have been added");
    return averaged_;
}

/* {
  "責務": "受け付けた重みの件数を返す",
  "引数": [],
  "戻り値": "update が受け付けた件数"
} */
std::uint64_t WeightAverager::update_count() const noexcept {
    return update_count_;
}

/* {
  "責務": "成果物の役割が推論用かを返す。推論用は平均重みの成果物だけとする",
  "引数": {
    "role": "判定する成果物の役割"
  },
  "戻り値": "推論用なら true。resume_state と best_checkpoint は false"
} */
bool is_inference_artifact(ArtifactRole role) noexcept {
    return role == ArtifactRole::averaged_checkpoint;
}

/* {
  "責務": "平均重みの成果物のファイル名を作る。CheckpointManager の snapshot 名と同じ形にする",
  "処理": [
    "1: 方式から接頭辞 averaged-ema または averaged-swa を選ぶ",
    "2: 接頭辞・epoch・step・generation を prefix-eEPOCH-sSTEP-GENERATION.ckpt の形で連結する"
  ],
  "引数": {
    "method": "平均の方式",
    "epoch": "保存時の epoch",
    "step": "保存時の optimizer step",
    "generation": "保存世代番号"
  },
  "戻り値": "例: averaged-ema-e1-s4-2.ckpt"
} */
std::string averaged_checkpoint_filename(AveragingMethod method, std::uint64_t epoch, std::uint64_t step,
                                         std::uint64_t generation) {
    const std::string prefix = method == AveragingMethod::ema ? "averaged-ema" : "averaged-swa";
    return prefix + "-e" + std::to_string(epoch) + "-s" + std::to_string(step) + "-" + std::to_string(generation) +
           ".ckpt";
}

} /* namespace kadoka::training */
