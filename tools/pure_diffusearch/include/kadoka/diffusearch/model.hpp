#pragma once

#include "kadoka/diffusearch/sequence.hpp"
#include "kadoka/diffusearch/tokenizer.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::diffusearch {

/*
{
  "責務": { "ComputeRequest": "学習で使う計算装置の希望を表す" },
  "フィールド": { "Auto": "GPU が使えれば GPU、無ければ CPU（既定）", "Cpu": "CPU を指定", "Gpu": "GPU を希望（使えなければ CPU へ戻す）" }
}
*/
enum class ComputeRequest : std::uint8_t { Auto, Cpu, Gpu };

/*
{
  "責務": { "ComputeKind": "実際に使う計算装置を表す" },
  "フィールド": { "Cpu": "CPU（スレッド並列）", "Gpu": "GPU" }
}
*/
enum class ComputeKind : std::uint8_t { Cpu, Gpu };

/*
{
  "責務": { "DeviceSelection": "計算装置の選択結果を保持する" },
  "フィールド": { "kind": "選んだ装置", "fell_back": "希望した装置が使えず CPU へ戻したか", "reason": "選択理由（記録用）", "workers": "CPU 並列のスレッド数（1 以上）" }
}
*/
struct DeviceSelection {
    ComputeKind kind{ComputeKind::Cpu};
    bool fell_back{false};
    std::string reason;
    unsigned workers{1};
};

/*
{
  "責務": { "gpu_backend_available": "この実行ファイルに GPU 計算の裏側が組み込まれているかを返す" },
  "戻り値": { "available": "現状は常に false。GPU 版の計算核は未実装のため CPU を使う（#444）" }
}
*/
[[nodiscard]] bool gpu_backend_available() noexcept;

/*
{
  "責務": { "select_compute_device": "希望と GPU の可否から、学習に使う装置とスレッド数を自動で決める" },
  "処理": [
    "Cpu 指定なら CPU",
    "Auto は GPU が使えれば GPU、使えなければ CPU（fell_back は false）",
    "Gpu 指定で GPU が使えなければ CPU へ戻し、fell_back を true にする",
    "スレッド数は指定が 0 なら hardware_threads（0 のときは 1）、上限 16"
  ],
  "引数": { "request": "希望", "gpu_available": "GPU が使えるか", "hardware_threads": "利用できる論理コア数", "requested_workers": "スレッド数の指定（0 は自動）" },
  "戻り値": { "selection": "選択結果" }
}
*/
[[nodiscard]] DeviceSelection select_compute_device(ComputeRequest request, bool gpu_available,
                                                    unsigned hardware_threads, unsigned requested_workers);

/*
{
  "責務": { "absorbing_transition_probability": "吸収型 categorical diffusion の 1 トークンの遷移確率 Q を返す" },
  "処理": [
    "MASK 以外のトークンは、確率 1-beta でそのまま、確率 beta で MASK へ遷移する",
    "MASK は常に MASK のまま（吸収状態）"
  ],
  "引数": { "from": "遷移前のトークン", "to": "遷移後のトークン", "beta": "破損確率 [0,1]（時刻 t のとき t）" },
  "戻り値": { "probability": "遷移確率。from を固定した行の総和は 1" },
  "補足": ["遷移行列・noise schedule は原実装との照合が未完了（#444）。ここは吸収型・線形 schedule の自前実装"]
}
*/
[[nodiscard]] double absorbing_transition_probability(Token from, Token to, double beta);

/*
{
  "責務": { "MixingKind": "スロット間の情報の混ぜ方を表す" },
  "フィールド": { "Mean": "他の全スロットの埋め込みの一様平均を線形変換する（既定・軽量）", "Attention": "全スロットに対する単一ヘッドの双方向 self-attention" },
  "補足": ["Attention は計算量がスロット数の 2 乗になる。既定は CPU で軽い Mean（#444）"]
}
*/
enum class MixingKind : std::uint8_t { Mean, Attention };

/*
{
  "責務": { "DiffusionModelConfig": "拡散モデルの構成（未来系列の配置と幅）を保持する" },
  "フィールド": { "layout": "未来系列の配置", "hidden": "隠れ幅 d（4 以上）", "seed": "重み初期化の seed", "history_moves": "現在局面の文脈へ加える直前の手数（0 は履歴を使わない。上限 kMaxHistoryMoves）", "mixing": "スロット間の混ぜ方" },
  "補足": ["幅・horizon は同予算比較のために設定化している（既定値は暫定、#444）"]
}
*/
struct DiffusionModelConfig {
    FutureLayout layout{};
    std::uint32_t hidden{16};
    std::uint64_t seed{1};
    MixingKind mixing{MixingKind::Mean};
    std::uint32_t history_moves{0};
};

/*
{
  "責務": { "ForwardCache": "1 回の順伝播の中間値（逆伝播と分布計算で使う）を保持する" },
  "フィールド": { "slots": "スロット数", "context": "現在局面の文脈ベクトル c", "sum_embedding": "未来トークンの埋め込みの総和 S", "pre": "活性化前の値 z（slots x d）", "hidden": "活性化後の値 h（slots x d）", "input": "attention の入力 x（slots x d）", "query・key・value": "attention の射影（slots x d）", "attention": "attention の重み（slots x slots）" }
}
*/
struct ForwardCache {
    std::size_t slots{0};
    std::vector<float> context;
    std::vector<float> sum_embedding;
    std::vector<float> pre;
    std::vector<float> hidden;
    std::vector<float> input;
    std::vector<float> query;
    std::vector<float> key;
    std::vector<float> value;
    std::vector<float> attention;
};

/*
{
  "責務": { "LegalityTarget": "整合性 loss で使う、各手の教師局面の合法手トークンと重みを保持する" },
  "フィールド": { "plies": "手ごとの合法手トークン列。空の手は対象外", "weight": "整合性 loss の重み" }
}
*/
struct LegalityTarget {
    std::vector<std::vector<std::array<Token, kMoveTokens>>> plies;
    float weight{0.0F};
};

/*
{
  "責務": { "build_legality_target": "教師系列を Core で順に再生し、各手の局面の合法手トークンを集める" },
  "引数": { "record": "教師系列", "layout": "系列の配置" },
  "戻り値": { "target": "合法手トークン。終局・不合法な手以降は空。重みは 0（呼び出し側が設定）" }
}
*/
[[nodiscard]] LegalityTarget build_legality_target(const SequenceRecord& record, const FutureLayout& layout);

/*
{
  "責務": { "DiffusionModel": "現在局面を条件に未来系列の各スロットのトークン分布を出す、双方向混合つきの小さな離散拡散モデル" },
  "処理": [
    "現在局面 s0 は 96 トークンの埋め込みの和で文脈 c にする（固定し、破損しない）",
    "各スロットは c・位置・自身のトークン・他の全スロットの平均の線形変換（双方向の混合）を足し、ReLU を通す",
    "スロットの種類ごとに許される語彙の上だけで softmax する"
  ],
  "フィールド": { "config_": "構成", "params_": "全パラメータの一続きの配列（埋め込み・位置・混合・出力）" },
  "補足": [
    "混ぜ方は MixingKind で選ぶ。Mean は簡易版、Attention は単層・単一ヘッドで、原実装の Transformer とは規模が違う（#444）",
    "パラメータの並びは serialize で保存できる"
  ]
}
*/
class DiffusionModel {
  public:
    /*
    {
      "責務": { "DiffusionModel": "構成から重みを seed 付きで初期化したモデルを作る" },
      "引数": { "config": "構成" },
      "エラー": { "std::invalid_argument": "hidden が 4 未満、または horizon が 0" }
    }
    */
    explicit DiffusionModel(DiffusionModelConfig config = {});

    /*
    {
      "責務": { "config": "構成を返す" },
      "戻り値": { "config": "構成の参照" }
    }
    */
    [[nodiscard]] const DiffusionModelConfig& config() const noexcept;

    /*
    {
      "責務": { "parameters": "パラメータ配列を返す（学習器と保存が使う）" },
      "戻り値": { "params": "全パラメータ" }
    }
    */
    [[nodiscard]] std::vector<float>& parameters() noexcept;
    [[nodiscard]] const std::vector<float>& parameters() const noexcept;

    /*
    {
      "責務": { "forward": "現在局面と（部分的に MASK の）未来系列から、各スロットの中間値を計算する" },
      "引数": { "root": "現在局面の 96 トークン", "tokens": "未来系列（スロット数ぶん。MASK 可）", "history": "履歴トークン（空は全て PAD 扱い。history_moves が 0 なら無視）", "cache": "結果の格納先" },
      "副作用": { "cache": "上書きされる" },
      "エラー": { "std::invalid_argument": "個数が違う、または範囲外のトークンを含む" }
    }
    */
    void forward(std::span<const Token> root, std::span<const Token> tokens, ForwardCache& cache,
                 std::span<const Token> history = {}) const;

    /*
    {
      "責務": { "slot_probabilities": "1 スロットのトークン分布を返す" },
      "引数": { "cache": "forward の結果", "slot": "スロット番号", "probs": "出力。allowed_tokens(種類) と同じ並びの確率" },
      "副作用": { "probs": "上書きされる" }
    }
    */
    void slot_probabilities(const ForwardCache& cache, std::size_t slot, std::vector<float>& probs) const;

    /*
    {
      "責務": { "accumulate_gradient": "MASK を復元する損失とパラメータの勾配を加算する" },
      "処理": ["noisy が MASK で slot_weight が正のスロットだけ、target との交差エントロピーを重み付きで足す", "逆伝播で勾配を grad へ加算する"],
      "引数": { "root": "現在局面", "noisy": "破損した未来系列", "target": "正解の未来系列", "slot_weight": "スロットごとの損失の重み", "cache": "作業領域", "history": "履歴トークン", "legality": "整合性 loss の対象（無ければ nullptr）。MASK の着手スロットで合法手の確率の和を高める", "grad": "勾配の加算先（パラメータと同じ長さ）" },
      "戻り値": { "loss": "重み付き損失の合計" },
      "エラー": { "std::invalid_argument": "長さが違う、または target が種類の語彙に無い" }
    }
    */
    double accumulate_gradient(std::span<const Token> root, std::span<const Token> noisy, std::span<const Token> target,
                               std::span<const float> slot_weight, ForwardCache& cache, std::vector<float>& grad,
                               std::span<const Token> history = {}, const LegalityTarget* legality = nullptr) const;

    /*
    {
      "責務": { "serialize": "構成と重みを 1 つの文字列（リトルエンディアン前提の二進）に保存する" },
      "戻り値": { "bytes": "保存形式" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize": "serialize の出力からモデルを復元する" },
      "引数": { "bytes": "保存形式" },
      "戻り値": { "model": "復元したモデル" },
      "エラー": { "std::invalid_argument": "形式・長さが不正" }
    }
    */
    [[nodiscard]] static DiffusionModel deserialize(std::string_view bytes);

    /*
    {
      "責務": { "fingerprint": "構成と重みの指紋（FNV-1a、16 桁の 16 進）を返す" },
      "戻り値": { "fingerprint": "同じ構成・重みなら同じ文字列" }
    }
    */
    [[nodiscard]] std::string fingerprint() const;

  private:
    DiffusionModelConfig config_;
    std::vector<float> params_;
    std::size_t off_state_{0};
    std::size_t off_hand_{0};
    std::size_t off_turn_{0};
    std::size_t off_token_{0};
    std::size_t off_pos_{0};
    std::size_t off_mix_{0};
    std::size_t off_out_{0};
    std::size_t off_bias_{0};
    std::size_t off_history_{0};
};

/*
{
  "責務": { "TrainConfig": "学習の設定を保持する" },
  "フィールド": {
    "epochs": "エポック数", "batch_size": "ミニバッチの系列数", "learning_rate": "Adam の学習率", "seed": "破損・並べ替えの seed",
    "min_mask_ratio": "破損率 t の下限（t は [min, 1] の一様）", "inverse_t_weight": "損失を 1/t で重み付けるか（吸収型 ELBO の重み）",
    "action_weight": "着手スロットの損失の重み（現在手の精度を優先する、暫定、#444）", "compute": "計算装置の希望",
    "workers": "CPU 並列のスレッド数（0 は自動）", "chunk_size": "勾配の和を取る固定の塊の大きさ（スレッド数に依らず結果を同じにする）",
    "legality_weight": "整合性 loss の重み（0 は無効、比較用の拡張）", "gradient_clip": "勾配のノルム上限（0 以下は無効）"
  }
}
*/
struct TrainConfig {
    std::uint32_t epochs{8};
    std::uint32_t batch_size{16};
    float learning_rate{0.01F};
    std::uint64_t seed{1};
    double min_mask_ratio{0.05};
    bool inverse_t_weight{false};
    float action_weight{8.0F};
    ComputeRequest compute{ComputeRequest::Auto};
    unsigned workers{0};
    std::uint32_t chunk_size{4};
    float gradient_clip{5.0F};
    float legality_weight{0.0F};
};

/*
{
  "責務": { "TrainReport": "学習の結果を保持する" },
  "フィールド": { "device": "使った計算装置", "epoch_loss": "エポックごとの平均損失", "samples": "学習に使った系列数", "steps": "更新回数" }
}
*/
struct TrainReport {
    DeviceSelection device;
    std::vector<double> epoch_loss;
    std::size_t samples{0};
    std::size_t steps{0};
};

/*
{
  "責務": { "train_model": "系列を吸収型の離散拡散で破損させ、復元損失でモデルを学習する（CPU・GPU の自動選択つき）" },
  "処理": [
    "計算装置を自動で選ぶ（GPU が使えなければ CPU のスレッド並列）",
    "各系列に破損率 t を引き、未来の各トークンを確率 t で MASK にする。現在局面は破損しない",
    "固定の大きさの塊ごとに勾配を計算し、塊の順に足して Adam で更新する（スレッド数に依らず再現する）"
  ],
  "引数": { "model": "学習するモデル（更新される）", "records": "系列", "indices": "学習に使う系列の添字", "config": "学習の設定" },
  "戻り値": { "report": "学習の記録" },
  "副作用": { "model": "重みが更新される" },
  "エラー": { "std::invalid_argument": "indices が空、系列がモデルの配置と合わない、または設定が不正" },
  "補足": ["系列の出典が教師 PV・観測棋譜・架空棋譜のどれかは SequenceRecord に残り、学習はそれを混ぜるかを呼び出し側で選ぶ"]
}
*/
[[nodiscard]] TrainReport train_model(DiffusionModel& model, std::span<const SequenceRecord> records,
                                      std::span<const std::size_t> indices, const TrainConfig& config);

} // namespace kadoka::shogi::diffusearch
