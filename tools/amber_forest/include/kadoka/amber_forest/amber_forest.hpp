#pragma once

#include "kadoka/gradient_boosting/gradient_boosting.hpp"

#include <atomic>
#include <cstddef>
#include <optional>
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
      "責務": { "select_legal_move": "合法と印の付いた候補のうち順位スコアが最大の候補の添字を返す（合法 fallback）" },
      "処理": [
        "legal が真の候補だけについて predict_rank を計算する",
        "スコアが最大の候補を選ぶ。同点なら添字が小さい候補を選ぶ",
        "合法な候補が 1 つも無いなら nullopt を返し、呼び出し側が代わりの手を決める"
      ],
      "引数": {
        "candidates": "候補手ごとの特徴。行の順が候補の添字に対応する",
        "legal": "候補ごとの合法フラグ。candidates と同じ件数であること"
      },
      "戻り値": { "index": "選んだ候補の添字。合法な候補が無ければ nullopt" },
      "エラー": {
        "std::invalid_argument": "legal と candidates の件数が一致しない、または次元が順位モデルと一致しない"
      },
      "補足": ["候補が空のときは合法な候補が無いものとして nullopt を返す（Issue #559 の合法 fallback）"]
    }
    */
    [[nodiscard]] std::optional<std::size_t> select_legal_move(const kadoka::gradient_boosting::Matrix& candidates,
                                                               const std::vector<bool>& legal) const;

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
    "各回帰の開始前に取消フラグを確かめ、立っていれば学習を止める（木の途中では止まらない）",
    "検証データの有無と木の設定は GradientBoosting の仕様に従う"
  ],
  "引数": {
    "samples": "訓練と検証の学習データ",
    "config": "木数・η・深さ・葉の最小数・patience の設定（#478 の既定値）",
    "cancel": "取消フラグ。nullptr なら取消を見ない。真になると学習を止める"
  },
  "戻り値": { "fit": "学習結果" },
  "副作用": { "なし": "引数は変更しない。乱数を使わないため同じ入力なら同じ結果になる" },
  "エラー": {
    "std::invalid_argument": "必須の訓練データが空、行数や次元の不一致、結果が 0 から 2 の外、目標値が非有限、または GradientBoosting の検査に失敗",
    "std::runtime_error": "取消フラグが真になったため学習を途中で止めた"
  },
  "補足": ["取消の粒度は回帰 1 本ごと。木の途中での取消は GradientBoosting 側の対応が必要で、未実装（#559）"]
}
*/
[[nodiscard]] AmberForestFit train_amber_forest(const AmberForestSamples& samples,
                                                const kadoka::gradient_boosting::GradientBoostingConfig& config,
                                                const std::atomic<bool>* cancel = nullptr);

/*
{
  "責務": { "WdlCalibration": "WDL の確率を温度で平らにする校正の設定を保持する" },
  "処理": [
    "確率の各要素を 1/temperature 乗し、和で割って和を 1 に戻す",
    "temperature が 1 のときは校正前と同じ値になる"
  ],
  "フィールド": {
    "temperature": "温度。0 より大きい有限値。1 は校正なし。大きいほど 3 値が近づく"
  },
  "補足": ["既定値 1.0 は校正なしを表す"]
}
*/
struct WdlCalibration {
    double temperature{1.0};
};

/*
{
  "責務": { "apply_calibration": "WDL の確率に温度校正を掛けて返す" },
  "処理": [
    "各確率を 1/temperature 乗する",
    "和で割り、3 値の和が 1 になるようにする"
  ],
  "引数": {
    "raw": "校正前の WDL 確率（predict_wdl の出力）",
    "calibration": "温度を含む校正の設定"
  },
  "戻り値": { "output": "校正後の勝ち・引き分け・負けの確率" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "温度が 0 以下、または有限でない" }
}
*/
[[nodiscard]] WdlOutput apply_calibration(const WdlOutput& raw, const WdlCalibration& calibration);

/*
{
  "責務": { "fit_wdl_temperature": "検証データで負の対数尤度が最小になる温度を選ぶ" },
  "処理": [
    "温度の候補は 0.50 から 2.00 まで 0.05 刻みとする",
    "各局面の校正前の確率を一度だけ計算し、候補ごとに結果の確率の負の対数尤度を合計する",
    "尤度が同じなら温度が小さい候補を選ぶ"
  ],
  "引数": {
    "model": "校正前の確率を出す学習済みモデル",
    "heldout_x": "検証の局面特徴行列。空でないこと",
    "heldout_outcome": "検証の結果（0 = 勝ち、1 = 引き分け、2 = 負け）。heldout_x と同じ行数"
  },
  "戻り値": { "calibration": "選んだ温度の校正設定" },
  "副作用": { "なし": "引数は変更しない。乱数を使わない" },
  "エラー": {
    "std::invalid_argument": "検証データが空、行数の不一致、結果が 0 から 2 の外、または次元の不一致"
  },
  "補足": ["確率の下限は 1e-12 で切る（仮の値（#559））。検証データに確率 0 の結果があっても対数が発散しないようにするため"]
}
*/
[[nodiscard]] WdlCalibration fit_wdl_temperature(const AmberForestModel& model,
                                                 const kadoka::gradient_boosting::Matrix& heldout_x,
                                                 const std::vector<int>& heldout_outcome);

} // namespace kadoka::amber_forest
