#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::gbm {

// 固定特徴の版。学習済みモデルと一緒に保存し、版が違えば読み込みを拒否する（Issue #478）
inline constexpr std::uint32_t kFeatureSchemaVersion = 1;

// 特徴の個数。駒種14×手番相対2（自・相手）と持ち駒7×手番相対2の合計（Issue #478）
inline constexpr std::size_t kFeatureCount = 42;

using FeatureVector = std::array<double, kFeatureCount>;

/*
{
  "責務": { "GradientBoostingEngineConfig": "Gradient Boosting 個体の予算の設定を保持する" },
  "フィールド": {
    "default_node_limit": "node_limit が無いときに評価する後継局面数の上限（暫定 preset、#478）",
    "score_scale_cp": "根視点の評価値 0.5 からの差を評価値 cp へ写す倍率（暫定 preset、#478）"
  },
  "補足": ["暫定 preset の値は設定と一緒に Registry の hash へ入れる（#478）"]
}
*/
struct GradientBoostingEngineConfig {
    std::uint64_t default_node_limit{1000}; // 暫定 preset（#478）
    std::int32_t score_scale_cp{1000};      // 暫定 preset（#478）
};

/*
{
  "責務": { "GradientBoostingTrainConfig": "逐次木の学習設定を保持する。既定値は #478 の v1 仕様" },
  "フィールド": {
    "learning_rate": "各木の寄与の縮小率 η。既定 0.05（#478 v1）",
    "rounds": "木を追加する上限。既定 100（#478 v1）",
    "max_depth": "木の深さ。既定 3（#478 v1）",
    "min_leaf_samples": "葉に残す最小の訓練標本数（暫定 preset、#478）",
    "early_stopping_patience": "heldout の二乗誤差が改善しない連続木数の上限（暫定 preset、#478）"
  },
  "補足": ["学習順序と η は保存形式に残す"]
}
*/
struct GradientBoostingTrainConfig {
    double learning_rate{0.05};                // #478 v1
    std::uint32_t rounds{100};                 // #478 v1
    std::uint32_t max_depth{3};                // #478 v1
    std::size_t min_leaf_samples{8};           // 暫定 preset（#478）
    std::uint32_t early_stopping_patience{10}; // 暫定 preset（#478）
};

/*
{
  "責務": { "TreeNode": "回帰木の1節点を保持する" },
  "フィールド": {
    "leaf": "葉なら true",
    "feature": "分岐に使う特徴の添字（葉では未使用）",
    "threshold": "分岐の閾値。x[feature] <= threshold なら左へ進む（葉では未使用）",
    "left": "左の子の節点添字（葉では未使用）",
    "right": "右の子の節点添字（葉では未使用）",
    "value": "葉の出力値（葉では使用、分岐では未使用）"
  }
}
*/
struct TreeNode {
    bool leaf{true};
    std::size_t feature{0};
    double threshold{0.0};
    std::size_t left{0};
    std::size_t right{0};
    double value{0.0};
};

/*
{
  "責務": { "RegressionTree": "二乗誤差で当てた回帰木を、節点列として保持して予測する" },
  "フィールド": { "nodes": "節点列。添字 0 が根" },
  "補足": ["深さは学習設定の max_depth 以下になる"]
}
*/
struct RegressionTree {
    std::vector<TreeNode> nodes{};

    /*
    {
      "責務": { "predict": "特徴量から根を起点に葉まで進み、葉の出力値を返す" },
      "引数": { "features": "固定特徴量" },
      "戻り値": { "value": "葉の出力値" },
      "副作用": { "状態": "なし" },
      "エラー": { "std::invalid_argument": "節点列が空のとき" }
    }
    */
    [[nodiscard]] double predict(const FeatureVector& features) const;
};

/*
{
  "責務": { "GradientBoostingModel": "加算モデル base + η Σ tree を保持し、学習順の木で予測する" },
  "フィールド": {
    "feature_schema_version": "学習時の固定特徴の版",
    "base": "初期値。訓練標本の目的変数の平均",
    "learning_rate": "縮小率 η",
    "trees": "学習順に並んだ木。添字が小さいほど先に学習された"
  },
  "補足": ["目的変数は手番側から見た結果 [0,1]（勝ち 1、引分 0.5、負け 0）"]
}
*/
struct GradientBoostingModel {
    std::uint32_t feature_schema_version{kFeatureSchemaVersion};
    double base{0.5};
    double learning_rate{0.05};
    std::vector<RegressionTree> trees{};

    /*
    {
      "責務": { "predict": "base と全木の縮小された出力の和を返す" },
      "引数": { "features": "固定特徴量" },
      "戻り値": { "value": "手番側から見た予測値（範囲は保証しない）" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] double predict(const FeatureVector& features) const;
};

/*
{
  "責務": { "TrainingSample": "1 局面の固定特徴、手番側の目的変数、対局 ID を保持する" },
  "フィールド": {
    "features": "固定特徴量",
    "label": "局面の手番側から見た結果 [0,1]",
    "game_id": "由来の対局 ID。train/heldout の分割は対局単位で行う"
  }
}
*/
struct TrainingSample {
    FeatureVector features{};
    double label{0.5};
    std::uint64_t game_id{0};
};

/*
{
  "責務": { "TrainReport": "学習の経過と停止理由を保持する" },
  "フィールド": {
    "rounds_trained": "実際に追加した木の数（早期停止前の値）",
    "best_round": "heldout が最良だった木の数。残す木の数になる",
    "stop_reason": "rounds（上限まで）または early_stop（早期停止）",
    "train_mse_before": "木を入れる前の訓練二乗誤差",
    "train_mse_after": "最終モデルの訓練二乗誤差",
    "heldout_mse_before": "木を入れる前の heldout 二乗誤差",
    "heldout_mse_after": "最終モデルの heldout 二乗誤差"
  }
}
*/
struct TrainReport {
    std::size_t rounds_trained{0};
    std::size_t best_round{0};
    std::string stop_reason{};
    double train_mse_before{0.0};
    double train_mse_after{0.0};
    double heldout_mse_before{0.0};
    double heldout_mse_after{0.0};
};

/*
{
  "責務": { "TrainResult": "学習済みモデルと経過を一緒に返す" },
  "フィールド": { "model": "学習済みモデル", "report": "学習の経過" }
}
*/
struct TrainResult {
    GradientBoostingModel model{};
    TrainReport report{};
};

/*
{
  "責務": { "TrainHeldoutSplit": "対局単位で分けた訓練標本と heldout 標本の組" },
  "フィールド": { "train": "訓練標本", "heldout": "heldout 標本" }
}
*/
struct TrainHeldoutSplit {
    std::vector<TrainingSample> train{};
    std::vector<TrainingSample> heldout{};
};

/*
{
  "責務": { "extract_features": "局面を手番側視点の固定特徴量へ写す" },
  "処理": [
    "盤上の駒を駒種（成りを含む14種）と手番相対（自・相手）で数える",
    "持ち駒を駒種（7種）と手番相対（自・相手）で数える",
    "並びは kFeatureCount の固定順に従う"
  ],
  "引数": { "position": "特徴を作る局面" },
  "戻り値": { "features": "固定特徴量。手番側が自分側" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] FeatureVector extract_features(const Position& position);

/*
{
  "責務": { "terminal_value_for": "終端の判定を、指定した視点から見た結果 [0,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が視点なら 1、そうでなければ 0",
    "敗者があれば、敗者が視点なら 0、そうでなければ 1",
    "どちらも無ければ 0.5"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（絶対の先後で表す）",
    "perspective": "値を見る側の手番"
  },
  "戻り値": { "value": "視点から見た結果。[0,1]" },
  "副作用": { "状態": "なし" },
  "補足": ["勝者と敗者を入れ替えると値は 1 - v になる（単体試験で確かめる）"]
}
*/
[[nodiscard]] double terminal_value_for(const TerminalPositionResult& terminal, Color perspective);

/*
{
  "責務": { "repetition_value_for": "千日手の判定結果を、指定した視点から見た結果 [0,1] に変換する" },
  "処理": [
    "千日手でなければ空を返す",
    "通常の千日手は 0.5",
    "連続王手の千日手は、反則側が視点なら 0、相手なら 1"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "perspective": "値を見る側の手番"
  },
  "戻り値": { "value": "視点から見た結果。千日手でなければ空" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] std::optional<double> repetition_value_for(RepetitionStatus status, Color perspective);

/*
{
  "責務": { "root_value_of_successor": "後継局面の相手側予測を、根の手番から見た値へ写す" },
  "処理": ["後継局面の手番は相手なので、根視点の値は 1 - 相手側の予測値"],
  "引数": { "successor_prediction": "後継局面の手番（相手）から見た予測値" },
  "戻り値": { "value": "根の手番から見た値（符号反転済み）" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] double root_value_of_successor(double successor_prediction);

/*
{
  "責務": { "generate_selfplay_samples": "seed 付きの一様ランダム着手の自己対局から、局面ごとの学習標本を作る" },
  "処理": [
    "初期局面から games 局を、合法手の一様乱数で指し進める",
    "各局面の特徴と手番を記録し、終局後に手番側から見た結果を目的変数にする",
    "max_plies に達した局は引分（0.5）として扱う",
    "千日手は Core の判定を使う"
  ],
  "引数": {
    "seed": "乱数の種。同じ値なら同じ標本になる",
    "games": "生成する対局数",
    "max_plies": "1 局の打ち切り手数"
  },
  "戻り値": { "samples": "局面ごとの標本。game_id は 1 から始まる対局番号" },
  "副作用": { "状態": "なし" },
  "補足": ["外部棋譜とは分けて扱う（#478 の学習設計）"]
}
*/
[[nodiscard]] std::vector<TrainingSample> generate_selfplay_samples(std::uint64_t seed, std::size_t games,
                                                                    std::uint32_t max_plies);

/*
{
  "責務": { "split_by_game": "対局 ID を剰余で振り分け、同じ対局の局面を必ず同じ側へ入れる" },
  "処理": [
    "game_id を heldout_modulo で割った余りが 0 の対局を heldout に入れる",
    "それ以外の対局を train に入れる"
  ],
  "引数": {
    "samples": "分割する標本",
    "heldout_modulo": "heldout の割合を決める剰余。2 以上"
  },
  "戻り値": { "split": "対局単位の分割結果" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "heldout_modulo が 2 未満のとき" }
}
*/
[[nodiscard]] TrainHeldoutSplit split_by_game(const std::vector<TrainingSample>& samples, std::uint32_t heldout_modulo);

/*
{
  "責務": { "train_gradient_boosting": "残差に木を順次当てはめ、heldout の二乗誤差で早期停止する加算モデルを学習する" },
  "処理": [
    "base を訓練目的変数の平均にし、予測を base で初期化する",
    "各 round で現在の残差に深さ max_depth の回帰木を二乗誤差で当てはめ、η 倍して予測へ足す",
    "heldout の二乗誤差が early_stopping_patience 回改善しなければ止める",
    "最良だった木数へ切り詰め、学習順序と η を残して経過を TrainReport へ書く"
  ],
  "引数": {
    "train": "訓練標本",
    "heldout": "heldout 標本（早期停止の判定に使う）",
    "config": "学習設定"
  },
  "戻り値": { "result": "学習済みモデルと経過" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "訓練または heldout が空、learning_rate が有限正数でない、max_depth が 0 のとき" }
}
*/
[[nodiscard]] TrainResult train_gradient_boosting(const std::vector<TrainingSample>& train,
                                                  const std::vector<TrainingSample>& heldout,
                                                  const GradientBoostingTrainConfig& config = {});

/*
{
  "責務": { "serialize_model": "モデルを学習順序・η・特徴版を含む text 形式にする" },
  "引数": { "model": "保存するモデル" },
  "戻り値": { "text": "text 形式のモデル。parse_model で同じモデルに戻せる" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] std::string serialize_model(const GradientBoostingModel& model);

/*
{
  "責務": { "parse_model": "serialize_model の出力を読み、モデルへ戻す" },
  "処理": [
    "先頭行の版と特徴個数を確かめる",
    "木ごとの節点数と節点の値を読む",
    "子の添字と特徴添字が範囲内かを確かめる"
  ],
  "引数": { "text": "serialize_model の出力" },
  "戻り値": { "model": "読み込んだモデル" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "形式・版・特徴個数・添字の範囲が不正なとき" }
}
*/
[[nodiscard]] GradientBoostingModel parse_model(std::string_view text);

/*
{
  "責務": { "GradientBoostingEngine": "学習済みモデルで合法後継を評価し、根視点の値が最大の手を指す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、先頭を fallback として最初から確保する",
    "後継局面ごとに終端・千日手を Core で判定し、非終端はモデルで予測する",
    "node_limit・time_limit・中断旗を各後継の前に確かめ、評価済みの手のうち根視点の値が最大の手を返す"
  ],
  "フィールド": {
    "model_": "固定の学習済みモデル（対局中は変わらない）",
    "config_": "予算の設定",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "合法手と終局は Core の判定だけを使い、独自の合法手生成をしない",
    "予測値は手番側視点。根視点への変換は root_value_of_successor で行う",
    "同値の手は先に列挙された手を選ぶため、同じ入力なら同じ結果になる"
  ]
}
*/
class GradientBoostingEngine final : public Engine {
  public:
    /*
    {
      "責務": { "GradientBoostingEngine": "学習済みモデルと設定を受けて Engine を作る" },
      "引数": {
        "model": "学習済みモデル",
        "config": "予算の設定。既定値は暫定 preset（#478）"
      }
    }
    */
    explicit GradientBoostingEngine(GradientBoostingModel model, GradientBoostingEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_gradient_boosting" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限。depth_limit は使わない"
      },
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
      "責務": { "search": "履歴つきの探索要求を処理する。千日手判定に実対局の履歴を使う" },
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
      "責務": { "model": "固定モデルを読み取り専用で返す" },
      "戻り値": { "model": "固定モデルへの参照" }
    }
    */
    [[nodiscard]] const GradientBoostingModel& model() const noexcept;

  private:
    /*
    {
      "責務": { "search_with_history": "履歴を受け取る探索本体。両方の search から呼ばれる" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限", "history": "局面履歴。末尾は position" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history);

    GradientBoostingModel model_;
    GradientBoostingEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::gbm
