#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/naive_bayes/naive_bayes_model.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::pure_naive_bayes {

// Registry ID（Registry ID）の識別子。Issue #481 の Registry ID として固定する。
inline constexpr std::string_view kPureNaiveBayesRegistryId = "pure_naive_bayes";

// 終局の評価値の大きさ（cp）。通常の評価値よりずっと大きい値として扱う
inline constexpr std::int32_t kTerminalScoreCp = 100000;

/*
{
  "責務": { "PureNaiveBayesOptions": "Naive Bayes 個体の学習データ生成と探索の設定を保持する" },
  "フィールド": {
    "seed": "自己生成の学習データの乱数の種。同じ設定なら同じ checkpoint になる",
    "training_games": "学習用に生成するランダム対局の数（暫定 #481）",
    "max_playout_plies": "1 局の生成手数の上限。超えた対局は勝敗が無いので学習に使わない（暫定 #481）",
    "heldout_modulus": "対局番号を この値で割った余りが (この値 - 1) の対局を heldout にする。対局単位で分割する（暫定 #481）",
    "smoothing_alpha": "条件付き頻度の加算平滑化の値（0より大きい）",
    "default_node_limit": "node_limit が無い時の評価する根手の数の上限（暫定 #481）",
    "score_scale_cp": "対数オッズから評価値 cp へ写す倍率（暫定 #481）"
  },
  "補足": ["既定値は暫定の設定。対局試験の結果で変わり得るため、変えた時は設定の hash も変える"]
}
*/
struct PureNaiveBayesOptions {
    std::uint64_t seed = 1;
    std::size_t training_games = 32; // 暫定 #481
    std::uint32_t max_playout_plies = 200; // 暫定 #481
    std::size_t heldout_modulus = 5; // 暫定 #481
    double smoothing_alpha = 1.0;
    std::uint64_t default_node_limit = 100000; // 暫定 #481
    std::int32_t score_scale_cp = 100; // 暫定 #481
};

/*
{
  "責務": { "TrainingReport": "学習データ生成と heldout 評価の記録を保持する" },
  "フィールド": {
    "decisive_games": "勝敗が付いた対局の数",
    "train_positions": "train 対局から作った学習局面の数",
    "heldout_positions": "heldout 対局から作った評価局面の数",
    "heldout_accuracy": "heldout 局面で勝敗の符号を当てた割合（局面が無ければ 0）"
  }
}
*/
struct TrainingReport {
    std::size_t decisive_games = 0;
    std::size_t train_positions = 0;
    std::size_t heldout_positions = 0;
    double heldout_accuracy = 0.0;
};

/*
{
  "責務": { "NaiveBayesCheckpoint": "学習済みモデルと学習記録の組を保持する。対局中は変えない" },
  "フィールド": {
    "model": "学習済みの Naive Bayes モデル",
    "report": "学習データと heldout 評価の記録"
  }
}
*/
struct NaiveBayesCheckpoint {
    naive_bayes::NaiveBayesModel model{};
    TrainingReport report{};
};

/*
{
  "責務": { "extract_features": "局面を、指定した側から見た離散化特徴の列にする" },
  "処理": [
    "81 マスごとに 空・mover の駒・相手の駒（駒種ごと）の 29 カテゴリ",
    "持ち駒は両者の駒種ごとに 0・1・2 以上の 3 カテゴリ",
    "特徴の並びは feature_category_counts と同じ"
  ],
  "引数": {
    "position": "特徴を作る局面",
    "mover": "特徴の視点となる側（手番側とは限らない）"
  },
  "戻り値": { "values": "特徴ごとのカテゴリ番号の列" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "局面は Core が作るものを前提とする" }
}
*/
[[nodiscard]] std::vector<std::size_t> extract_features(const Position& position, Color mover);

/*
{
  "責務": { "feature_category_counts": "extract_features の各特徴のカテゴリ数の列を返す" },
  "戻り値": { "counts": "盤面 81 特徴（各 29）と持ち駒 14 特徴（各 3）の列" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] std::vector<std::size_t> feature_category_counts();

/*
{
  "責務": { "train_checkpoint": "自己生成のランダム対局から学習データを作り、train で学習して heldout で評価する" },
  "処理": [
    "seed から乱数を作り、各対局で合法手を一様に選んで max_playout_plies まで進める",
    "対局番号が heldout_modulus の余り (modulus - 1) なら heldout、それ以外は train に振り分ける",
    "勝敗が付いた対局だけ、各局面の直前の手番側を正例（勝ち）か負例（負け）でラベルする",
    "train で fit し、heldout の局面で符号を当てた割合を記録する"
  ],
  "引数": { "options": "学習データ生成と平滑化の設定" },
  "戻り値": { "checkpoint": "学習済みモデルと記録" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "heldout_modulus が0、または smoothing_alpha が0以下" }
}
*/
[[nodiscard]] NaiveBayesCheckpoint train_checkpoint(const PureNaiveBayesOptions& options);

/*
{
  "責務": { "PureNaiveBayesEngine": "根手ごとに合法後継の勝敗の対数オッズを求め、最も良い手を指す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、無ければ指さずに終える",
    "各根手の後継を終局判定し、終局なら勝敗に応じた評価、そうでなければ Naive Bayes の対数オッズを使う",
    "node_limit と time_limit を確かめながら評価し、評価値が最大の根手を返す。1つも評価できなければ合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": {
    "options_": "探索と学習の設定（構築時に固定）",
    "checkpoint_": "学習済みモデル（構築時に作り、対局中は変えない）"
  },
  "補足": [
    "合法手と終局は Core の判定だけを使い、独自の合法手生成をしない",
    "探索専用の方式ではなく学習型。学習は構築時に1回だけ行う（#481）",
    "探索結果は局面・設定・時間に依らず決定的。乱数は学習データ生成にだけ使う"
  ]
}
*/
class PureNaiveBayesEngine final : public Engine {
  public:
    using Engine::search;

    // {
    //   責務: [PureNaiveBayesEngine: 設定から checkpoint を学習して Engine を作る],
    //   引数: [options: 学習と探索の設定],
    //   戻り値: [engine: 作った Engine],
    //   副作用: [なし（学習は内部状態を作るだけ）],
    //   エラー: [train_checkpoint と同じ std::invalid_argument]
    // }
    explicit PureNaiveBayesEngine(PureNaiveBayesOptions options = {});

    // {
    //   責務: [name: Engine の表示名（Registry ID）を返す],
    //   戻り値: [name: "pure_naive_bayes"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手を Naive Bayes の評価で選ぶ],
    //   処理: [1: 合法手を生成する] [2: 根手ごとに後継を評価する（時間・ノード上限を確かめる）] [3: 最大の根手を返す],
    //   引数: [position: 探索する局面（変更しない）] [limits: node_limit は評価する根手の数、time_limit は時間上限],
    //   戻り値: [result: 合法手（無ければ空）・評価値・評価した根手の数・停止理由の説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    // {
    //   責務: [training_report: 構築時の学習記録を返す],
    //   戻り値: [report: heldout 評価などの記録],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const TrainingReport& training_report() const noexcept;

  private:
    PureNaiveBayesOptions options_;
    NaiveBayesCheckpoint checkpoint_;
};

/*
{
  "責務": { "make_pure_naive_bayes_participant": "設定から Registry に登録する pure_naive_bayes の競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "学習データの設定と探索の上限を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "options": "個体の学習と探索の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] best::Participant make_pure_naive_bayes_participant(const PureNaiveBayesOptions& options = {});

} // namespace kadoka::shogi::pure_naive_bayes
