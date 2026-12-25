#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::training {

/* {
  "責務": "重み平均の方式を表す",
  "値": {
    "ema": "指数移動平均。新しい重みほど大きく反映する",
    "swa": "update に渡された重みの等重み平均"
  }
} */
enum class AveragingMethod { ema, swa };

/* {
  "責務": "WeightAverager の構成を保持する",
  "フィールド": {
    "method": "平均の方式",
    "ema_decay": "EMAの減衰率。EMAのときだけ使い、(0,1) の開区間の有限値でなければならない。SWAでは検査せず無視する",
    "parameter_count": "重みの要素数。1以上でなければならない"
  },
  "補足": "減衰率に既定値を置かない。適切な値は league rating などの評価結果で決めるため、評価結果の記録と比較は未実装（依存: 評価結果の記録と比較）"
} */
struct AveragingConfig {
    AveragingMethod method;
    double ema_decay;
    std::size_t parameter_count;
};

/* {
  "責務": "学習中に渡された重みから、EMAまたはSWAの平均重みを逐次更新する。I/Oは行わない",
  "フィールド": {
    "config_": "平均の構成",
    "averaged_": "現在の平均重み。update が1回以上呼ばれるまで空",
    "update_count_": "受け付けた重みの件数"
  },
  "副作用": "update でのみ averaged_ と update_count_ を変更する",
  "エラー": "構成が不正なら invalid_argument。update の重み件数不一致・非有限値は invalid_argument（状態は変わらない）"
} */
class WeightAverager {
  public:
    /* {
      "責務": "構成を検査して平均器を作る",
      "処理": [
        "1: parameter_count が 0 でないことを確かめる",
        "2: EMAなら ema_decay が (0,1) の開区間の有限値であることを確かめる"
      ],
      "引数": {
        "config": "平均の構成"
      },
      "戻り値": [],
      "エラー": "構成が不正なら invalid_argument"
    } */
    explicit WeightAverager(AveragingConfig config);

    /* {
      "責務": "1つの重みを平均に反映する",
      "処理": [
        "1: 重み件数と各値の有限性を検査する（不正なら状態を変えない）",
        "2: 1件目は重みをそのまま平均にする",
        "3: EMAは averaged = decay * averaged + (1 - decay) * weights で更新する",
        "4: SWAは n 件目に averaged += (weights - averaged) / n で更新する",
        "5: update_count を1増やす"
      ],
      "引数": {
        "weights": "parameter_count 件の有限な重み"
      },
      "戻り値": [],
      "エラー": "件数不一致または非有限値なら invalid_argument"
    } */
    void update(const std::vector<double>& weights);

    /* {
      "責務": "現在の平均重みを返す",
      "引数": [],
      "戻り値": "平均重みへの参照。update が1回以上必要",
      "エラー": "update が0回なら logic_error"
    } */
    const std::vector<double>& averaged() const;

    /* {
      "責務": "受け付けた重みの件数を返す",
      "引数": [],
      "戻り値": "update が受け付けた件数"
    } */
    std::uint64_t update_count() const noexcept;

  private:
    AveragingConfig config_;
    std::vector<double> averaged_;
    std::uint64_t update_count_;
};

/* {
  "責務": "成果物の役割を表す。resume state と推論用成果物を区別するために使う",
  "値": {
    "resume_state": "optimizer・scheduler・乱数などを含み、学習の再開に使う状態",
    "best_checkpoint": "CheckpointManager が保存する best。完全な学習状態を含む",
    "averaged_checkpoint": "EMAまたはSWAで作る平均重みの成果物"
  }
} */
enum class ArtifactRole { resume_state, best_checkpoint, averaged_checkpoint };

/* {
  "責務": "成果物の役割が推論用かを返す。推論用は平均重みの成果物だけとする",
  "引数": {
    "role": "判定する成果物の役割"
  },
  "戻り値": "推論用なら true。resume_state と best_checkpoint は false"
} */
bool is_inference_artifact(ArtifactRole role) noexcept;

/* {
  "責務": "平均重みの成果物のファイル名を作る。CheckpointManager の snapshot 名と同じ形にする",
  "処理": [
    "1: 方式から接頭辞 averaged-ema または averaged-swa を選ぶ",
    "2: 接頭辞・epoch・step・generation を CheckpointManager と同じ形式で連結する"
  ],
  "引数": {
    "method": "平均の方式",
    "epoch": "保存時の epoch",
    "step": "保存時の optimizer step",
    "generation": "保存世代番号"
  },
  "戻り値": "例: averaged-ema-e1-s4-2.ckpt",
  "補足": "best 用の名前とは接頭辞が異なるため、同じ step でも別ファイルになる"
} */
std::string averaged_checkpoint_filename(AveragingMethod method, std::uint64_t epoch, std::uint64_t step,
                                         std::uint64_t generation);

} /* namespace kadoka::training */
