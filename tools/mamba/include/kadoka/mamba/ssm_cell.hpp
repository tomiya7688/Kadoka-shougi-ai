#pragma once

// 選択的状態空間モデル（SSM）の1段更新と、固定サイズの再帰状態を提供する。
// 依存: 標準ライブラリのみ

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace kadoka::mamba {

/*
{
  "責務": { "SsmConfig": "SSM の大きさ（入力次元・チャンネル数・状態次元）を表す" },
  "フィールド": {
    "input_dim": "1段の入力トークンの次元",
    "channels": "チャンネル数 D。出力次元でもある",
    "state_dim": "チャンネルごとの状態次元 N"
  },
  "補足": ["値の検査は SelectiveSsm の構築時に行う。状態の総数は channels × state_dim"]
}
*/
struct SsmConfig {
    std::size_t input_dim{82};
    std::size_t channels{8};
    std::size_t state_dim{8};
};

class SelectiveSsm;

/*
{
  "責務": { "SsmState": "固定サイズの再帰状態を表す値型。コピーが clone になる" },
  "フィールド": { "h_": "状態の実数列。大きさは channels × state_dim で、履歴の長さによらない" },
  "補足": [
    "代入とコピーは値として行うため、分岐は clone で表せる",
    "状態の作成は SelectiveSsm を通す"
  ]
}
*/
class SsmState {
  public:
    /*
    {
      "責務": { "values": "状態の実数列を読み取り専用で返す（保存と比較に使う）" },
      "引数": {},
      "戻り値": { "values": "状態の実数列" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const std::vector<float>& values() const noexcept {
        return h_;
    }

    /*
    {
      "責務": { "hash": "状態の実数列のビット表現から 64 ビットのハッシュを求める（同一性の比較と記録に使う）" },
      "処理": [
        "各実数のビット表現を 32 ビット整数として取り出す",
        "FNV-1a で順に混ぜる"
      ],
      "引数": {},
      "戻り値": { "hash": "状態のハッシュ値" },
      "副作用": {},
      "エラー": {},
      "補足": ["同じ実数列なら同じ値になる。浮動小数の丸めの違いは別の値になる"]
    }
    */
    [[nodiscard]] std::uint64_t hash() const noexcept;

  private:
    friend class SelectiveSsm;

    // 内部の作成は SelectiveSsm のみが行う
    explicit SsmState(std::vector<float> h) : h_(std::move(h)) {}

    std::vector<float> h_;
};

/*
{
  "責務": { "SelectiveSsm": "入力に依存する Δ・B・C を持つ選択的 SSM の1段更新を、固定シードの重みで提供する" },
  "フィールド": {
    "config_": "SSM の大きさ",
    "w_in_": "入力射影（D × input_dim）",
    "w_b_": "入力行列 B の射影（N × input_dim）",
    "w_c_": "出力行列 C の射影（N × input_dim）",
    "w_dt_": "刻み幅 Δ の射影（D × input_dim）",
    "b_dt_": "刻み幅 Δ のバイアス（D）",
    "a_log_": "対角行列 A の対数（D × N）。A = -exp(a_log_) は常に負",
    "d_skip_": "入力の直接の通し係数（D）"
  },
  "処理": [
    "構築時に検査し、固定シードの一様乱数で重みを作る",
    "1段更新では入力から u・Δ・B・C を求め、状態を離散化して更新する",
    "出力は C と状態の積に入力の通し係数を足したもの"
  ],
  "補足": [
    "重みは学習しない。v0 の値は仮の値（#550）",
    "状態は入力だけで更新され、未来の入力を見ない（因果的）"
  ]
}
*/
class SelectiveSsm {
  public:
    /*
    {
      "責務": { "SelectiveSsm": "大きさと乱数シードを受け取り、固定シードの重みを作る" },
      "処理": [
        "各次元が 1 以上であることを検査する",
        "シードから splitmix64 で一様乱数を作り、重みを埋める",
        "A の対数は状態次元ごとに異なる固定値にする（速い減衰と遅い減衰を両方持たせる）"
      ],
      "引数": {
        "config": "SSM の大きさ（0 の次元は拒否する）",
        "seed": "重みを作る乱数のシード（同じシードなら同じ重み）"
      },
      "戻り値": {},
      "副作用": {},
      "エラー": { "invalid_argument": "いずれかの次元が 0 の時" }
    }
    */
    SelectiveSsm(SsmConfig config, std::uint64_t seed);

    /*
    {
      "責務": { "config": "SSM の大きさを返す" },
      "引数": {},
      "戻り値": { "config": "SSM の大きさ" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const SsmConfig& config() const noexcept {
        return config_;
    }

    /*
    {
      "責務": { "initial_state": "全要素が 0 の初期状態を作る" },
      "引数": {},
      "戻り値": { "state": "初期状態（大きさは channels × state_dim）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] SsmState initial_state() const;

    /*
    {
      "責務": { "restore_state": "保存しておいた実数列から状態を復元する" },
      "処理": ["実数列の大きさが channels × state_dim と一致するか検査し、全要素が有限（NaN・無限大でない）か検査する", "両方を満たせば状態を作る"],
      "引数": { "values": "保存された状態の実数列" },
      "戻り値": { "state": "復元した状態" },
      "副作用": {},
      "エラー": { "invalid_argument": "大きさが一致しない時、または NaN・無限大を含む時" }
    }
    */
    [[nodiscard]] SsmState restore_state(std::span<const float> values) const;

    /*
    {
      "責務": { "step": "状態を1手分更新し、その手の出力を返す" },
      "処理": [
        "入力と状態の大きさを検査する",
        "入力の全要素が有限かを検査する",
        "入力から u・Δ・B・C を求める",
        "状態を離散化した係数で更新する",
        "出力 y = C・h + D・u を計算する"
      ],
      "引数": {
        "state": "更新する状態（呼び出し後に次の状態になる）",
        "input": "1手分の入力トークン（大きさは input_dim）"
      },
      "戻り値": { "output": "出力（大きさは channels）" },
      "副作用": { "state": "再帰状態を書き換える" },
      "エラー": { "invalid_argument": "入力または状態の大きさが一致しない時、または入力に NaN・無限大を含む時" },
      "補足": ["状態の大きさは更新で変わらない"]
    }
    */
    [[nodiscard]] std::vector<float> step(SsmState& state, std::span<const float> input) const;

  private:
    SsmConfig config_;
    std::vector<float> w_in_;
    std::vector<float> w_b_;
    std::vector<float> w_c_;
    std::vector<float> w_dt_;
    std::vector<float> b_dt_;
    std::vector<float> a_log_;
    std::vector<float> d_skip_;
};

} // namespace kadoka::mamba
