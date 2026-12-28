#pragma once

#include "kadoka/diffu_search/dataset.hpp"
#include "kadoka/diffu_search/diffusion.hpp"

#include <iosfwd>

namespace kadoka::diffu_search {

/*
{ "責務": { "ModelConfig": "denoiser と学習の設定" },
  "フィールド": { "spec": "系列の構成", "width": "埋め込み幅", "hidden": "FFN の幅", "diffusion_steps": "学習の時刻数 T", "one_step": "true なら未来を使わない one-step baseline（horizon=1・a0 は常に MASK）", "learning_rate": "Adagrad の学習率", "current_action_weight": "現在手 a0 の損失の重み", "seed": "初期値と雑音の種" } }
*/
struct ModelConfig {
    SequenceSpec spec{};
    int width{16};
    int hidden{32};
    int diffusion_steps{20}; // 仮の値（#444）
    bool one_step{false};
    double learning_rate{0.05};        // 仮の値（#444）
    double current_action_weight{4.0}; // 仮の値（#444）
    std::uint64_t seed{1};
};

/*
{ "責務": { "Denoiser": "双方向 self-attention 1層で x0 を予測する離散拡散の denoise モデル" },
  "フィールド": { "config_": "設定", "slots_": "全位置の意味", "schedule_": "雑音 schedule", "params_": "全重みの平坦な配列", "accumulated_": "Adagrad の二乗和" } }
*/
class Denoiser {
  public:
    /*
    { "責務": { "Denoiser": "設定を検査して重みを初期化する" }, "処理": ["小さい一様乱数で初期化する"],
      "引数": { "config": "モデル設定" }, "戻り値": [], "エラー": { "std::invalid_argument": "設定が不正" } }
    */
    explicit Denoiser(const ModelConfig& config);

    /*
    { "責務": { "config": "設定を返す" }, "処理": ["参照を返す"], "引数": {}, "戻り値": { "config": "設定" } }
    */
    [[nodiscard]] const ModelConfig& config() const noexcept {
        return config_;
    }

    /*
    { "責務": { "schedule": "雑音 schedule を返す" }, "処理": ["参照を返す"], "引数": {}, "戻り値": { "schedule": "schedule" } }
    */
    [[nodiscard]] const Schedule& schedule() const noexcept {
        return schedule_;
    }

    /*
    { "責務": { "future_offset": "未来部分の開始位置を返す" }, "処理": ["条件の長さを返す"], "引数": {}, "戻り値": { "offset": "開始位置" } }
    */
    [[nodiscard]] std::size_t future_offset() const noexcept {
        return offset_;
    }

    /*
    { "責務": { "future_size": "未来部分の長さを返す" }, "処理": ["全長から条件の長さを引く"], "引数": {}, "戻り値": { "size": "長さ" } }
    */
    [[nodiscard]] std::size_t future_size() const noexcept {
        return slots_.size() - offset_;
    }

    /*
    { "責務": { "future_range": "未来の位置 i で使える語彙の範囲を返す" }, "処理": ["位置の種類から引き、END を末尾の候補に足す"],
      "引数": { "i": "未来内の位置" }, "戻り値": { "tokens": "候補の語彙ID" } }
    */
    [[nodiscard]] std::vector<int> future_range(std::size_t i) const;

    /*
    { "責務": { "predict": "破損した系列から、未来の各位置の x0 分布を予測する" },
      "処理": ["埋め込み、self-attention、FFN を順に計算する", "位置ごとに候補内の softmax を取る"],
      "引数": { "condition": "条件token（固定）", "noisy_future": "時刻 t の未来token", "t": "時刻 1..T" },
      "戻り値": { "probability": "未来の位置ごとの、future_range の順の分布" }, "エラー": { "std::invalid_argument": "長さや時刻が不正" } }
    */
    [[nodiscard]] std::vector<std::vector<double>> predict(const std::vector<int>& condition,
                                                           const std::vector<int>& noisy_future, int t) const;

    /*
    { "責務": { "corrupt_future": "未来だけを時刻 t まで破損する" }, "処理": ["one_step では全て MASK にする"],
      "引数": { "future": "正しい未来token", "t": "時刻", "rng": "乱数" }, "戻り値": { "noisy": "破損した未来" } }
    */
    [[nodiscard]] std::vector<int> corrupt_future(const std::vector<int>& future, int t, std::mt19937_64& rng) const;

    /*
    { "責務": { "loss_and_gradient": "与えた破損系列の交差エントロピーと勾配を求める" },
      "処理": ["順伝播する", "未来の位置だけに損失を置き、逆伝播する"],
      "引数": { "example": "系列例", "noisy_future": "破損した未来", "t": "時刻", "gradient": "出力先（null なら損失だけ）" },
      "戻り値": { "loss": "重み付き平均の損失" }, "エラー": { "std::invalid_argument": "長さや時刻が不正" } }
    */
    [[nodiscard]] double loss_and_gradient(const Example& example, const std::vector<int>& noisy_future, int t,
                                           std::vector<double>* gradient) const;

    /*
    { "責務": { "train_epoch": "全例を1回ずつ学習する（自己対局の追加学習にも使う）" },
      "処理": ["順序を混ぜる", "例ごとに時刻を選び破損させ、Adagrad で更新する"],
      "引数": { "examples": "学習例（空不可）", "rng": "乱数" }, "戻り値": { "loss": "平均損失" },
      "副作用": { "params_": "更新する" }, "エラー": { "std::invalid_argument": "例が空か形が合わない" } }
    */
    double train_epoch(const std::vector<Example>& examples, std::mt19937_64& rng);

    /*
    { "責務": { "parameters": "重み配列への参照を返す（検査用）" }, "処理": ["参照を返す"], "引数": {}, "戻り値": { "params": "重み" } }
    */
    [[nodiscard]] std::vector<double>& parameters() noexcept {
        return params_;
    }

    /*
    { "責務": { "save": "設定と重みを text で保存する" }, "処理": ["16進の浮動小数点で書き、完全に復元できるようにする"],
      "引数": { "output": "出力先" }, "戻り値": [] }
    */
    void save(std::ostream& output) const;

    /*
    { "責務": { "load": "save の形式からモデルを復元する" }, "処理": ["識別子、設定、重みの数を検査する"],
      "引数": { "input": "入力元" }, "戻り値": { "model": "復元したモデル" }, "エラー": { "std::invalid_argument": "形式が不正" } }
    */
    [[nodiscard]] static Denoiser load(std::istream& input);

  private:
    ModelConfig config_;
    std::vector<Slot> slots_;
    std::size_t offset_{0};
    Schedule schedule_;
    std::vector<double> params_;
    std::vector<double> accumulated_;
};

} // namespace kadoka::diffu_search
