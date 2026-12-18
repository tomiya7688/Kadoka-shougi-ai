#pragma once

#include "kadoka/ai_package/path_history.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  責務: [CandidateScore: 候補手1つの評価値を表す]
  フィールド: [move_usi: 候補のUSI着手, score: 評価値（大きいほど良い）]
  補足: [評価値の大小だけを意味し、確率や勝率ではない]
}
*/
struct CandidateScore {
    std::string move_usi;
    double score{0.0};
};

/*
{
  責務: [EvaluationRequest: 現局面・経路履歴・候補手を評価器へ渡す入力]
  フィールド: [position_sfen: 評価する現局面, history: 経路履歴（所有しない）, candidates_usi: 評価する候補手（入力順）]
  処理: [評価器が局面・履歴・候補手を検証してから使う]
  補足: [history->current_position_sfen() は position_sfen と一致しなければならない]
}
*/
struct EvaluationRequest {
    std::string position_sfen;
    const PathHistory* history{nullptr};
    std::vector<std::string> candidates_usi;
};

/*
{
  責務: [EvaluationResult: 候補手の評価順位と退避利用の有無を返す]
  フィールド: [ranked: 評価値の大きい順に並んだ候補（同点は入力順）, used_fallback: 空モデルの退避評価を使ったか]
}
*/
struct EvaluationResult {
    std::vector<CandidateScore> ranked;
    bool used_fallback{false};
};

/*
{
  責務: [CandidateEvaluator: 現局面と経路履歴から候補手を評価する最小のモデル境界を定める]
  処理: [1: 派生評価器の識別名を返す 2: 入力を検証して候補手を評価順に並べる]
  補足: [評価器はモデルの学習方法を問わない（非学習型も実装できる）]
}
*/
class CandidateEvaluator {
  public:
    /*
    {
      責務: [~CandidateEvaluator: 派生評価器を基底型経由で安全に破棄する]
      処理: [1: 仮想デストラクタとして解放を派生型へ委譲する]
      戻り値: []
    }
    */
    virtual ~CandidateEvaluator() = default;

    /*
    {
      責務: [kind: 評価器の安定した識別名を返す]
      処理: [1: 派生評価器の固定名を返す]
      戻り値: [評価器の識別名]
    }
    */
    [[nodiscard]] virtual std::string_view kind() const noexcept = 0;

    /*
    {
      責務: [evaluate: 候補手を評価値の大きい順に並べる]
      処理: [1: 入力を検証する 2: 派生評価器の規則で評価値を求め順位を決める]
      引数: [request: 現局面・経路履歴・候補手]
      戻り値: [順位付きの候補手と退避利用の有無]
      エラー: [局面・履歴・候補手の不整合なら std::invalid_argument]
    }
    */
    [[nodiscard]] virtual EvaluationResult evaluate(const EvaluationRequest& request) const = 0;
};

/*
{
  責務: [MoveScoreTable: USI着手ごとの学習済み評価値の表]
  補足: [空の表は空モデルとみなし、退避評価に切り替える]
}
*/
using MoveScoreTable = std::unordered_map<std::string, double>;

/*
{
  責務: [HistoryFeatureHook: 経路履歴から候補手ごとの加点を求める差し込み口]
  引数: [history: 経路履歴, move_usi: 評価する候補手]
  戻り値: [加点値（0なら影響なし）]
  補足: [未指定（空の関数）なら加点は 0 とする]
}
*/
using HistoryFeatureHook = std::function<double(const PathHistory& history, std::string_view move_usi)>;

/*
{
  責務: [TableCandidateEvaluator: 着手ごとの評価表と経路加点から候補手を評価する]
  フィールド: [table_: 着手ごとの評価値, hook_: 経路由来の加点（空なら無し）]
  処理: [1: 表が空なら退避評価（入力順・評価値0）を返す 2: 表の値と経路加点を足し、大きい順に並べる]
  補足: [退避評価では経路加点を使わない]
}
*/
class TableCandidateEvaluator final : public CandidateEvaluator {
  public:
    /*
    {
      責務: [TableCandidateEvaluator: 評価表と任意の経路加点を指定して評価器を作る]
      処理: [1: 表と加点の差し込み口を保存する]
      引数: [table: 着手ごとの評価値（空なら退避評価）, hook: 経路加点（省略可）]
      戻り値: []
    }
    */
    explicit TableCandidateEvaluator(MoveScoreTable table, HistoryFeatureHook hook = {});

    /*
    {
      責務: [kind: 表ベース評価器の識別名を返す]
      処理: [1: 固定名を返す]
      戻り値: [kadoka.path_evaluator.table]
    }
    */
    [[nodiscard]] std::string_view kind() const noexcept override;

    /*
    {
      責務: [evaluate: 表と経路加点で候補手を並べる]
      処理: [1: 入力を検証する 2: 空モデルなら退避評価を返す 3: 評価値を求め安定ソートで順位を決める]
      引数: [request: 現局面・経路履歴・候補手]
      戻り値: [順位付きの候補手と退避利用の有無]
      エラー: [局面・履歴・候補手の不整合なら std::invalid_argument]
    }
    */
    [[nodiscard]] EvaluationResult evaluate(const EvaluationRequest& request) const override;

  private:
    MoveScoreTable table_{};
    HistoryFeatureHook hook_{};
};

} // namespace kadoka::shogi::ai_package
