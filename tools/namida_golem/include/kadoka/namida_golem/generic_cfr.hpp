#pragma once

#include "kadoka/namida_golem/cfr_solver.hpp"
#include "kadoka/namida_golem/extensive_game.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::namida_golem {

// {
//   責務: [Profile: 情報集合番号ごとの行動確率の組を表す],
//   補足: [外側の添字は ExplicitGame::infosets の番号、内側の添字は行動の並び順]
// }
using Profile = std::vector<std::vector<double>>;

// {
//   責務: [GenericCfrSolver: 任意の ExplicitGame に対して CFR / CFR+ / DCFR を同時更新で実行し、後悔和と戦略和を情報集合ごとに保持する],
//   フィールド: [
//     game: 対象の game tree,
//     variant: 更新規則,
//     params: DCFR の割引指数,
//     iterations_: 実行済みの反復数,
//     node_visits_: 実行済みのノード訪問数（同一計算量の比較に使う）,
//     regret_: 情報集合ごとの後悔和,
//     strategy_sum_: 情報集合ごとの戦略和
//   ],
//   副作用: [run と run_node_budget で後悔和・戦略和・反復数・ノード訪問数を更新する]
//   補足: [1反復は game tree の全ノードを1回ずつ訪れ、全ての配札（chance）について同時に更新する]
// }
class GenericCfrSolver {
  public:
    // {
    //   責務: [コンストラクタ: game tree と更新規則を設定し、全情報集合の後悔和・戦略和を0で初期化する],
    //   引数: [game: 対象の game tree（共有）] [variant: 更新規則] [params: DCFR の割引指数]
    // }
    GenericCfrSolver(std::shared_ptr<const ExplicitGame> game, CfrVariant variant, DiscountParams params = {});

    // {
    //   責務: [run: 指定回数だけ反復する],
    //   引数: [iterations: 追加の反復数]
    //   副作用: [後悔和・戦略和・反復数・ノード訪問数を更新する]
    // }
    void run(std::size_t iterations);

    // {
    //   責務: [run_node_budget: ノード訪問数が budget に達するまで反復する（途中で止めず、最後の反復まで行う）],
    //   引数: [budget: 目標のノード訪問数]
    //   副作用: [run を反復単位で呼ぶ]
    // }
    void run_node_budget(std::uint64_t budget);

    // {
    //   責務: [iterations: 実行済みの反復数を返す],
    //   戻り値: [反復数]
    // }
    std::size_t iterations() const;

    // {
    //   責務: [node_visits: 実行済みのノード訪問数を返す],
    //   戻り値: [ノード訪問数（反復ごとに game tree の全ノード数）]
    // }
    std::uint64_t node_visits() const;

    // {
    //   責務: [variant: 更新規則を返す],
    //   戻り値: [CfrVariant]
    // }
    CfrVariant variant() const;

    // {
    //   責務: [params: DCFR の割引指数を返す],
    //   戻り値: [DiscountParams]
    // }
    DiscountParams params() const;

    // {
    //   責務: [game: 対象の game tree を返す],
    //   戻り値: [game tree への参照]
    // }
    const ExplicitGame& game() const;

    // {
    //   責務: [average_profile: 戦略和を正規化した平均戦略の組を返す。和が0の情報集合は一様分布],
    //   戻り値: [平均戦略の組]
    // }
    Profile average_profile() const;

    // {
    //   責務: [regret_sums: 後悔和を情報集合ごとに返す],
    //   戻り値: [後悔和の組]
    // }
    const std::vector<std::vector<double>>& regret_sums() const;

    // {
    //   責務: [strategy_sums: 戦略和を情報集合ごとに返す],
    //   戻り値: [戦略和の組]
    // }
    const std::vector<std::vector<double>>& strategy_sums() const;

    // {
    //   責務: [exploitability: 平均戦略の搾取可能性（両プレイヤーの最良応答との差の平均）を返す。ナッシュ均衡では0],
    //   戻り値: [0以上の搾取可能性]
    //   補足: [最良応答は情報集合ごとの決定で求める。全純粋戦略の列挙を使わないため、Leduc poker 規模でも計算できる]
    // }
    double exploitability() const;

    // {
    //   責務: [values: 平均戦略の組での各プレイヤーの期待利得を返す],
    //   戻り値: [Player 0 と Player 1 の期待利得]
    // }
    std::array<double, 2> values() const;

    // {
    //   責務: [set_discount_selection: この学習が割引指数をどう選んだかの記録（discount_selection_json）を保持させる],
    //   引数: [json: 自動選択の記録。自動選択を通さずに作ったソルバーでは設定しない]
    //   副作用: [discount_selection_ を更新する。checkpoint には入らない（学習記録と個体の設定が持つ）]
    // }
    void set_discount_selection(std::string json);

    // {
    //   責務: [discount_selection: 割引指数の自動選択の記録を返す],
    //   戻り値: [discount_selection_json の文字列。自動選択を通していなければ空文字列]
    // }
    const std::string& discount_selection() const;

  private:
    std::shared_ptr<const ExplicitGame> game_;
    CfrVariant variant_;
    DiscountParams params_;
    std::size_t iterations_ = 0;
    std::uint64_t node_visits_ = 0;
    std::string discount_selection_;
    std::vector<std::vector<double>> regret_;
    std::vector<std::vector<double>> strategy_sum_;

    friend std::optional<GenericCfrSolver> load_checkpoint(std::shared_ptr<const ExplicitGame> game,
                                                           const std::string& text, std::string* error);
};

// {
//   責務: [DiscountTrial: 割引指数の候補1件の自己計測の結果を表す],
//   フィールド: [params: 試した割引指数] [exploitability: 同じノード訪問数での平均戦略の搾取可能性] [node_visits: 実際に使ったノード訪問数]
// }
struct DiscountTrial {
    DiscountParams params;
    double exploitability = 0.0;
    std::uint64_t node_visits = 0;
};

// {
//   責務: [DiscountSelection: 割引指数の自動選択の結果と根拠を表す],
//   フィールド: [chosen: 選んだ割引指数] [trials: 全候補の計測結果（候補の並び順）] [budget: 候補ごとのノード訪問数の目標]
// }
struct DiscountSelection {
    DiscountParams chosen;
    std::vector<DiscountTrial> trials;
    std::uint64_t budget = 0;
};

// {
//   責務: [default_discount_candidates: 自動選択が試す候補の既定の一覧を返す],
//   戻り値: [先頭が初期候補 (3, -0.5, 2)、続いて (1.5, 0, 2)、gamma と alpha を変えた候補]
//   補足: [固定の既定値ではなく探索の出発点。呼び出し側は別の一覧を渡してよい（#309）]
// }
std::vector<DiscountParams> default_discount_candidates();

// {
//   責務: [select_discount_params: 学習するゲーム自身で各候補を同じノード訪問数だけ実行し、搾取可能性が最小の割引指数を選ぶ],
//   引数: [game: 学習するゲームの game tree] [candidates: 候補の一覧（空なら既定の一覧）] [budget: 候補ごとのノード訪問数]
//   戻り値: [選んだ値と全候補の計測結果。搾取可能性が同じなら先の候補を採る（決定的）],
//   エラー: [budget が0なら std::invalid_argument]
// }
DiscountSelection select_discount_params(std::shared_ptr<const ExplicitGame> game,
                                         std::vector<DiscountParams> candidates, std::uint64_t budget);

// {
//   責務: [discount_selection_json: 自動選択の結果と根拠を学習記録に残す JSON 文字列にする],
//   引数: [selection: 自動選択の結果] [game: 対象ゲーム名]
//   戻り値: [game・budget・chosen・trials を持つ1行の JSON。数値は %.17g]
// }
std::string discount_selection_json(const DiscountSelection& selection, const std::string& game);

// {
//   責務: [serialize_checkpoint: ソルバーの全状態（後悔和・戦略和・反復数・ノード訪問数・割引指数）を版付きのテキストへ直列化する],
//   引数: [solver: 保存するソルバー]
//   戻り値: [1行目が版と game の指紋のヘッダー。数値は16進浮動小数点で完全に往復する]
// }
std::string serialize_checkpoint(const GenericCfrSolver& solver);

// {
//   責務: [load_checkpoint: checkpoint テキストからソルバーを復元する。版・指紋・件数・有限値を検査する],
//   引数: [game: 対象の game tree（指紋が一致する必要がある）] [text: serialize_checkpoint の出力] [error: 失敗理由の出力先。省略可]
//   戻り値: [復元したソルバー。失敗なら空]
// }
std::optional<GenericCfrSolver> load_checkpoint(std::shared_ptr<const ExplicitGame> game, const std::string& text,
                                                std::string* error);

// {
//   責務: [HeldOutResult: 学習に使わない固定方策の相手に対する成績を1件表す],
//   フィールド: [
//     opponent: 相手の方策の種類（uniform / first / last）,
//     value_as_p0: 学習した戦略を Player 0 にした時の期待利得,
//     value_as_p1: 学習した戦略を Player 1 にした時の期待利得,
//     mean: 両座席の平均
//   ]
// }
struct HeldOutResult {
    std::string opponent;
    double value_as_p0 = 0.0;
    double value_as_p1 = 0.0;
    double mean = 0.0;
};

// {
//   責務: [evaluate_held_out: 学習した平均戦略を、学習に使わない固定方策の相手と両座席で対戦させ、期待利得を求める],
//   引数: [game: 対象の game tree] [learned: 学習した平均戦略の組] [opponents: 相手の方策の種類の一覧]
//   戻り値: [相手ごとの成績]
//   補足: [相手の方策は一様・常に先頭・常に末尾の3種。AI Pool の対局は未接続のため、この3種を held-out 相手とする]
// }
std::vector<HeldOutResult> evaluate_held_out(const ExplicitGame& game, const Profile& learned,
                                             const std::vector<std::string>& opponents);

// {
//   責務: [alternative_regret_target: 完全情報の探索で得た代替手の値から後悔の目標値を作る],
//   引数: [q_alternative: 代替手の探索値] [q_chosen: 実際に選んだ手の探索値]
//   戻り値: [max(0, Q_alt - Q_chosen)。代替手が良くなければ0]
//   補足: [探索値は確定した値（厳密値）か、どの程度の推定かを呼び出し側が記録する。未探索の代替手は値を作らない]
// }
double alternative_regret_target(double q_alternative, double q_chosen);

} // namespace kadoka::namida_golem
