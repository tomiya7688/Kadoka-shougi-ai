#pragma once

// {
//   責務: [Kuhn ポーカーを使う CFR の参照実装を提供する。不完全情報の情報集合・確率的な配札・後悔の更新・平均戦略・厳密な exploitability を検証できる],
//   依存: [kadoka_tears_golem の regret_core]
// }

#include "kadoka/tears_golem/regret_core.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kadoka::tears_golem {

// {
//   責務: [KuhnCfrSolver: Kuhn ポーカーに対して CFR / CFR+ / DCFR を反復する参照ソルバ],
//   処理: [1: iterate で全配札を辿り、情報集合ごとに後悔と平均戦略の累積を更新する] [2: average_strategy で平均戦略を返す] [3: exploitability で厳密な最良応答との差を返す],
//   フィールド: [config_: 更新則と割引指数] [table_: 情報集合ごとの累積] [iterations_: 完了した反復数]
//   補足: [行動は p（パス）と b（ベット）。ゲーム値の既知値は第1手番で -1/18]
// }
class KuhnCfrSolver {
  public:
    // {
    //   責務: [KuhnCfrSolver: 設定を検査して空の表で作る],
    //   処理: [1: validate_cfr_config で設定を検査する] [2: 反復数0の空の表にする],
    //   引数: [config: 更新則と割引指数],
    //   戻り値: [],
    //   副作用: [なし],
    //   エラー: [設定が不正なら std::invalid_argument]
    // }
    explicit KuhnCfrSolver(CfrConfig config = {});

    // {
    //   責務: [iterate: 1回の反復（全6配札）を行い、後悔と平均戦略を更新する],
    //   処理: [1: DCFR なら既存の後悔と平均戦略を割引する] [2: 6配札を等確率で辿り、情報集合ごとに後悔と平均戦略を積む] [3: 反復数を1増やす],
    //   引数: [],
    //   戻り値: [],
    //   副作用: [表と反復数を更新する],
    //   エラー: [なし]
    // }
    void iterate();

    // {
    //   責務: [restore: 保存された regret model と average strategy model から状態を復元する（再開用）],
    //   処理: [1: 両表の情報集合の識別子が一致するか確かめる] [2: 累積後悔と平均戦略の累積を写す] [3: 反復数を設定する],
    //   引数: [regret: 累積後悔の表] [average: 平均戦略の累積の表] [iterations: 完了した反復数] [config: 復元時の更新則（artifact の variant と一致すること）],
    //   戻り値: [],
    //   副作用: [表と反復数を置き換える],
    //   エラー: [識別子の不一致や更新則の不一致なら std::invalid_argument]
    // }
    void restore(const RegretTable& regret, const RegretTable& average, std::uint64_t iterations,
                 const CfrConfig& config);

    // {
    //   責務: [iterations: 完了した反復数を返す],
    //   戻り値: [iterations: 反復数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::uint64_t iterations() const noexcept;

    // {
    //   責務: [table: 情報集合の表を読み取り専用で返す],
    //   戻り値: [table: 累積の表],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const RegretTable& table() const noexcept;

    // {
    //   責務: [average_strategy: 情報集合の平均戦略（行動 p, b の確率）を返す],
    //   処理: [1: 平均戦略の累積を正規化する] [2: 累積が0なら一様にする] [3: 未知の情報集合も一様にする],
    //   引数: [key: 情報集合の識別子（手札の数字と行動履歴。例: 0pb）],
    //   戻り値: [probabilities: 行動 p, b の確率],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<double> average_strategy(const std::string& key) const;

    // {
    //   責務: [game_value: 両者が平均戦略を使う時の第1手番の期待利得を返す（既知値は -1/18）],
    //   処理: [1: 6配札について平均戦略どうしの対局の利得を求める] [2: 等確率で平均する],
    //   戻り値: [value: 第1手番の期待利得],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double game_value() const;

    // {
    //   責務: [exploitability: 平均戦略に対する両者の最良応答の利得の平均を返す（0 に近いほど均衡に近い）],
    //   処理: [1: 第1手番の情報集合 12 個の純粋戦略（2^6）を総当たりし、最良応答の利得を求める] [2: 第2手番も同様に求める] [3: (最良応答1 + 最良応答2) / 2 を返す],
    //   戻り値: [value: 非負の exploitability],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double exploitability() const;

  private:
    // {
    //   責務: [cfr: 1つの履歴から再帰的に後悔と平均戦略を更新し、第1手番視点の期待利得を返す],
    //   処理: [1: 終端なら利得を返す] [2: 手番の情報集合で regret matching の戦略を求める] [3: 各行動を再帰で評価する] [4: 相手の到達確率で後悔を積む] [5: 自分の到達確率で平均戦略を積む],
    //   引数: [deal: 手札の組] [history: 行動履歴] [reach0: 第1手番の到達確率（配札の確率を含む）] [reach1: 第2手番の到達確率（配札の確率を含む）] [iteration: 1始まりの反復番号],
    //   戻り値: [utility: 第1手番視点の期待利得],
    //   副作用: [table_ を更新する],
    //   エラー: [なし]
    // }
    double cfr(const std::array<int, 2>& deal, const std::string& history, double reach0, double reach1,
               std::uint64_t iteration);

    // {
    //   責務: [apply_discount: DCFR の割引を既存の累積に掛ける],
    //   処理: [1: 正の後悔と負の後悔を別の係数で割引する] [2: 平均戦略の累積を (t/(t+1))^gamma で割引する],
    //   引数: [iteration: 今回の1始まりの反復番号],
    //   戻り値: [],
    //   副作用: [table_ を更新する],
    //   エラー: [なし]
    // }
    void apply_discount(std::uint64_t iteration);

    // {
    //   責務: [evaluate: 配札と履歴から第1手番視点の利得を、指定した手番の純粋戦略と平均戦略で求める],
    //   処理: [1: 終端なら利得を返す] [2: 最良応答側は純粋戦略の行動、相手側は平均戦略の確率で分岐する],
    //   引数: [deal: 手札の組] [history: 行動履歴] [best_responder: 最良応答する手番（-1 なら両者とも平均戦略）] [pure: 最良応答側の情報集合から行動番号への対応],
    //   戻り値: [utility: 第1手番視点の期待利得],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double evaluate(const std::array<int, 2>& deal, const std::string& history, int best_responder,
                                  const std::map<std::string, int>* pure) const;

    // {
    //   責務: [best_response_value: 指定した手番の最良応答の利得（その手番視点）を総当たりで求める],
    //   処理: [1: 手番の情報集合の一覧を作る] [2: 各純粋戦略を全配札で評価する] [3: 最大を返す],
    //   引数: [responder: 最良応答する手番（0 または 1）],
    //   戻り値: [value: その手番視点の最良応答の期待利得],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double best_response_value(int responder) const;

    CfrConfig config_{};
    RegretTable table_{};
    std::uint64_t iterations_ = 0;
};

// {
//   責務: [kuhn_payoff_p1: 終端履歴の第1手番の利得を返す],
//   処理: [1: pp はショーダウン（ante 1）、bp は第1手番の勝ち（+1）、pbp は第1手番のフォールド（-1）、bb と pbb はショーダウン（ベット込み 2）],
//   引数: [deal: 手札の組（0 が最弱、2 が最強）] [history: 終端の行動履歴],
//   戻り値: [utility: 第1手番の利得],
//   副作用: [なし],
//   エラー: [終端でない履歴は std::invalid_argument]
// }
[[nodiscard]] double kuhn_payoff_p1(const std::array<int, 2>& deal, const std::string& history);

// {
//   責務: [kuhn_deals: 手札の全組（6通り、等確率）を返す],
//   処理: [1: 2人の手札を相異なる組で列挙する],
//   戻り値: [deals: 6通りの手札の組],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<std::array<int, 2>> kuhn_deals();

} // namespace kadoka::tears_golem
