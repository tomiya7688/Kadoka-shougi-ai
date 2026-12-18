#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::namida_golem {

// 行動列の値を表す文字列の対応表。キーは情報集合キー（player:card:history）。
using StrategyMap = std::map<std::string, std::vector<double>>;

// {
//   責務: [CfrVariant: 反復の更新規則を選ぶ],
//   フィールド: [
//     vanilla: 割引なしのVanilla CFR,
//     plus: CFR+（後悔を0以上へ切り捨て、戦略和を反復番号で重み付ける）,
//     discounted: DCFR（DiscountParamsで過去の和を割り引く）
//   ]
// }
enum class CfrVariant : std::uint8_t { vanilla, plus, discounted };

// {
//   責務: [DiscountParams: DCFRの割引指数を保持する],
//   フィールド: [alpha: 正の後悔の割引指数] [beta: 負の後悔の割引指数] [gamma: 平均戦略和の割引指数],
//   補足: [既定値 (3.0, -0.5, 2.0) は #309 の実測値（Kuhn と Leduc の、予算150万ノード訪問での搾取可能性の2ゲーム平均が最小。2026-12-18）。Brown and Sandholm 2019 の既定値 (1.5, 0, 2) は比較対象として残す。Goofspiel・Liar's dice・Kuhn 4/5 階級でも検証した結果、ポーカー型では最良に近いが、Goofspiel と Liar's dice では gamma を 3〜4 にした方が良い（設計書の「他のゲームでの検証」）。既定値は据え置き（#309）]
// }
struct DiscountParams {
    double alpha = 3.0; // #309 実測値
    double beta = -0.5; // #309 実測値
    double gamma = 2.0; // #309 実測値
};

// {
//   責務: [ArtifactKind: 保存する表の種類を区別する],
//   フィールド: [regret: 情報集合ごとの後悔和] [average_strategy: 情報集合ごとの平均戦略（確率）]
// }
enum class ArtifactKind : std::uint8_t { regret, average_strategy };

// {
//   責務: [TableRow: 情報集合キーと行動ごとの値を1行で表す],
//   フィールド: [key: 情報集合キー] [values: 行動の並び順に対応する値]
// }
struct TableRow {
    std::string key;
    std::vector<double> values;
};

// {
//   責務: [TableArtifact: 種類・更新規則・反復数を付けた情報集合表を単独のartifactとして扱う],
//   フィールド: [
//     kind: 表の種類,
//     variant: 生成したCFR系の更新規則,
//     game_adapter_version: 対象ゲームのadapter版,
//     iterations: 反復数,
//     rows: 情報集合の表
//   ],
//   補足: [regret と average_strategy は別artifactとして保存し、互いに読み替えない]
// }
struct TableArtifact {
    ArtifactKind kind = ArtifactKind::regret;
    CfrVariant variant = CfrVariant::vanilla;
    std::string game_adapter_version;
    std::size_t iterations = 0;
    std::vector<TableRow> rows;
};

// {
//   責務: [serialize_artifact: 表artifactを版付きのテキスト形式へ直列化する],
//   引数: [artifact: 保存する表]
//   戻り値: [1行目が版・種類・更新規則・反復数のヘッダーになったテキスト全文]
// }
std::string serialize_artifact(const TableArtifact& artifact);

// {
//   責務: [parse_artifact: テキスト形式の表artifactを読み込み、版と形式と数値を検査する],
//   引数: [text: serialize_artifact の出力] [error: 失敗理由の出力先。省略可]
//   戻り値: [読み込めた表。版不一致・形式不正・非有限値なら空]
// }
std::optional<TableArtifact> parse_artifact(const std::string& text, std::string* error);

// {
//   責務: [KuhnCfrSolver: Kuhn poker（3枚・2人・1ベット）でCFR系の反復を実行し、後悔和と平均戦略和を別々に保持する],
//   フィールド: [variant: 更新規則] [params: DCFRの割引指数] [iterations: 実行済みの反復数]
//   副作用: [run で後悔和と戦略和を更新する]
//   補足: [配札は1/6の一様分布のチャンス。情報集合は12個。完全情報ゲームは扱わない]
// }
class KuhnCfrSolver {
  public:
    // {
    //   責務: [コンストラクタ: 更新規則と割引指数を設定し、全情報集合を0で初期化する],
    //   引数: [variant: 更新規則] [params: DCFRの割引指数（vanilla/plusでは使わない）]
    // }
    explicit KuhnCfrSolver(CfrVariant variant, DiscountParams params = {});

    // {
    //   責務: [run: 指定回数だけ同時更新の反復を行う],
    //   引数: [iterations: 追加で行う反復数]
    //   副作用: [後悔和・戦略和・反復数を更新する]
    // }
    void run(std::size_t iterations);

    // {
    //   責務: [iterations: 実行済みの反復数を返す],
    //   戻り値: [反復数]
    // }
    std::size_t iterations() const;

    // {
    //   責務: [variant: 更新規則を返す],
    //   戻り値: [CfrVariant]
    // }
    CfrVariant variant() const;

    // {
    //   責務: [average_strategy_map: 戦略和を正規化した平均戦略を返す。和が0の情報集合は一様分布],
    //   戻り値: [情報集合キーから行動確率への対応表]
    // }
    StrategyMap average_strategy_map() const;

    // {
    //   責務: [regret_rows: 後悔和の表をキー順に返す],
    //   戻り値: [後悔和の行一覧]
    // }
    std::vector<TableRow> regret_rows() const;

    // {
    //   責務: [regret_artifact: 後悔和を単独のartifactとして作る],
    //   戻り値: [kind が regret の TableArtifact]
    // }
    TableArtifact regret_artifact() const;

    // {
    //   責務: [average_strategy_artifact: 平均戦略を単独のartifactとして作る],
    //   戻り値: [kind が average_strategy の TableArtifact]
    // }
    TableArtifact average_strategy_artifact() const;

    // {
    //   責務: [game_value_p0: 平均戦略同士の対局でのPlayer 0の期待値を返す。Kuhn poker の理論値は -1/18],
    //   戻り値: [Player 0 の期待効用]
    // }
    double game_value_p0() const;

    // {
    //   責務: [exploitability: 平均戦略の搾取可能性（最良応答との差の平均）を返す。ナッシュ均衡では0],
    //   戻り値: [0以上の搾取可能性]
    //   補足: [全純粋戦略を列挙して最良応答を求めるため、Kuhn poker の規模に限る]
    // }
    double exploitability() const;

  private:
    // {
    //   責務: [Stats: 情報集合1つ分の後悔和と戦略和を保持する],
    //   フィールド: [regret: 行動ごとの後悔和] [strategy_sum: 行動ごとの戦略和]
    // }
    struct Stats {
        std::vector<double> regret;
        std::vector<double> strategy_sum;
    };

    CfrVariant variant_;
    DiscountParams params_;
    std::size_t iterations_ = 0;
    std::map<std::string, Stats> stats_;
};

// {
//   責務: [CounterfactualRecord: 未選択候補を含む反実仮想評価1件を、共通データセットの項目で保持する],
//   フィールド: [
//     game: ゲーム名,
//     state_ref: 情報集合キー,
//     legal_candidates: 合法な候補行動,
//     actual_action: 実際に選んだ手（観測がなければ nullopt）,
//     candidate_action: この記録の候補行動,
//     actual_value: 現方策の値（観測ではなく推定。推定がなければ nullopt）,
//     counterfactual_value: 候補行動の反実仮想値,
//     instantaneous_regret: 候補の瞬間的な後悔,
//     cumulative_regret: 累積後悔和,
//     reach_probability: 情報集合の到達確率（不完全情報のみ。完全情報では nullopt）,
//     source_engine: 評価元,
//     source_confidence: 評価元の信頼度（0以上1以下）,
//     search_depth: 探索深さ（探索なしは nullopt）,
//     search_nodes: 探索ノード数（同上）,
//     search_time_ms: 探索時間（同上）,
//     relabel_provenance: 再評価の来歴,
//     model_version: 学習物の版
//   ]
//   補足: [完全情報ゲームでは reach_probability などを捏造せず nullopt にする]
// }
struct CounterfactualRecord {
    std::string game;
    std::string state_ref;
    std::vector<std::string> legal_candidates;
    std::optional<std::string> actual_action;
    std::string candidate_action;
    std::optional<double> actual_value;
    std::optional<double> counterfactual_value;
    double instantaneous_regret = 0.0;
    double cumulative_regret = 0.0;
    std::optional<double> reach_probability;
    std::string source_engine;
    double source_confidence = 0.0;
    std::optional<std::uint64_t> search_depth;
    std::optional<std::uint64_t> search_nodes;
    std::optional<double> search_time_ms;
    std::string relabel_provenance;
    std::string model_version;
};

// {
//   責務: [validate_record: 反実仮想記録の項目を検査する],
//   引数: [record: 検査する記録]
//   戻り値: [問題がなければ空文字列。問題があれば理由]
//   補足: [信頼度は [0,1]、候補は合法手、値は有限であることを検査する]
// }
std::string validate_record(const CounterfactualRecord& record);

// {
//   責務: [build_counterfactual_records: 厳密な木の走査で、各情報集合の全合法候補について反実仮想記録を作る],
//   引数: [solver: 反復済みのソルバー]
//   戻り値: [候補ごとの記録。actual_action は観測がないため nullopt]
//   補足: [未選択候補も同じ式で評価する。source_engine は exact_enumeration、信頼度は 1]
// }
std::vector<CounterfactualRecord> build_counterfactual_records(const KuhnCfrSolver& solver);

} // namespace kadoka::namida_golem
