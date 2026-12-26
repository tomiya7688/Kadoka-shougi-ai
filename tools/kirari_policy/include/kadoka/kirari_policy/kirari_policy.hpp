#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::kirari {

// 履歴長 H の上限。入力幅と計算量を有限に保つための安全側の上限（#469）
inline constexpr std::uint32_t kMaxHistoryLength = 64;

// 方策 logit から着手を選ぶ方式
/*
{
  "責務": { "KirariSelection": "候補の logit から 1 手を決める方式を表す" },
  "値": {
    "Argmax": "合法手の中で logit が最大の手を選ぶ。同点は手の並びが先の手",
    "SampleTopK": "logit の上位 top_k 手から温度付き softmax で seed 付きに 1 手抽出する"
  },
  "補足": ["既定は Argmax。SampleTopK は近い候補からの抽出を別設定として用意する（#469）"]
}
*/
enum class KirariSelection : std::uint8_t {
    Argmax,
    SampleTopK,
};

/*
{
  "責務": { "KirariPolicyConfig": "軽量 Policy の入力幅、初期重み、着手選択の設定を保持する" },
  "フィールド": {
    "seed": "初期重みと SampleTopK の抽出に使う種。同じ設定なら同じ重みになる（暫定 #469）",
    "history_length": "使う直近の遷移数 H。0 は現局面のみの対照。上限は kMaxHistoryLength（暫定 #469）",
    "hidden_dim": "隠れ層の幅。1 以上 256 以下（暫定 #469）",
    "init_scale": "初期重みを ±init_scale の一様乱数にする。0 なら全 logit が 0 になり同点の確認に使う（暫定 #469）",
    "selection": "着手選択の方式",
    "top_k": "SampleTopK で抽出対象にする上位手数。1 以上（暫定 #469）",
    "temperature": "SampleTopK の softmax 温度。正の有限値（暫定 #469）",
    "intuition_margin": "最良手と次善手の logit 差がこの値以上なら「確か」と記録する閾値（暫定 #469）"
  },
  "補足": [
    "重みの保存と読込は kirari_model.hpp で行う。学習の本体（実データ）は未達（#469）。既定の重みは seed と init_scale から作る未学習の値",
    "全ての既定値は実測前の仮の値であり、学習と検証で調整する（#469）"
  ]
}
*/
struct KirariPolicyConfig {
    std::uint64_t seed{1};
    std::uint32_t history_length{8};
    std::uint32_t hidden_dim{16};
    double init_scale{0.1};
    KirariSelection selection{KirariSelection::Argmax};
    std::uint32_t top_k{3};
    double temperature{1.0};
    double intuition_margin{0.5};
};

/*
{
  "責務": { "SparseEntry": "疎な入力の 1 成分（添字と値）を保持する" },
  "フィールド": {
    "index": "入力ベクトル上の添字",
    "value": "その成分の値。盤・移動の one-hot は 1、持ち駒の枚数は枚数 / 4"
  }
}
*/
struct SparseEntry {
    std::uint32_t index{0};
    double value{1.0};
};

// 着手入力の幅。from（82）、to（81）、駒種（14）、成り（1）、捕獲駒種（14）の合計
inline constexpr std::size_t kMoveInputDim = 192;

/*
{
  "責務": { "input_dimension": "履歴長 H の入力全体の幅を返す" },
  "引数": { "history_length": "直近の遷移数 H" },
  "戻り値": { "dimension": "現局面の成分と H 個の遷移スロットを合わせた幅" },
  "補足": ["各遷移スロットは移動先・移動元・捕獲・成り・手番・存在・欠損の成分を持つ"]
}
*/
[[nodiscard]] std::size_t input_dimension(std::uint32_t history_length);

/*
{
  "責務": { "build_position_input": "現局面と直近 H 手の遷移から、局面側の疎な入力を作る" },
  "処理": [
    "手番側を自分、相手を敵として盤上の駒を 28 種の one-hot にする",
    "持ち駒を自分と相手の 7 種ずつの枚数（÷4）にする",
    "直近 H 個の遷移を新しい順に読み、解析できない組と履歴不足は欠損成分にする"
  ],
  "引数": {
    "position": "現局面。履歴の末尾と一致すること",
    "history": "初期局面から現局面までの局面列。末尾は position",
    "history_length": "使う遷移数 H"
  },
  "戻り値": { "entries": "非ゼロの成分の列。添字は input_dimension(H) 未満" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が position と一致しない" },
  "補足": [
    "未来の局面は読まず、履歴の窓より古い局面も読まない",
    "手番を基準にした表現なので、先後を反転した同形の局面は同じ入力になる"
  ]
}
*/
[[nodiscard]] std::vector<SparseEntry> build_position_input(const Position& position, std::span<const Position> history,
                                                            std::uint32_t history_length);

/*
{
  "責務": { "build_move_input": "現局面で着手する手を、疎な入力（移動元・移動先・駒種・成り・捕獲駒）にする" },
  "処理": [
    "移動元が無ければ打ちとして移動元の成分を 81 に置く",
    "移動先、動かす駒種、成り、取る駒があれば取る駒種を成分にする"
  ],
  "引数": {
    "position": "着手前の局面",
    "move": "合法手として生成された手"
  },
  "戻り値": { "entries": "非ゼロの成分の列。添字は kMoveInputDim 未満" }
}
*/
[[nodiscard]] std::vector<SparseEntry> build_move_input(const Position& position, const Move& move);

/*
{
  "責務": { "KirariWeights": "方策の重みの値を、保存・読込・取り込みの単位として保持する" },
  "フィールド": {
    "history_length": "使う遷移数 H。読込時に設定の H と一致する必要がある",
    "hidden_dim": "隠れ層の幅",
    "input_dim": "局面側の入力幅。input_dimension(H) と一致する必要がある",
    "w_input": "隠れ層 × 局面入力幅の重み（行優先）",
    "w_move": "隠れ層 × 着手入力幅の重み（行優先）",
    "bias": "隠れ層のバイアス",
    "out": "出力層の重み"
  },
  "補足": ["値はすべて有限であること。形と値の検査は KirariPolicyNetwork::import_weights が行う（#469）"]
}
*/
struct KirariWeights {
    std::uint32_t history_length{0};
    std::uint32_t hidden_dim{0};
    std::size_t input_dim{0};
    std::vector<double> w_input;
    std::vector<double> w_move;
    std::vector<double> bias;
    std::vector<double> out;
};

/*
{
  "責務": { "KirariPolicyNetwork": "疎な入力を受けて、各合法手の方策 logit を返す 1 隠れ層の軽量ネットワーク" },
  "処理": [
    "局面側の入力から隠れ層の前活性を 1 回だけ作る",
    "各手ごとに手の成分を足し、tanh を通して出力層で logit にする"
  ],
  "フィールド": {
    "history_length_": "使う遷移数 H",
    "hidden_": "隠れ層の幅",
    "input_dim_": "局面側の入力幅",
    "w_input_": "隠れ層 × 局面入力幅の重み（行優先）",
    "w_move_": "隠れ層 × 着手入力幅の重み（行優先）",
    "bias_": "隠れ層のバイアス（0 で初期化）",
    "out_": "出力層の重み"
  },
  "補足": [
    "重みは seed と init_scale から決まる未学習の値（#469）",
    "出力層のバイアスは全手に同じ値を足すため省く"
  ]
}
*/
class KirariPolicyNetwork {
  public:
    /*
    {
      "責務": { "KirariPolicyNetwork": "設定から未学習の重みを作る" },
      "処理": ["設定を検証し、seed から splitmix64 で重みを ±init_scale に一様に作る"],
      "引数": { "config": "入力幅・隠れ層・初期重みの設定" },
      "エラー": { "std::invalid_argument": "設定が範囲外" }
    }
    */
    explicit KirariPolicyNetwork(const KirariPolicyConfig& config);

    /*
    {
      "責務": { "score_moves": "合法手の列それぞれの方策 logit を返す" },
      "処理": [
        "局面側の入力を作り、隠れ層の前活性を作る",
        "各手について着手入力を作り、隠れ層を通して logit を作る"
      ],
      "引数": {
        "position": "現局面",
        "history": "局面履歴。末尾は position",
        "moves": "Core の合法手の列。順序を保ったまま logit を返す"
      },
      "戻り値": { "logits": "moves と同じ長さの logit 列" },
      "エラー": { "std::invalid_argument": "履歴が不正" }
    }
    */
    [[nodiscard]] std::vector<double> score_moves(const Position& position, std::span<const Position> history,
                                                  const std::vector<Move>& moves) const;

    /*
    {
      "責務": { "history_length": "使う遷移数 H を返す" },
      "戻り値": { "history_length": "設定どおりの H" }
    }
    */
    [[nodiscard]] std::uint32_t history_length() const noexcept;

    /*
    {
      "責務": { "hidden_dim": "隠れ層の幅を返す" },
      "戻り値": { "hidden_dim": "設定どおりの隠れ層の幅" }
    }
    */
    [[nodiscard]] std::uint32_t hidden_dim() const noexcept;

    /*
    {
      "責務": { "export_weights": "現在の重みを値の集まりとして複製する" },
      "処理": ["H・隠れ層の幅・入力幅と各重みを KirariWeights に写す"],
      "戻り値": { "weights": "保存や読込に使える重みの複製" }
    }
    */
    [[nodiscard]] KirariWeights export_weights() const;

    /*
    {
      "責務": { "import_weights": "保存済みの重みを取り込み、現在の重みを置き換える" },
      "処理": [
        "H・隠れ層の幅・入力幅が現在のネットワークと一致するかを確かめる",
        "各配列の長さと、すべての値が有限であることを確かめる",
        "検査を通った時だけ重みを置き換える"
      ],
      "引数": { "weights": "取り込む重み" },
      "副作用": { "重み": "検査に通った時だけ置き換わる。失敗時は変わらない" },
      "エラー": { "std::invalid_argument": "形、または値が現在のネットワークと合わない" }
    }
    */
    void import_weights(const KirariWeights& weights);

    /*
    {
      "責務": { "train_ce_step": "1 局面の教師手に対する交差エントロピー損失で、重みを確率的勾配降下により 1 回更新する" },
      "処理": [
        "局面側の入力と各合法手の入力を作り、隠れ層と出力層の順伝播で logit を求める",
        "softmax の確率から損失 −log p(教師手) と、各重みの勾配を逆伝播で求める",
        "勾配をすべて求めた後で、学習率を掛けて重みを 1 回だけ減らす"
      ],
      "引数": {
        "position": "現局面",
        "history": "局面履歴。末尾は position",
        "moves": "Core の合法手の列。空でないこと",
        "target": "教師手の moves 内の添字",
        "learning_rate": "正の有限値"
      },
      "戻り値": { "loss": "更新前の損失（0 以上）" },
      "副作用": { "重み": "1 回更新される" },
      "エラー": { "std::invalid_argument": "合法手が空、教師手の添字が範囲外、学習率が不正、履歴が不正" },
      "補足": [
        "softmax は logit の最大値を引いて計算する",
        "出力層のバイアスは含めない（score_moves と同じ形）",
        "学習の本体（データの読込や長時間の反復）は含めない（#469）"
      ]
    }
    */
    double train_ce_step(const Position& position, std::span<const Position> history, const std::vector<Move>& moves,
                         std::size_t target, double learning_rate);

  private:
    std::uint32_t history_length_{0};
    std::size_t hidden_{0};
    std::size_t input_dim_{0};
    std::vector<double> w_input_;
    std::vector<double> w_move_;
    std::vector<double> bias_;
    std::vector<double> out_;
};

/*
{
  "責務": { "KirariPolicyEngine": "軽量 Policy で合法手から 1 手を選ぶ Core 向けの Engine（名前は kirari_policy）" },
  "処理": [
    "根が終局なら指さずに理由を info へ書く",
    "合法手を Core で列挙し、Policy の logit を計算する",
    "選択方式に従って合法手から 1 手を返す。深い探索はしない"
  ],
  "フィールド": {
    "config_": "設定",
    "network_": "未学習の軽量 Policy",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "探索予算（node_limit、time_limit）は使わない。nodes は評価した合法手の数",
    "千日手になる手は除外する。全手が除外される時の扱いは仮の既定（全手から選ぶ。#469）。窓より前の反復は見ない（#469）。終局判定は Core の adjudicate_terminal_position に従う",
    "履歴つき要求では直近 H 手を使い、履歴なしの search では現局面だけを使う"
  ]
}
*/
class KirariPolicyEngine final : public Engine {
  public:
    /*
    {
      "責務": { "KirariPolicyEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "入力幅・重み・選択方式の設定" },
      "エラー": { "std::invalid_argument": "設定が範囲外" }
    }
    */
    explicit KirariPolicyEngine(KirariPolicyConfig config = {});

    /*
    {
      "責務": { "KirariPolicyEngine": "設定と、読込または fallback で得た方策ネットワークを受けて Engine を作る" },
      "処理": ["network を内部へ移し、設定の H と隠れ層の幅が一致するかを確かめる"],
      "引数": {
        "config": "入力幅・選択方式などの設定。ID の hash に使う",
        "network": "設定の H と隠れ層の幅に一致する方策（重みは取り込み済み）"
      },
      "エラー": { "std::invalid_argument": "network の H または隠れ層の幅が config と一致しない" },
      "補足": ["重みの hash への影響は無い（学習済み重みは hash に入れない。#469）"]
    }
    */
    KirariPolicyEngine(KirariPolicyConfig config, KirariPolicyNetwork network);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "kirari_policy" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。現局面だけを履歴とみなして方策で 1 手を選ぶ" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "時間・ノード・深さの上限。使わない"
      },
      "戻り値": { "result": "best_move は合法手。info に停止理由と trace を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理し、直近 H 手の遷移を方策の入力にする" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は中断される" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

    /*
    {
      "責務": { "config": "設定を読み取り専用で返す" },
      "戻り値": { "config": "この Engine の設定" }
    }
    */
    [[nodiscard]] const KirariPolicyConfig& config() const noexcept;

  private:
    /*
    {
      "責務": { "decide": "履歴を受けて方策で 1 手を選ぶ探索本体" },
      "処理": [
        "根の終局を確かめ、合法手を列挙して先頭を fallback にする",
        "中断旗が立っていれば fallback を返す",
        "方策 logit を計算し、選択方式で 1 手を選ぶ",
        "直近の遷移と logit 差から直感の trace を info に書く"
      ],
      "引数": {
        "position": "探索対象の局面",
        "history": "局面履歴。末尾は position"
      },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult decide(const Position& position, std::span<const Position> history) const;

    KirariPolicyConfig config_;
    KirariPolicyNetwork network_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::kirari
