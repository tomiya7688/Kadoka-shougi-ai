#pragma once

// {
//   責務: [長老ピヨル（#440）の局面接続。将棋の特徴抽出、初期規則集、線形baseline、1-ply/αβのEngine、リーグ登録を提供する],
//   依存: [kadoka_shogi_core, kadoka_shogi_alpha_beta, kadoka_shogi_fuzzy_logic, kadoka_shogi_best_manifest]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/fuzzy/feature_spec.hpp"
#include "kadoka/fuzzy/fuzzy_logic.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::fuzzy::piyoru {

// {
//   責務: [FeatureIndex: 特徴と入力変数の並びの番号を表す。規則の input_index と一致する],
//   値: [玉周辺の被攻撃升数・逃走可能升数（自分と相手）、駒得、持駒差、活動性差、攻撃到達差、守備連結差、手番、局面進行度、番兵kFeatureCount]
// }
enum FeatureIndex : std::size_t {
    kOwnKingDanger,
    kEnemyKingDanger,
    kOwnKingEscapes,
    kEnemyKingEscapes,
    kMaterialBalance,
    kHandBalance,
    kActivityBalance,
    kAttackReachBalance,
    kDefenseLinkBalance,
    kToMove,
    kPhase,
    kFeatureCount,
};

// 評価値の尺度。推論値 0..1 を (値-0.5)*kScoreScale の整数評価にする（暫定値、#440）。
inline constexpr double kScoreScale = 2000.0;

// {
//   責務: [feature_specs: 全特徴の仕様（単位・範囲・版）を FeatureIndex の順で返す],
//   引数: [なし],
//   戻り値: [kFeatureCount 件の FeatureSpec]
// }
[[nodiscard]] const std::vector<FeatureSpec>& feature_specs();

// {
//   責務: [extract_features: 局面から指定側の視点の生の観測値を取り出す],
//   処理: [1: 盤面を走査して利き・駒数を数える] [2: 差の特徴は side から相手を引く],
//   引数: [position: 局面] [side: 視点の側],
//   戻り値: [FeatureIndex 順の観測値。玉が無い側の玉の特徴は欠損（nullopt）で、0とは区別する]
// }
[[nodiscard]] std::vector<std::optional<double>> extract_features(const shogi::Position& position, shogi::Color side);

// {
//   責務: [normalized_features: 生の観測値を仕様の範囲で 0..1 に正規化する],
//   引数: [raw: extract_features の戻り値],
//   戻り値: [同じ順の正規化値。欠損は nullopt のまま]
// }
[[nodiscard]] std::vector<std::optional<double>> normalized_features(const std::vector<std::optional<double>>& raw);

// {
//   責務: [KnowledgeRule: 規則と出自・版・支持数・検証状態・保護指定を持つ（RuleSpec）],
//   フィールド: [rule: 推論に使う規則] [source: 出自] [version: 規則の版] [support: 監査で数えた発火局面数] [validation: 検証状態] [protected_rule: 低頻度でも削除しない戦術規則]
// }
struct KnowledgeRule {
    Rule rule;
    std::string source;
    int version = 1;
    std::size_t support = 0;
    std::string validation = "unvalidated";
    bool protected_rule = false;
};

// {
//   責務: [RuleSet: 対局中に固定する評価規則の版と、入力・出力の概念集合を保持する],
//   フィールド: [version: 規則集の版] [inputs: FeatureIndex順の入力変数] [output: 局面評価の概念] [rules: 評価規則]
// }
struct RuleSet {
    std::string version;
    std::vector<Variable> inputs;
    Variable output;
    std::vector<KnowledgeRule> rules;
};

// {
//   責務: [initial_rule_set: 人間が設計した初期規則集（v1）を作る],
//   引数: [なし],
//   戻り値: [入力 low/mid/high と出力5概念を持つ規則集]
// }
[[nodiscard]] RuleSet initial_rule_set();

// {
//   責務: [plain_rules: RuleSet から推論器へ渡す規則の列を取り出す],
//   引数: [set: 規則集],
//   戻り値: [規則の列（順序は同じ）]
// }
[[nodiscard]] std::vector<Rule> plain_rules(const RuleSet& set);

// {
//   責務: [InferenceKind: 推論方式を選ぶ],
//   値: [mamdani: 基準] [sugeno: 高速版]
// }
enum class InferenceKind { mamdani, sugeno };

// {
//   責務: [infer_evaluation: 正規化済み特徴から局面評価の推論結果（0..1と発火trace）を求める],
//   引数: [set: 規則集] [values: 正規化済み特徴] [kind: 推論方式],
//   戻り値: [推論結果。fallback時は値0.5と理由]
// }
[[nodiscard]] InferenceResult infer_evaluation(const RuleSet& set, const std::vector<std::optional<double>>& values,
                                               InferenceKind kind);

// {
//   責務: [Priorities: 評価とは独立した概念である攻撃優先度と防御優先度の推論結果を持つ],
//   フィールド: [attack: 攻撃優先度] [defense: 防御優先度]
// }
struct Priorities {
    InferenceResult attack;
    InferenceResult defense;
};

// {
//   責務: [infer_priorities: 玉の危険から攻撃・防御の優先度を推論する],
//   引数: [set: 規則集（入力の概念を使う）] [values: 正規化済み特徴],
//   戻り値: [攻撃と防御の推論結果。fallback時は0.5]
// }
[[nodiscard]] Priorities infer_priorities(const RuleSet& set, const std::vector<std::optional<double>>& values);

// {
//   責務: [linear_score: 同じ特徴を使う線形評価（baselineと、ファジィがfallbackした時の基準評価）を求める],
//   引数: [values: 正規化済み特徴],
//   戻り値: [整数評価。欠損の特徴は寄与0]
// }
[[nodiscard]] int linear_score(const std::vector<std::optional<double>>& values);

// {
//   責務: [EvaluatorKind: 評価の種類を選ぶ],
//   値: [fuzzy: 規則集の推論] [linear: 同特徴の線形baseline]
// }
enum class EvaluatorKind { fuzzy, linear };

// {
//   責務: [PiyoruEvaluator: 局面を手番側の視点で評価する。規則集は構築後に変えない],
//   フィールド: [set_: 固定した規則集] [kind_: 評価の種類] [inference_: 推論方式] [fallbacks_: 線形基準評価へ切り替えた回数]
// }
class PiyoruEvaluator final : public alpha_beta::Evaluator {
  public:
    // {
    //   責務: [PiyoruEvaluator: 規則集を複製して評価器を作る],
    //   引数: [set: 規則集] [kind: 評価の種類] [inference: 推論方式],
    //   エラー: [不正な規則は std::invalid_argument]
    // }
    PiyoruEvaluator(RuleSet set, EvaluatorKind kind, InferenceKind inference);

    // {
    //   責務: [evaluate: 手番側の視点の整数評価を返す],
    //   引数: [position: 局面],
    //   戻り値: [評価値。ファジィがfallbackした時は線形基準評価],
    //   副作用: [fallbacks_ を数える]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    // {
    //   責務: [fallbacks: 基準評価へ切り替えた累計回数を返す],
    //   戻り値: [回数]
    // }
    [[nodiscard]] std::size_t fallbacks() const noexcept;

    // {
    //   責務: [rule_set: 固定した規則集を参照する],
    //   戻り値: [規則集]
    // }
    [[nodiscard]] const RuleSet& rule_set() const noexcept;

  private:
    RuleSet set_;
    EvaluatorKind kind_;
    InferenceKind inference_;
    mutable std::size_t fallbacks_ = 0;
};

// {
//   責務: [PiyoruOptions: Engineの評価方式と探索の設定],
//   フィールド: [evaluator: 評価の種類] [inference: 推論方式] [depth: 1は1-ply、2以上は反復深化αβ] [node_limit: 要求が指定しない時のノード上限（暫定、#440）]
// }
struct PiyoruOptions {
    EvaluatorKind evaluator = EvaluatorKind::fuzzy;
    InferenceKind inference = InferenceKind::mamdani;
    int depth = 1;
    std::uint64_t node_limit = 100000;
};

// {
//   責務: [PiyoruEngine: 長老ピヨルの着手選択。1-plyで合法手を確保してから必要ならαβで読む],
//   フィールド: [options_: 設定] [evaluator_: 固定規則の評価器]
// }
class PiyoruEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [PiyoruEngine: 設定と規則集からEngineを作る],
    //   引数: [options: 設定] [set: 規則集],
    //   エラー: [depthが1未満、または不正な規則は std::invalid_argument]
    // }
    PiyoruEngine(PiyoruOptions options, RuleSet set);

    // {
    //   責務: [name: Engine名を返す],
    //   戻り値: [elder_piyoru]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 期限内に合法手を選ぶ。同点は生成順の先頭],
    //   処理: [1: 合法手が無ければ投了] [2: 1-plyで各結果局面を評価し、詰みは通常評価と分ける] [3: depthが2以上ならαβを行い、完了した深さがあれば採用する],
    //   引数: [position: 局面] [limits: 時間・ノード・深さの上限],
    //   戻り値: [着手と、根の静的な発火ログ（探索の末端の説明ではない）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    PiyoruOptions options_;
    PiyoruEvaluator evaluator_;
};

// {
//   責務: [make_piyoru_participant: リーグ登録用の競技個体を作る],
//   引数: [options: 設定] [rule_version: 規則集の版],
//   戻り値: [設定hashとIDを持つ個体（family=elder_piyoru）]
// }
[[nodiscard]] best::Participant make_piyoru_participant(const PiyoruOptions& options, const std::string& rule_version);

} // namespace kadoka::fuzzy::piyoru
