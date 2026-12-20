#pragma once

#include "kadoka/engine.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::naive_bayes {

// 特徴の数。盤面から取り出す離散特徴は 5 個（Issue #481 の実装仕様 v1）
inline constexpr std::size_t kFeatureCount = 5;

// クラスの数。勝ち（0）・引分（1）・負け（2）を手番側の視点で表す
inline constexpr std::size_t kClassCount = 3;

// 各特徴の離散 bin の数（未知 bin を除く）。物質差 11・王手 2・持ち駒 5・相手持ち駒 5・玉の進み 3（暫定 preset、#481）
inline constexpr std::array<std::size_t, kFeatureCount> kFeatureBins{11, 2, 5, 5, 3};

// 1 特徴が使う bin の最大数（未知 bin を含む）。配列の大きさを固定するための上限
inline constexpr std::size_t kMaxBinSlots = 12;

/*
{
  "責務": { "NaiveBayesConfig": "Naive Bayes 個体の学習データと換算の設定を保持する" },
  "フィールド": {
    "corpus_seed": "自己生成の対局に使う乱数の種。同じ値なら同じ checkpoint になる（暫定 preset、#481）",
    "corpus_games": "自己生成の対局数。4 局に 1 局を heldout に回す（暫定 preset、#481）",
    "corpus_max_plies": "自己生成の 1 局の打ち切り手数。超えたら引分として学習する（暫定 preset、#481）",
    "score_scale_cp": "事後の差（-1 から 1）を評価値 cp へ写す倍率（暫定 preset、#481）"
  },
  "補足": ["学習データは自己生成のみ。外部棋譜は使わない（#481）", "学習は個体の生成時に一度だけ行い、対局中は固定する（#481）"]
}
*/
struct NaiveBayesConfig {
    std::uint64_t corpus_seed{1};
    std::uint32_t corpus_games{32};
    std::uint32_t corpus_max_plies{120};
    std::int32_t score_scale_cp{1000};
};

// 盤面から取り出した離散特徴。各要素は bin の番号（kFeatureBins の範囲。範囲外は未知 bin）
using FeatureVector = std::array<std::uint8_t, kFeatureCount>;

/*
{
  "責務": { "NaiveBayesModel": "クラス別の特徴頻度を保持し、Laplace 平滑化した事後確率を計算する" },
  "処理": [
    "学習は train で特徴ごとのクラス別頻度を増やす",
    "予測は log 事前確率と log 尤度の和を作り、logsumexp で正規化する",
    "尤度は P(f=b|c) = (頻度 + 1) / (クラス頻度 + bin 数) で平滑化し、ゼロ頻度を残さない"
  ],
  "フィールド": {
    "class_count": "クラス別の学習標本数",
    "counts": "[特徴][クラス][bin] の頻度。未知 bin（添字 = bin 数）は、学習標本がその値を持つ時だけ増える"
  },
  "補足": ["予測値は手番側視点。value は P(勝ち) - P(負け) で [-1,1] に入る（#481）"]
}
*/
struct NaiveBayesModel {
    std::array<std::uint64_t, kClassCount> class_count{};
    std::array<std::array<std::array<std::uint64_t, kMaxBinSlots>, kClassCount>, kFeatureCount> counts{};

    /*
    {
      "責務": { "train": "1 件の標本の特徴とクラスを頻度に加える" },
      "引数": {
        "features": "標本の離散特徴",
        "label": "クラス番号（0 勝ち・1 引分・2 負け）"
      },
      "副作用": { "class_count": "クラスの標本数が 1 増える", "counts": "各特徴の該当 bin が 1 増える" },
      "エラー": { "std::invalid_argument": "label が範囲外、または特徴が bin の範囲外" }
    }
    */
    void train(const FeatureVector& features, std::size_t label);

    /*
    {
      "責務": { "posterior": "特徴から手番側視点のクラス事後確率を計算する" },
      "処理": [
        "各クラスの log 事前確率と log 尤度の和を作る",
        "logsumexp で正規化し、確率に戻す"
      ],
      "引数": { "features": "局面の離散特徴" },
      "戻り値": { "probabilities": "勝ち・引分・負けの確率。合計は 1" },
      "副作用": { "なし": "モデルは変更しない" }
    }
    */
    [[nodiscard]] std::array<double, kClassCount> posterior(const FeatureVector& features) const;

    /*
    {
      "責務": { "value": "手番側視点の評価値 P(勝ち) - P(負け) を返す" },
      "引数": { "features": "局面の離散特徴" },
      "戻り値": { "value": "[-1,1] の評価値" }
    }
    */
    [[nodiscard]] double value(const FeatureVector& features) const;
};

/*
{
  "責務": { "NaiveBayesCheckpoint": "学習済みモデルと、heldout での検証結果を保持する" },
  "フィールド": {
    "model": "学習済みモデル（対局中は固定）",
    "train_games": "学習に使った対局数",
    "heldout_games": "検証に使った対局数（train と分離）",
    "train_samples": "学習標本数",
    "heldout_samples": "検証標本数",
    "heldout_log_loss": "heldout の平均負の対数尤度（小さいほど良い）",
    "heldout_accuracy": "heldout で最大確率のクラスが正解だった割合"
  }
}
*/
struct NaiveBayesCheckpoint {
    NaiveBayesModel model;
    std::uint32_t train_games{0};
    std::uint32_t heldout_games{0};
    std::uint64_t train_samples{0};
    std::uint64_t heldout_samples{0};
    double heldout_log_loss{0.0};
    double heldout_accuracy{0.0};
};

/*
{
  "責務": { "extract_features": "局面から手番側視点の離散特徴を取り出す" },
  "処理": [
    "物質差（盤上と持ち駒の駒価値の差）を [-10,10] に丸めて 2 点刻みの bin にする",
    "手番側の王手の有無、双方の持ち駒数（4 以上は 4）、玉の進み（自陣・中盤・敵陣寄り）を取る",
    "玉が見つからない場合は玉の進みを未知 bin にする"
  ],
  "引数": { "position": "特徴を取る局面" },
  "戻り値": { "features": "離散特徴" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
[[nodiscard]] FeatureVector extract_features(const Position& position);

/*
{
  "責務": { "train_checkpoint": "固定 seed の自己生成対局から学習し、heldout で検証した checkpoint を作る" },
  "処理": [
    "乱数の一様選択で合法手を指す対局を corpus_games 局生成する（外部棋譜は使わない）",
    "4 局に 1 局（添字 % 4 == 3）を heldout に回し、対局単位で train と分離する",
    "各局面の特徴と、その局の結果を手番側視点にしたクラスを作り、train 局だけで学習する",
    "heldout 局の平均負の対数尤度と正解率を記録する"
  ],
  "引数": { "config": "学習データの設定" },
  "戻り値": { "checkpoint": "学習済みモデルと検証結果" },
  "副作用": { "なし": "局面や外部状態は変更しない。同じ設定なら同じ結果になる" },
  "エラー": { "std::invalid_argument": "corpus_games が 4 未満、corpus_max_plies が 1 未満、または score_scale_cp が 1 未満" }
}
*/
[[nodiscard]] NaiveBayesCheckpoint train_checkpoint(const NaiveBayesConfig& config);

/*
{
  "責務": { "NaiveBayesArmStats": "根の 1 手について、評価が完了したかと、根視点の評価値を保持する" },
  "フィールド": {
    "move": "根の合法手",
    "evaluated": "この手の評価が完了したか（中断された評価は含まない）",
    "value": "完了した評価の根視点の値 [-1,1]。終局や千日手は Core の判定を使う"
  }
}
*/
struct NaiveBayesArmStats {
    Move move{};
    bool evaluated{false};
    double value{0.0};
};

/*
{
  "責務": { "NaiveBayesOutcome": "1 回の探索の結果と、根の各手の内訳を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "arms": "根の合法手ごとの内訳。合法手の列挙順と一致する",
    "stop": "停止理由（node_limit・time_limit・cancel・terminal・no_legal_moves・complete のいずれか）"
  }
}
*/
struct NaiveBayesOutcome {
    SearchResult result{};
    std::vector<NaiveBayesArmStats> arms;
    std::string stop;
};

/*
{
  "責務": { "run_naive_bayes": "根の合法手を 1 手ずつ後継局面で評価し、完了した評価のうち最大の手を選ぶ探索本体" },
  "処理": [
    "履歴が空、末尾が局面と不一致、または score_scale_cp が 1 未満なら例外",
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "開始時に先頭の合法手を fallback として確保する",
    "各手の前に中断旗と時間上限を確かめ、後継局面を Core の終局・千日手判定、無ければ Naive Bayes で評価する",
    "node_limit に達するか全手を評価したら止める。完了した評価のうち最大の値の手を返す。同点は先頭の手"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は評価した手の数の上限（無ければ全手）。depth_limit は使わない",
    "checkpoint": "固定の学習済みモデル",
    "scale_cp": "評価値を cp へ写す倍率。config.score_scale_cp と同じ値",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由" },
  "副作用": { "なし": "局面・履歴・モデルは変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または scale_cp が 1 未満" },
  "補足": ["中断や時間切れの時は、完了した評価の中で最大の手を返す（#481 の「最後に評価完了した合法手」の解釈。報告で確認すること）"]
}
*/
[[nodiscard]] NaiveBayesOutcome run_naive_bayes(const Position& position, std::span<const Position> history,
                                                const SearchLimits& limits, const NaiveBayesCheckpoint& checkpoint,
                                                std::int32_t scale_cp, const std::atomic<bool>& cancel);

/*
{
  "責務": { "NaiveBayesEngine": "名前なしの Naive Bayes 個体の Engine。盤面特徴の事後確率で後継局面を評価する" },
  "処理": [
    "生成時に config から checkpoint を一度だけ学習し、対局中は固定する",
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "node_limit か time_limit で止め、完了した評価のうち最大の合法手を返す"
  ],
  "フィールド": {
    "config_": "学習データと換算の設定",
    "checkpoint_": "学習済みモデルと検証結果（生成時に固定）",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": ["探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる（#481）", "depth_limit は使わない"]
}
*/
class NaiveBayesEngine final : public Engine {
  public:
    /*
    {
      "責務": { "NaiveBayesEngine": "設定を受けて checkpoint を学習し、Engine を作る" },
      "引数": { "config": "学習データと換算の設定。既定値は #481 の暫定 preset" },
      "エラー": { "std::invalid_argument": "設定が不正（train_checkpoint と同じ）" }
    }
    */
    explicit NaiveBayesEngine(NaiveBayesConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_naive_bayes" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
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
      "責務": { "search": "履歴つきの探索要求を処理する。千日手判定に実対局の履歴を渡す" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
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
      "責務": { "checkpoint": "生成時に学習した checkpoint を返す（検証結果の記録に使う）" },
      "戻り値": { "checkpoint": "固定の学習済みモデルと検証結果" }
    }
    */
    [[nodiscard]] const NaiveBayesCheckpoint& checkpoint() const noexcept;

  private:
    NaiveBayesConfig config_;
    std::shared_ptr<const NaiveBayesCheckpoint> checkpoint_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::naive_bayes
