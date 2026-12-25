#pragma once

#include "kadoka/gradient_boosting/gradient_boosting.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::amber_forest {

/*
{
  "責務": { "WdlOutput": "局面の勝ち・引き分け・負けの確率を保持する。3 値の和は 1 になる（Issue #559）" },
  "フィールド": {
    "win": "手番側の勝つ確率。0 以上 1 以下",
    "draw": "引き分けの確率。0 以上 1 以下",
    "loss": "手番側の負ける確率。0 以上 1 以下"
  }
}
*/
struct WdlOutput {
    double win{1.0 / 3.0};
    double draw{1.0 / 3.0};
    double loss{1.0 / 3.0};
};

/*
{
  "責務": { "AmberForestModel": "WDL の 3 本の回帰木と候補順位の回帰木を束ねた学習済みモデル（Issue #559）" },
  "処理": [
    "WDL は勝ち・引き分け・負けの各 one-hot 目標への回帰を 3 本持ち、予測を非負にして和で割る",
    "候補順位は候補の特徴から目標値を回帰し、最大の候補を選ぶ",
    "保存形式は版付きテキストで、各部品を長さ付きの節として並べる"
  ],
  "フィールド": {
    "wdl_win_": "勝ちの one-hot 目標への回帰モデル",
    "wdl_draw_": "引き分けの one-hot 目標への回帰モデル",
    "wdl_loss_": "負けの one-hot 目標への回帰モデル",
    "rank_": "候補順位の回帰モデル"
  }
}
*/
class AmberForestModel final {
  public:
    /*
    {
      "責務": { "AmberForestModel": "学習済みの 4 本の加算モデルからモデルを作る" },
      "引数": {
        "wdl_win": "勝ちの回帰モデル",
        "wdl_draw": "引き分けの回帰モデル",
        "wdl_loss": "負けの回帰モデル",
        "rank": "候補順位の回帰モデル"
      },
      "副作用": { "なし": "引数の値を移動して保持する" }
    }
    */
    AmberForestModel(kadoka::gradient_boosting::GradientBoostingModel wdl_win,
                     kadoka::gradient_boosting::GradientBoostingModel wdl_draw,
                     kadoka::gradient_boosting::GradientBoostingModel wdl_loss,
                     kadoka::gradient_boosting::GradientBoostingModel rank);

    /*
    {
      "責務": { "predict_wdl": "局面の特徴から勝ち・引き分け・負けの確率を返す" },
      "処理": [
        "3 本の回帰の予測を 0 未満なら 0 に切り上げる",
        "和が 0 のときは 1/3 ずつの一様分布にする",
        "それ以外は和で割り、和が 1 になるようにする"
      ],
      "引数": { "x": "局面の固定特徴ベクトル。次元は WDL モデルの特徴次元と一致すること" },
      "戻り値": { "output": "勝ち・引き分け・負けの確率" },
      "エラー": { "std::invalid_argument": "x の次元が WDL モデルの特徴次元と一致しない" }
    }
    */
    [[nodiscard]] WdlOutput predict_wdl(const std::vector<double>& x) const;

    /*
    {
      "責務": { "predict_rank": "候補手の特徴から順位の目標値を返す" },
      "引数": { "x": "候補手の固定特徴ベクトル。次元は順位モデルの特徴次元と一致すること" },
      "戻り値": { "score": "候補手の順位スコア。大きいほど良い" },
      "エラー": { "std::invalid_argument": "x の次元が順位モデルの特徴次元と一致しない" }
    }
    */
    [[nodiscard]] double predict_rank(const std::vector<double>& x) const;

    /*
    {
      "責務": { "select_move": "合法手の候補のうち順位スコアが最大の候補の添字を返す" },
      "処理": [
        "候補ごとに predict_rank を計算する",
        "スコアが最大の候補を選ぶ。同点なら添字が小さい候補を選ぶ"
      ],
      "引数": { "candidates": "合法手ごとの候補特徴。行の順が候補の添字に対応する" },
      "戻り値": { "index": "選んだ候補の添字。0 以上 candidates.size() 未満" },
      "エラー": {
        "std::invalid_argument": "候補が空（合法手が無い局面は呼び出し側で扱う）、または次元が順位モデルと一致しない"
      },
      "補足": ["候補は必ず呼び出し側の合法手に限る。モデルは合法性を判定しない"]
    }
    */
    [[nodiscard]] std::size_t select_move(const kadoka::gradient_boosting::Matrix& candidates) const;

    /*
    {
      "責務": { "serialize": "4 本のモデルを版付きの長さ付きテキストへ変換する" },
      "処理": [
        "1 行目に形式名と版（amber_forest v1）を書く",
        "各節は「section 節名 バイト数」の行に続けて、GradientBoostingModel::serialize の出力を書く"
      ],
      "戻り値": { "text": "モデルのテキスト表現" },
      "副作用": { "なし": "モデルは変更しない" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize": "serialize が作ったテキストからモデルを復元する" },
      "処理": [
        "形式名・版・節の順序と名前を確かめる",
        "各節の長さで本文を切り出し、GradientBoostingModel::deserialize に渡す"
      ],
      "引数": { "text": "serialize の出力" },
      "戻り値": { "model": "復元したモデル" },
      "エラー": { "std::invalid_argument": "形式・版・節の順序・長さ・本文のいずれかが不正" }
    }
    */
    [[nodiscard]] static AmberForestModel deserialize(const std::string& text);

    /*
    {
      "責務": { "wdl_win": "勝ちの回帰モデルを返す" },
      "戻り値": { "model": "勝ちの回帰モデル" }
    }
    */
    [[nodiscard]] const kadoka::gradient_boosting::GradientBoostingModel& wdl_win() const;

    /*
    {
      "責務": { "wdl_draw": "引き分けの回帰モデルを返す" },
      "戻り値": { "model": "引き分けの回帰モデル" }
    }
    */
    [[nodiscard]] const kadoka::gradient_boosting::GradientBoostingModel& wdl_draw() const;

    /*
    {
      "責務": { "wdl_loss": "負けの回帰モデルを返す" },
      "戻り値": { "model": "負けの回帰モデル" }
    }
    */
    [[nodiscard]] const kadoka::gradient_boosting::GradientBoostingModel& wdl_loss() const;

    /*
    {
      "責務": { "rank": "候補順位の回帰モデルを返す" },
      "戻り値": { "model": "候補順位の回帰モデル" }
    }
    */
    [[nodiscard]] const kadoka::gradient_boosting::GradientBoostingModel& rank() const;

  private:
    kadoka::gradient_boosting::GradientBoostingModel wdl_win_;
    kadoka::gradient_boosting::GradientBoostingModel wdl_draw_;
    kadoka::gradient_boosting::GradientBoostingModel wdl_loss_;
    kadoka::gradient_boosting::GradientBoostingModel rank_;
};

/*
{
  "責務": { "AmberForestSamples": "WDL と候補順位の学習データ（訓練と検証）を保持する" },
  "処理": [
    "WDL の行は局面の特徴と結果（0 = 勝ち、1 = 引き分け、2 = 負け、手番側の視点）",
    "順位の行は候補手の特徴と目標値。局面をまたいだ並びは呼び出し側が決める"
  ],
  "フィールド": {
    "wdl_x": "訓練の局面特徴行列。空でないこと",
    "wdl_outcome": "訓練の結果。wdl_x と同じ行数で、0 から 2 の値",
    "rank_x": "訓練の候補特徴行列。空でないこと",
    "rank_target": "訓練の候補の目標値。rank_x と同じ行数で有限値",
    "wdl_heldout_x": "検証の局面特徴行列。空なら早期停止しない",
    "wdl_heldout_outcome": "検証の結果。wdl_heldout_x と同じ行数",
    "rank_heldout_x": "検証の候補特徴行列。空なら早期停止しない",
    "rank_heldout_target": "検証の候補の目標値。rank_heldout_x と同じ行数"
  }
}
*/
struct AmberForestSamples {
    kadoka::gradient_boosting::Matrix wdl_x;
    std::vector<int> wdl_outcome;
    kadoka::gradient_boosting::Matrix rank_x;
    std::vector<double> rank_target;
    kadoka::gradient_boosting::Matrix wdl_heldout_x;
    std::vector<int> wdl_heldout_outcome;
    kadoka::gradient_boosting::Matrix rank_heldout_x;
    std::vector<double> rank_heldout_target;
};

/*
{
  "責務": { "AmberForestFit": "学習結果（モデルと、各回帰の学習記録）を保持する" },
  "フィールド": {
    "model": "学習したモデル",
    "wdl_fits": "添字 0 は勝ち、1 は引き分け、2 は負けの学習記録",
    "rank_fit": "候補順位の学習記録"
  }
}
*/
struct AmberForestFit {
    AmberForestModel model;
    std::vector<kadoka::gradient_boosting::GradientBoostingFit> wdl_fits;
    kadoka::gradient_boosting::GradientBoostingFit rank_fit;
};

/*
{
  "責務": { "train_amber_forest": "WDL の 3 本と候補順位の回帰を、同じ木の設定で学習する" },
  "処理": [
    "結果を one-hot の 3 目標に分け、GradientBoosting の回帰を勝ち・引き分け・負けの順に学習する",
    "候補順位は目標値をそのまま回帰する",
    "検証データの有無と木の設定は GradientBoosting の仕様に従う"
  ],
  "引数": {
    "samples": "訓練と検証の学習データ",
    "config": "木数・η・深さ・葉の最小数・patience の設定（#478 の既定値）"
  },
  "戻り値": { "fit": "学習結果" },
  "副作用": { "なし": "引数は変更しない。乱数を使わないため同じ入力なら同じ結果になる" },
  "エラー": {
    "std::invalid_argument": "必須の訓練データが空、行数や次元の不一致、結果が 0 から 2 の外、目標値が非有限、または GradientBoosting の検査に失敗"
  }
}
*/
[[nodiscard]] AmberForestFit train_amber_forest(const AmberForestSamples& samples,
                                                const kadoka::gradient_boosting::GradientBoostingConfig& config);

/*
{
  "責務": { "fit_wdl_temperature": "検証データの WDL 予測から、負の対数尤度を最小にする温度を選ぶ（Issue #559）" },
  "処理": [
    "温度の候補は 0.25 から 4.0 の対数等間隔の 61 点（Issue #559 の欠落項目 3 の v1 の決め）",
    "各候補で予測の各確率を 1/温度 乗して和で割り、結果の確率の負の対数尤度を検証データ全体で平均する",
    "尤度を最小にする候補を選ぶ。同点なら候補の添字が小さい方（温度が小さい方）を選ぶ",
    "確率が 0 の項は 1e-12 に切り上げて対数を取る（Issue #559 の数値下限）"
  ],
  "引数": {
    "heldout": "検証の局面の WDL 予測。predict_wdl の出力",
    "outcome": "検証の結果。heldout と同じ行数で、0 から 2 の値"
  },
  "戻り値": { "temperature": "選んだ温度。0 より大きく有限" },
  "副作用": { "なし": "引数は変更しない。乱数を使わないため同じ入力なら同じ結果になる" },
  "エラー": {
    "std::invalid_argument": "検証データが空、行数の不一致、結果が 0 から 2 の外"
  },
  "補足": ["温度は呼び出し側が保存する。保存形式（amber_forest v1）は変えない"]
}
*/
[[nodiscard]] double fit_wdl_temperature(const std::vector<WdlOutput>& heldout, const std::vector<int>& outcome);

/*
{
  "責務": { "apply_wdl_temperature": "WDL の確率に温度を適用し、和が 1 の確率に戻す" },
  "処理": [
    "各確率を 1/温度 乗し、和で割る",
    "入力の和が 0 のときは 1/3 ずつの一様分布にする"
  ],
  "引数": {
    "raw": "校正前の WDL 確率",
    "temperature": "温度。0 より大きく有限"
  },
  "戻り値": { "output": "校正後の WDL 確率。和は 1" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "温度が 0 以下、または有限でない" },
  "補足": ["温度 1 は入力をそのまま返す。温度が大きいほど 3 値が一様に近づく"]
}
*/
[[nodiscard]] WdlOutput apply_wdl_temperature(const WdlOutput& raw, double temperature);

/*
{
  "責務": { "IsotonicFit": "等張回帰の結果を保持する。スコアの昇順の折れ線（階段関数）の節点を持つ（Issue #559）" },
  "処理": [
    "knot_score は同じ値を含まない昇順の列で、各区間の開始点を表す",
    "knot_value は knot_score と同じ長さで、非減少である"
  ],
  "フィールド": {
    "knot_score": "区間の開始スコア。空でなく、狭義の昇順",
    "knot_value": "区間の値。knot_score と同じ長さで、非減少かつ有限"
  }
}
*/
struct IsotonicFit {
    std::vector<double> knot_score;
    std::vector<double> knot_value;
};

/*
{
  "責務": { "fit_isotonic": "スコアと目標値の組から、スコアの非減少な階段関数を最小二乗で当てはめる（Issue #559）" },
  "処理": [
    "スコアの同じ値の行は 1 つの点にまとめ、目標値の平均と件数を持つ",
    "スコアの昇順に点を並べ、直前の区間の値が次の区間より大きければ 2 つを件数で重み付けして併合する（PAVA）",
    "併合後の各区間の開始スコアと平均値を節点にする"
  ],
  "引数": {
    "score": "予測スコアの列。有限値",
    "target": "目標値の列。score と同じ長さで有限値"
  },
  "戻り値": { "fit": "当てはめた階段関数の節点" },
  "副作用": { "なし": "引数は変更しない。同じ入力なら同じ結果になる" },
  "エラー": {
    "std::invalid_argument": "入力が空、長さの不一致、または有限でない値を含む"
  },
  "補足": [
    "本関数は 1 変数の部品である。WDL への適用は fit_wdl_isotonic（結果の種類ごとの one-vs-rest）が行う（Issue #559）",
    "等張回帰の保存形式は amber_forest v1 に含めない"
  ]
}
*/
[[nodiscard]] IsotonicFit fit_isotonic(const std::vector<double>& score, const std::vector<double>& target);

/*
{
  "責務": { "apply_isotonic": "等張回帰の階段関数をスコアに適用する（Issue #559）" },
  "処理": [
    "スコアが最初の節点より小さいときは、最初の値を返す",
    "それ以外は、開始スコアがスコア以下の最後の節点の値を返す",
    "最後の節点より大きいときは、最後の値を返す"
  ],
  "引数": {
    "fit": "fit_isotonic の結果",
    "score": "適用するスコア。有限値"
  },
  "戻り値": { "value": "階段関数の値" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "fit が空で長さが一致しない、またはスコアが有限でない" }
}
*/
[[nodiscard]] double apply_isotonic(const IsotonicFit& fit, double score);

/*
{
  "責務": { "WdlIsotonicFit": "勝ち・引き分け・負けのそれぞれの等張回帰を保持する（Issue #559）" },
  "処理": [
    "各フィールドは、その結果の確率を結果の有無（1 か 0）へ当てはめた階段関数である（one-vs-rest）"
  ],
  "フィールド": {
    "win": "勝ちの確率から勝ちの有無への等張回帰",
    "draw": "引き分けの確率から引き分けの有無への等張回帰",
    "loss": "負けの確率から負けの有無への等張回帰"
  },
  "補足": ["保存形式（amber_forest v1）には含めない。呼び出し側が保存する（Issue #559 の欠落項目 3 の v1 の決め）"]
}
*/
struct WdlIsotonicFit {
    IsotonicFit win;
    IsotonicFit draw;
    IsotonicFit loss;
};

/*
{
  "責務": { "fit_wdl_isotonic": "検証データの WDL 予測から、勝ち・引き分け・負けそれぞれの等張回帰を当てはめる（Issue #559）" },
  "処理": [
    "結果の 3 種類ごとに、その結果の確率を予測スコア、結果がその種類と一致するかを 1 か 0 の目標として fit_isotonic に渡す（one-vs-rest）",
    "3 種類の当てはめを独立に行う。同じ入力なら同じ結果になる"
  ],
  "引数": {
    "heldout": "検証の局面の WDL 予測。predict_wdl の出力",
    "outcome": "検証の結果。heldout と同じ行数で、0 から 2 の値"
  },
  "戻り値": { "fit": "勝ち・引き分け・負けの等張回帰" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": {
    "std::invalid_argument": "検証データが空、行数の不一致、結果が 0 から 2 の外、または等張回帰の検査に失敗"
  },
  "補足": [
    "one-vs-rest を選んだ理由: 等張回帰は 1 変数の単調な当てはめであり、3 値の同時分布を扱えない。各確率を自分の結果の有無へ合わせ、後で正規化する方が #478 の回帰部品と同じ 1 変数の仕組みで済むため",
    "退けた案: 勝ちから負けを引いた差へ 1 本の等張回帰を当てる案は、引き分けの確率を校正できないため採らない"
  ]
}
*/
[[nodiscard]] WdlIsotonicFit fit_wdl_isotonic(const std::vector<WdlOutput>& heldout, const std::vector<int>& outcome);

/*
{
  "責務": { "apply_wdl_isotonic": "WDL の確率に 3 本の等張回帰を適用し、負を 0 に切り上げてから和が 1 の確率に戻す（Issue #559）" },
  "処理": [
    "各確率に対応する等張回帰を適用する",
    "結果が負なら 0 に切り上げる",
    "和で割る。和が 0 のときは 1/3 ずつの一様分布にする"
  ],
  "引数": {
    "fit": "fit_wdl_isotonic の結果",
    "raw": "校正前の WDL 確率。有限かつ 0 以上"
  },
  "戻り値": { "output": "校正後の WDL 確率。和は 1" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "raw が有限でない、または負の値を含む" },
  "補足": ["温度校正（apply_wdl_temperature）とは別の手段である。併用する場合の順序は呼び出し側が決め、検証データで確かめる（Issue #559 の未決）"]
}
*/
[[nodiscard]] WdlOutput apply_wdl_isotonic(const WdlIsotonicFit& fit, const WdlOutput& raw);

/*
{
  "責務": { "select_legal_move": "合法手の候補のうち順位スコアが最大の候補の添字を返す。モデルが不合法な手を選んだ時の合法 fallback を兼ねる（Issue #559）" },
  "処理": [
    "スコアと合法フラグの長さが一致し、空でないことを確かめる。全スコアが有限であることも確かめる",
    "合法フラグが立つ候補の中で、スコアが最大の候補を選ぶ。同点なら添字が小さい候補を選ぶ"
  ],
  "引数": {
    "score": "候補ごとの順位スコア。有限値",
    "legal": "候補ごとの合法フラグ。true の候補だけを選ぶ"
  },
  "戻り値": { "index": "選んだ候補の添字。合法な候補のどれか" },
  "副作用": { "なし": "引数は変更しない。同じ入力なら同じ結果になる" },
  "エラー": {
    "std::invalid_argument": "候補が空、長さの不一致、スコアが有限でない、または合法な候補が 1 つも無い"
  },
  "補足": [
    "合法手が無い局面は呼び出し側で扱う（本関数は例外にする）",
    "合法手の生成そのものは行わない。合法性は呼び出し側が legal に入れる"
  ]
}
*/
[[nodiscard]] std::size_t select_legal_move(const std::vector<double>& score, const std::vector<bool>& legal);

/*
{
  "責務": { "quantize_amber_forest": "4 本のモデルの葉の値を 2^-fraction_bits の格子に丸めた新しいモデルを返す（Issue #559 の量子化の一部）" },
  "処理": [
    "各モデルの木について、葉の値を 2^fraction_bits 倍して最も近い整数に丸め、2^-fraction_bits で割り戻す",
    "分岐の閾値・特徴番号・節の配線・基準値・η は変えない",
    "丸めの誤差は、1 本の木あたり η の半分 × 2^-fraction_bits 以下になる（テストで検証）"
  ],
  "引数": {
    "model": "量子化する学習済みモデル",
    "fraction_bits": "小数部のビット数。1 以上 30 以下。Issue #559 の量子化の既定の精度として、呼び出し側が決めて渡す"
  },
  "戻り値": { "model": "葉の値を格子に丸めたモデル。保存形式は amber_forest v1 のまま" },
  "副作用": { "なし": "引数は変更しない。同じ入力なら同じ結果になる" },
  "エラー": {
    "std::invalid_argument": "fraction_bits が範囲外、または葉の値が格子の範囲（|値| × 2^fraction_bits が 2^52 以下）を超える、または有限でない"
  },
  "補足": [
    "量子化しても浮動小数の格納は変わらない。整数格納とメモリ削減は未実装（Issue #559 の欠落項目 2）",
    "分岐の閾値の量子化は、特徴比較の境界を変えるため本関数では行わない（Issue #559 の欠落項目 2）"
  ]
}
*/
[[nodiscard]] AmberForestModel quantize_amber_forest(const AmberForestModel& model, int fraction_bits);

/*
{
  "責務": { "split_heldout_by_group": "グループ（対局など）の番号から、各行を訓練か検証かに割り当てる。同じグループの行は必ず同じ側に入る（Issue #559 の独立データ recipe）" },
  "処理": [
    "各グループ番号を SplitMix64 の混合で 0 以上 100 未満の値にする。乱数の状態は持たない",
    "値が heldout_percent 未満のグループを検証（true）、それ以外を訓練（false）にする",
    "割り当ては行の並びに依らず、グループ番号だけで決まる"
  ],
  "引数": {
    "group_ids": "行ごとのグループ番号。同じ対局の行には同じ番号を付ける",
    "heldout_percent": "検証に回す割合（百分率）。1 以上 99 以下"
  },
  "戻り値": { "heldout": "行ごとの割り当て。true は検証、false は訓練" },
  "副作用": { "なし": "引数は変更しない。同じ入力なら同じ結果になる" },
  "エラー": { "std::invalid_argument": "group_ids が空、または heldout_percent が 1 から 99 の外" },
  "補足": [
    "割合は近似である。グループ数が少ないと実際の割合は指定からずれる",
    "外部棋譜は本関数の対象外で、補助データとして扱う（Issue #559 の共通要件）"
  ]
}
*/
[[nodiscard]] std::vector<bool> split_heldout_by_group(const std::vector<std::uint64_t>& group_ids,
                                                       int heldout_percent);

} // namespace kadoka::amber_forest
