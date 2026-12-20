#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/random_forest/random_forest.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::random_forest {

/*
{
  "責務": { "RandomForestConfig": "Random Forest 個体の学習・予算・評価換算の設定を保持する" },
  "フィールド": {
    "seed": "学習の乱数の種（bootstrap・特徴抽出・自己対局）。同じ設定なら同じ森になる",
    "trees": "木の本数。Issue #477 の v1 は 64",
    "max_depth": "木の深さ上限。Issue #477 の v1 は 8",
    "min_leaf": "葉の最小件数（暫定 #477）",
    "self_play_games": "学習用の自己対局数（暫定 #477）。外部棋譜は使わない",
    "self_play_max_plies": "自己対局の手数上限。上限に達したら引き分け扱い（暫定 #477）",
    "score_scale_cp": "予測値 [-1,1] を cp へ写す倍率（暫定 #477）"
  },
  "補足": ["既定値は暫定の preset。変えた時は search_config_hash も変わる"]
}
*/
struct RandomForestConfig {
    std::uint64_t seed{1};
    std::size_t trees{64};
    std::size_t max_depth{8};
    std::size_t min_leaf{2};
    std::size_t self_play_games{32};
    std::uint32_t self_play_max_plies{120};
    std::int32_t score_scale_cp{1000};
};

/*
{
  "責務": { "TrainedRandomForest": "既定の学習結果（森と held-out の予測誤差）を保持する" },
  "フィールド": {
    "forest": "学習した森（train 対局だけで学習）",
    "heldout_mse": "held-out 対局に対する平均二乗誤差（予測誤差の記録用。held-out が空なら 0）",
    "heldout_samples": "held-out の学習データ件数"
  }
}
*/
struct TrainedRandomForest {
    RandomForest forest;
    double heldout_mse{0.0};
    std::size_t heldout_samples{0};
};

// {
//   責務: [train_default_model: 自己対局データを対局単位で train/held-out に分け、train だけで森を学習する],
//   処理: [
//     1: 一様ランダム着手の自己対局を作る（seed 付き、外部棋譜なし）
//     2: 対局の識別子で 4 つに分け、識別子を 4 で割った余りが 0 の対局を held-out にする
//     3: train の対局だけで森を学習する
//     4: held-out の予測誤差（平均二乗誤差）を記録する
//   ],
//   引数: [config: 学習の設定],
//   戻り値: [trained: 森と held-out の予測誤差],
//   副作用: [なし],
//   エラー: [学習データが空、trees が 0、min_leaf が 0 なら std::invalid_argument]
// }
[[nodiscard]] TrainedRandomForest train_default_model(const RandomForestConfig& config);

/*
{
  "責務": { "RandomForestArmStats": "根の 1 手について、予測の平均・分散・評価の有無を保持する" },
  "フィールド": {
    "move": "根の合法手",
    "evaluated": "予算内で評価が完了したか",
    "mean": "根視点の評価値 [-1,1]（終端・千日手は Core の判定値。森の平均は手番を反転して使う）",
    "variance": "全木の予測の分散（診断のみ。終端・千日手では 0）"
  }
}
*/
struct RandomForestArmStats {
    Move move{};
    bool evaluated{false};
    double mean{0.0};
    double variance{0.0};
};

/*
{
  "責務": { "RandomForestOutcome": "1 回の探索の結果と、根の各手の内訳を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "arms": "根の合法手ごとの内訳。合法手の列挙順と一致する",
    "stop": "停止理由（all_arms・node_limit・time_limit・cancel・terminal・no_legal_moves のいずれか）"
  }
}
*/
struct RandomForestOutcome {
    SearchResult result{};
    std::vector<RandomForestArmStats> arms;
    std::string stop;
};

// {
//   責務: [run_random_forest: 根の各合法手の後継を森で評価し、平均値が最大の手を選ぶ探索本体],
//   処理: [
//     1: 履歴の末尾と局面の一致を確かめ、根が終端なら指さずに終える
//     2: 合法手が無ければ同様に終える
//     3: 開始時点の合法 fallback として先頭の手を確保する
//     4: 各後継について、Core の終端・千日手を優先し、無ければ森の平均を根視点へ反転して使う
//     5: 各手の前に中断旗と時間上限、node_limit（評価した手の数）を確かめる。評価が完了した手だけを集める
//     6: 評価が完了した手のうち値が最大の手を返す。同点は先頭の手
//   ],
//   引数: [
//     position: 探索対象の局面,
//     history: 実対局の局面履歴（末尾は position と一致すること）,
//     limits: time_limit は時間上限、node_limit は評価する手の上限（無ければ合法手の数）。depth_limit は使わない,
//     model: 学習済みの森（変更しない）,
//     config: 予算と換算の設定,
//     cancel: 中断旗
//   ],
//   戻り値: [outcome: 探索結果・根手ごとの内訳・停止理由],
//   副作用: [なし（局面・履歴・森は変更しない）],
//   エラー: [std::invalid_argument: 履歴が空、末尾が局面と不一致、または score_scale_cp が 1 未満]
// }
[[nodiscard]] RandomForestOutcome run_random_forest(const Position& position, std::span<const Position> history,
                                                    const SearchLimits& limits, const RandomForest& model,
                                                    const RandomForestConfig& config, const std::atomic<bool>& cancel);

/*
{
  "責務": { "RandomForestEngine": "学習済みの森で根の各手の後継を評価し、平均値が最大の手を指す名前なしの Engine" },
  "処理": [
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "終端と千日手は Core の判定を使い、それ以外は森の平均値で評価する",
    "node_limit か time_limit で止め、評価が完了した手のうち最大の手を返す"
  ],
  "フィールド": {
    "config_": "予算と換算の設定",
    "model_": "学習済みの森（構築時に固定。対局中は変わらない）",
    "heldout_mse_": "既定の学習で得た held-out の予測誤差（外部から森を渡した時は空）",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "森を渡さない時は、既定の自己対局データで学習する（構築に時間がかかる）",
    "探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる",
    "depth_limit は使わない。千日手は履歴つき探索で Core の adjudicate_repetition を使う"
  ]
}
*/
class RandomForestEngine final : public Engine {
  public:
    // {
    //   責務: [RandomForestEngine: 設定を受けて Engine を作る。森が無ければ既定の学習を行う],
    //   引数: [config: 予算と学習の設定] [model: 学習済みの森（空なら既定の学習を行う）],
    //   副作用: [model が空の時は学習データを作って森を学習する],
    //   エラー: [std::invalid_argument: score_scale_cp が 1 未満、または学習設定が不正]
    // }
    explicit RandomForestEngine(RandomForestConfig config = {}, std::shared_ptr<const RandomForest> model = nullptr);

    // {
    //   責務: [name: Registry ID と同じ個体名を返す],
    //   戻り値: [name: "pure_random_forest"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す],
    //   引数: [position: 探索対象の局面] [limits: 探索の上限],
    //   戻り値: [result: 探索結果。info に停止理由を書く],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;
    using Engine::search;

    // {
    //   責務: [history_aware: 履歴つき探索を実装しているため true を返す],
    //   戻り値: [aware: true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool history_aware() const override;

    // {
    //   責務: [search: 履歴つきの探索要求を処理し、千日手の判定へ実対局の履歴を渡す],
    //   引数: [request: 局面・上限・履歴。履歴の末尾は局面と一致すること],
    //   戻り値: [result: 探索結果],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 履歴が空、または末尾が局面と一致しない]
    // }
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    // {
    //   責務: [request_cancel: 実行中または次の探索へ中断を要求する],
    //   副作用: [cancel_ が true になる。clear_cancel まで探索は打ち切られる],
    //   エラー: [なし]
    // }
    void request_cancel() noexcept;

    // {
    //   責務: [clear_cancel: 中断要求を取り消す],
    //   副作用: [cancel_ が false になる],
    //   エラー: [なし]
    // }
    void clear_cancel() noexcept;

    // {
    //   責務: [cancel_requested: 中断要求が立っているかを返す],
    //   戻り値: [requested: 旗が立っていれば true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool cancel_requested() const noexcept;

    // {
    //   責務: [model: 固定されている森を読み取り専用で返す],
    //   戻り値: [model: 学習済みの森],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const RandomForest& model() const noexcept;

    // {
    //   責務: [heldout_mse: 既定の学習で得た held-out の予測誤差を返す（外部から森を渡した時は空）],
    //   戻り値: [mse: 平均二乗誤差。無ければ空],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::optional<double> heldout_mse() const noexcept;

  private:
    RandomForestConfig config_;
    std::shared_ptr<const RandomForest> model_;
    std::optional<double> heldout_mse_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::random_forest
