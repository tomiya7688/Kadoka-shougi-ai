#pragma once

// {
//   責務: [ファジィ評価と同特徴の線形評価を αβ 探索の Evaluator にし、1-ply と反復深化の Engine、Registry の個体を提供する（#440）],
//   依存: [kadoka/fuzzy/knowledge.hpp, kadoka_shogi_alpha_beta, kadoka_shogi_best_manifest, kadoka_shogi_core]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/fuzzy/knowledge.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace kadoka::fuzzy {

// 評価値の倍率。出力0..1を -kEvaluationScale..kEvaluationScale に写す。暫定値（#440）。
inline constexpr int kEvaluationScale = 3000;

/*
{
  "責務": { "FuzzyEvaluator": "手番側の特徴を知識で推論し、局面評価の出力を整数の評価値にする" },
  "フィールド": { "knowledge_": "対局中は固定する知識の複製", "method_": "推論方式" },
  "補足": ["評価値は勝率ではない。詰みの点は探索側が扱い、この評価より常に優先する"]
}
*/
class FuzzyEvaluator final : public alpha_beta::Evaluator {
  public:
    // {
    //   責務: [FuzzyEvaluator: 知識を複製して評価器を作る],
    //   引数: [knowledge: 知識] [method: 推論方式],
    //   エラー: [不正な知識は std::invalid_argument]
    // }
    explicit FuzzyEvaluator(KnowledgeSet knowledge, InferenceMethod method = InferenceMethod::Mamdani);

    // {
    //   責務: [evaluate: 手番側の視点の評価値を返す],
    //   引数: [position: 局面],
    //   戻り値: [(出力-0.5)*2*kEvaluationScale を丸めた値]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    KnowledgeSet knowledge_;
    InferenceMethod method_;
};

/*
{
  "責務": { "LinearFeatureEvaluator": "ファジィ評価と同じ特徴を固定の重みで足す比較用の基準" },
  "補足": ["欠損した特徴は寄与0にする。重みは暫定値（#440）"]
}
*/
class LinearFeatureEvaluator final : public alpha_beta::Evaluator {
  public:
    // {
    //   責務: [evaluate: 特徴の重み付き和を返す],
    //   引数: [position: 局面],
    //   戻り値: [手番側の視点の評価値]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [make_named_evaluator: 名前から初期知識の評価器を作る（USI の EvalTerms 用）],
//   引数: [name: fuzzy（Mamdani）、fuzzy_sugeno、fuzzy_linear],
//   戻り値: [評価器。知らない名前は nullptr]
// }
std::unique_ptr<alpha_beta::Evaluator> make_named_evaluator(std::string_view name);

/*
{
  "責務": { "FuzzyEngineConfig": "Engine の評価と探索の設定を保持する" },
  "フィールド": {
    "knowledge": "対局中は固定する知識",
    "method": "推論方式",
    "linear_baseline": "真なら知識を使わず線形評価にする（比較用）",
    "max_depth": "反復深化の最大の深さ。1 なら 1-ply（暫定の既定値2、#440）",
    "node_limit": "制限の指定が無い時のノード数の上限（暫定値、#440）",
    "quiescence_depth": "葉から取り合いを読む静止探索の最大の手数。0 は静止探索なし（対局で未検証のため既定は0、#440）"
  }
}
*/
struct FuzzyEngineConfig {
    KnowledgeSet knowledge = initial_knowledge();
    InferenceMethod method = InferenceMethod::Mamdani;
    bool linear_baseline = false;
    int max_depth = 2;
    std::int64_t node_limit = 100000;
    int quiescence_depth = 0;
};

/*
{
  "責務": { "FuzzySearchEngine": "ファジィ評価を使う 1-ply / αβ の Engine" },
  "フィールド": { "config_": "設定", "evaluator_": "葉の評価器" },
  "補足": ["合法手と詰みは Core の判定を使う。深さ1が完了しない時も合法手の先頭を返す"]
}
*/
class FuzzySearchEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [FuzzySearchEngine: 設定を検証して評価器を作る],
    //   引数: [config: 設定],
    //   エラー: [不正な知識・深さ・ノード数・静止探索の手数は std::invalid_argument]
    // }
    explicit FuzzySearchEngine(FuzzyEngineConfig config = {});

    // {
    //   責務: [name: Engine の名前を返す],
    //   戻り値: [fuzzy_piyoru]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 制限内で最善手を選び、着手後局面の発火ログを info に残す],
    //   引数: [position: 局面] [limits: 時間・ノード数・深さの制限],
    //   戻り値: [探索結果。合法手が無ければ action は Resign],
    //   処理: [1: 制限を探索の設定にする] [2: αβ で探索する] [3: 最善手を指した局面の推論ログを作る],
    //   補足: ["ログは着手直後の局面（相手視点）の評価で、読み筋の末端ではない。着手理由の断定には使わない"]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    FuzzyEngineConfig config_;
    std::unique_ptr<alpha_beta::Evaluator> evaluator_;
};

// {
//   責務: [make_fuzzy_participant: 設定から共通 Registry の競技個体を作る],
//   引数: [config: 設定],
//   戻り値: [ID 付きの個体。知識の版と本文、探索設定が変われば ID も変わる],
//   エラー: [不正な設定は std::invalid_argument]
// }
best::Participant make_fuzzy_participant(const FuzzyEngineConfig& config);

} // namespace kadoka::fuzzy
