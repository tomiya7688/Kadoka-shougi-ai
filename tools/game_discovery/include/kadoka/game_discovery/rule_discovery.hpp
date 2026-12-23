#pragma once

/*
{
  "責務": {
    "rule_discovery": "Game Discovery 群の共通契約（Rule Knowledge Level、Rule Belief の証拠と確率、Active Rule Discovery の価値、探索の混合スコア、Rule Discovery Cost、失敗分類）を、外部の Game Adapter に依存しない純粋な値と関数として提供する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "盤面・合法手・環境の取得は含まない。観測の結果（合法か、予測と一致したか）は呼び出し側が渡す",
    "数値の既定値は仮の値であり、各定数に Issue 番号 #328 を付けて管理する",
    "設計の正本は doc/ai/game_discovery/GAME_DISCOVERY_V1.md"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::game_discovery {

// 未知にする情報の段階（R0 は合法手を与え、R5 は広いゲーム構造まで未知にする）
enum class RuleKnowledgeLevel : std::size_t {
    R0 = 0,
    R1 = 1,
    R2 = 2,
    R3 = 3,
    R4 = 4,
    R5 = 5,
};

// 未知にしうるルールの側面。RuleKnowledgeLevel の R1〜R5 に順に対応する
enum class RuleAspect : std::size_t {
    Legality = 0,       // R1: 行動の合法性
    Transition = 1,     // R2: 行動による状態遷移
    TerminalReward = 2, // R3: 終局条件と報酬
    PieceRole = 3,      // R4: 駒・対象の役割
    GameStructure = 4,  // R5: ゲーム全体の構造
};

// 不確実性の区分。確定と未知を混同しないために使う
enum class BeliefStatus : std::size_t {
    Unknown = 0,   // 証拠が無い
    Uncertain = 1, // 証拠はあるが確定の条件を満たさない
    Contested = 2, // 反例があり、予測が割れている（#328）
    Confirmed = 3, // 十分な証拠があり、確率が極端
};

// 学習と対局の目的。探索の情報利得の重み beta を決める
enum class ExplorationMode : std::size_t {
    Training = 0,   // 学習中。情報を優先する
    Tournament = 1, // 対局。既知の規則を優先する
};

// 失敗の分類。Game Discovery の評価で報告する失敗の種類
enum class FailureKind : std::size_t {
    RuleHallucination = 0,
    IllegalConfidence = 1,
    RuleUnderexploration = 2,
    RuleOverexploration = 3,
    StrategyBeforeRules = 4,
    RulesWithoutStrategy = 5,
    CatastrophicRulePersistence = 6,
    SpuriousRule = 7,
    RewardMisidentification = 8,
    TerminalRuleFailure = 9,
    ActionSpaceCollapse = 10,
    ComputeDrownedByDiscovery = 11,
    TransferNegative = 12,
    VariantAdaptationFailure = 13,
};

/*
{
  "責務": "RuleKnowledgeLevel を表示用の名前（R0〜R5）にする",
  "引数": {"level": "段階"},
  "戻り値": "名前"
}
*/
std::string_view to_string(RuleKnowledgeLevel level);

/*
{
  "責務": "名前（R0〜R5）から段階を読む",
  "引数": {"text": "名前"},
  "戻り値": "段階。不正な名前なら空"
}
*/
std::optional<RuleKnowledgeLevel> parse_level(std::string_view text);

/*
{
  "責務": "指定の段階で、その側面が未知（隠す対象）かを判定する。段階 Rn は R1〜Rn の側面を隠す",
  "引数": {"level": "段階", "aspect": "側面"},
  "戻り値": "未知なら true"
}
*/
bool is_hidden(RuleKnowledgeLevel level, RuleAspect aspect);

/*
{
  "責務": "FailureKind を失敗分類の名前にする",
  "引数": {"kind": "失敗の種類"},
  "戻り値": "名前（SCREAMING_SNAKE_CASE）"
}
*/
std::string_view to_string(FailureKind kind);

/*
{
  "責務": "ExplorationMode を表示用の名前にする",
  "引数": {"mode": "モード"},
  "戻り値": "名前"
}
*/
std::string_view to_string(ExplorationMode mode);

/*
{
  "責務": "モードごとの情報利得の既定の重みを返す",
  "引数": {"mode": "モード"},
  "戻り値": "beta。Training は 1.0、Tournament は 0.0（仮の値。#328）"
}
*/
double default_beta(ExplorationMode mode);

/*
{
  "責務": "1つの行動または規則規則候補に対する Rule Belief。証拠の数と反例の数から確率と確信度を出す",
  "フィールド": {
    "legal_evidence": "環境が合法と答えた回数",
    "illegal_evidence": "環境が違法と答えた回数",
    "contradictions": "規則候補の予測と環境の答えが食い違った回数（反例）"
  },
  "補足": [
    "事前分布の両パラメータ kPriorLegal と kPriorIllegal は 1.0（仮の値。#328）",
    "確信度が 0.5 になる証拠の数 kConfidenceHalfEvidence は 10.0（仮の値。#328）",
    "確定に必要な証拠の数 kMinEvidenceForConfirmed は 20（仮の値。#328）",
    "確定とみなす確率の上限 kConfirmedHigh は 0.95、下限 kConfirmedLow は 0.05（仮の値。#328）"
  ]
}
*/
struct RuleBelief {
    // 事前分布の両パラメータ（仮の値。#328）
    static constexpr double kPriorLegal = 1.0;
    static constexpr double kPriorIllegal = 1.0;
    // 確信度が 0.5 になる証拠の数（仮の値。#328）
    static constexpr double kConfidenceHalfEvidence = 10.0;
    // 確定に必要な最小の証拠の数（仮の値。#328）
    static constexpr std::uint64_t kMinEvidenceForConfirmed = 20;
    // 確定とみなす確率の上限と下限（仮の値。#328）
    static constexpr double kConfirmedHigh = 0.95;
    static constexpr double kConfirmedLow = 0.05;

    // 環境が合法と答えた回数
    std::uint64_t legal_evidence = 0;
    // 環境が違法と答えた回数
    std::uint64_t illegal_evidence = 0;
    // 規則候補の予測と環境の答えが食い違った回数（反例）
    std::uint64_t contradictions = 0;

    /*
    {
      "責務": "環境の答えと予測を1件記録する。食い違えば反例として数える",
      "処理": ["環境の答えで証拠を増やす", "予測と食い違えば contradictions を増やす"],
      "引数": {"environment_legal": "環境が合法と答えたか", "predicted_legal": "規則候補の予測が合法か"},
      "副作用": "証拠と反例の数を更新する"
    }
    */
    void observe(bool environment_legal, bool predicted_legal);

    /*
    {
      "責務": "記録した証拠の総数を返す",
      "戻り値": "合法と違法の証拠の和"
    }
    */
    std::uint64_t evidence_count() const;

    /*
    {
      "責務": "行動が合法である確率を Beta 事前分布つきで返す",
      "戻り値": "0 から 1 の確率"
    }
    */
    double probability_legal() const;

    /*
    {
      "責務": "証拠の量から確信度を返す。証拠が増えるほど 1 に近づく",
      "戻り値": "0 以上 1 未満の確信度"
    }
    */
    double confidence() const;

    /*
    {
      "責務": "証拠・反例・確率から不確実性の区分を返す",
      "戻り値": "BeliefStatus"
    }
    */
    BeliefStatus status() const;
};

/*
{
  "責務": "Active Rule Discovery の問い合わせ価値の入力（期待される戦略価値、相互作用とコスト）",
  "フィールド": {
    "expected_strategic_gain": "未知の規則が分かったときの勝率の改善の期待値（相対値）",
    "interaction_cost": "環境との相互作用の費用（0 より大きいこと）",
    "compute_cost": "計算資源の費用（0 より大きいこと）"
  }
}
*/
struct RuleQuery {
    double expected_strategic_gain = 0.0;
    double interaction_cost = 1.0;
    double compute_cost = 1.0;
};

/*
{
  "責務": "規則の不確実性を解消する価値を、戦略価値を相互作用とコストの和で割って返す",
  "処理": [
    "相互作用の費用かコストの費用のどちらかが 0 以下なら例外を投げる",
    "戦略価値を両費用の和で割る"
  ],
  "引数": {"query": "問い合わせの入力"},
  "戻り値": "RuleQueryValue",
  "エラー": "std::invalid_argument: いずれかの費用が 0 以下の時"
}
*/
double rule_query_value(const RuleQuery& query);

/*
{
  "責務": "行動の混合スコアを返す。WinValue + beta * InformationGain - IllegalRisk - CatastrophicRisk",
  "引数": {
    "win_value": "勝率への寄与",
    "information_gain": "情報利得",
    "illegal_risk": "違法の危険",
    "catastrophic_risk": "壊滅的な危険",
    "beta": "情報利得の重み"
  },
  "戻り値": "混合スコア"
}
*/
double exploration_score(double win_value, double information_gain, double illegal_risk, double catastrophic_risk,
                         double beta);

/*
{
  "責務": "1つの学習または対局の Rule Discovery Cost の記録（環境との相互作用と計算量）",
  "フィールド": {
    "environment_interactions": "環境に試した行動の回数",
    "illegal_attempts": "違法と判定された試行の回数",
    "compute_units": "計算量の累計（単位は呼び出し側が決める。#328）",
    "interactions_to_first_legal_competence": "初めて合法手の判定が安定した時点の相互作用の回数（未到達なら空）"
  }
}
*/
struct RuleDiscoveryCost {
    std::uint64_t environment_interactions = 0;
    std::uint64_t illegal_attempts = 0;
    double compute_units = 0.0;
    std::optional<std::uint64_t> interactions_to_first_legal_competence;

    /*
    {
      "責務": "1回の環境との相互作用を記録する。初めて安定した時点を記録する",
      "処理": ["相互作用の回数と違法の回数を増やす", "安定判定の時点が未記録なら記録する"],
      "引数": {"legal": "環境が合法と答えたか", "competent": "合法手の判定がこの時点で安定したか"},
      "副作用": "回数を更新する"
    }
    */
    void record_interaction(bool legal, bool competent);

    /*
    {
      "責務": "相互作用のうち違法だった割合を返す",
      "戻り値": "0 から 1 の割合。相互作用が無ければ 0"
    }
    */
    double illegal_rate() const;
};

} // namespace kadoka::game_discovery
