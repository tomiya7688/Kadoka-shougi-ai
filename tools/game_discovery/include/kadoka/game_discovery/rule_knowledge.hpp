#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::game_discovery {

/* {
  "責務": {"RuleKnowledgeLevel": "環境がどこまでルールを隠すかの段階（R0からR5）を表す"},
  "処理": ["R0は何も隠さない", "R1からR5は番号以下の項目を含めて隠す範囲を広げる（累積）"],
  "補足": ["R0は合法手を渡す基準、R5はゲーム全体の構造まで未知の状態に対応する", "#328 段階の定義は設計書 GAME_DISCOVERY_V1 の表に従う"]
} */
enum class RuleKnowledgeLevel : std::uint8_t { R0, R1, R2, R3, R4, R5 };

/* {
  "責務": {"HiddenRuleItems": "レベルごとに環境が隠す規則項目の集合を表す"},
  "フィールド": {
    "legality": "行動の合法性（R1以上で隠す）",
    "transition": "行動による状態遷移（R2以上で隠す）",
    "terminal_reward": "終局判定と報酬の意味（R3以上で隠す）",
    "object_roles": "駒や対象物の役割（R4以上で隠す）",
    "game_structure": "ゲーム全体の構造（R5で隠す）"
  }
} */
struct HiddenRuleItems {
    bool legality = false;
    bool transition = false;
    bool terminal_reward = false;
    bool object_roles = false;
    bool game_structure = false;
};

/* {
  "責務": {"hidden_rule_items": "知識段階に応じて隠す規則項目を求める"},
  "処理": ["段階の番号を見る", "番号以下の項目を隠す設定にする"],
  "引数": {"level": "知識段階"},
  "戻り値": {"items": "隠す規則項目の集合"},
  "補足": ["純粋関数で、副作用はない"]
} */
[[nodiscard]] HiddenRuleItems hidden_rule_items(RuleKnowledgeLevel level) noexcept;

/* {
  "責務": {"to_string": "知識段階を表示名（R0からR5）へ変換する"},
  "処理": ["段階に対応する表示名を返す"],
  "引数": {"level": "知識段階"},
  "戻り値": {"name": "表示名。文字列の寿命は静的領域"}
} */
[[nodiscard]] std::string_view to_string(RuleKnowledgeLevel level) noexcept;

/* {
  "責務": {"parse_rule_knowledge_level": "表示名（R0からR5）から知識段階を読む"},
  "処理": ["完全一致で6段階のいずれかを探す", "見つからなければ例外を送出する"],
  "引数": {"text": "表示名"},
  "戻り値": {"level": "知識段階"},
  "エラー": {"std::invalid_argument": "R0からR5以外の文字列"}
} */
[[nodiscard]] RuleKnowledgeLevel parse_rule_knowledge_level(std::string_view text);

/* {
  "責務": {"EvaluationPhase": "オンライン発見・between-game整理・凍結評価の3段階を表す"},
  "補足": ["3つを混同しない。Frozenでは信念を更新しない"]
} */
enum class EvaluationPhase : std::uint8_t { OnlineDiscovery, BetweenGameConsolidation, Frozen };

/* {
  "責務": {"allows_belief_update": "評価段階でルール信念を更新してよいかを判定する"},
  "処理": ["Frozenだけ更新を禁止する", "それ以外は更新を許可する"],
  "引数": {"phase": "評価段階"},
  "戻り値": {"allowed": "更新してよければtrue"}
} */
[[nodiscard]] bool allows_belief_update(EvaluationPhase phase) noexcept;

/* {
  "責務": {"RuleBeliefConfig": "ルール信念の事前分布と確定判定の既定値を保持する"},
  "フィールド": {
    "prior_legal": "Beta事前分布の合法側の擬似件数（既定値1、#328）",
    "prior_illegal": "Beta事前分布の違法側の擬似件数（既定値1、#328）",
    "confirm_min_evidence": "確定判定に必要な観測件数の下限（既定値10、#328）",
    "confirm_tail": "確定とみなす事後確率の両端の幅（既定値0.05、#328）"
  },
  "補足": ["数値の根拠は設計書 GAME_DISCOVERY_V1 の既定値表に書く", "既存実装に同種の定数がないため、既定値として理由を設計書に書く（#328）"]
} */
struct RuleBeliefConfig {
    double prior_legal = 1.0;                // 一様事前分布（Laplace型）。#328
    double prior_illegal = 1.0;              // 一様事前分布（Laplace型）。#328
    std::uint64_t confirm_min_evidence = 10; // 観測件数の下限。#328
    double confirm_tail = 0.05;              // 両端5%。#328
};

/* {
  "責務": {"RuleStatus": "ルール信念の状態（未知・不確実・確定）を表す"},
  "補足": ["観測が0件なら未知、確定条件を満たさなければ不確実、満たせば確定"]
} */
enum class RuleStatus : std::uint8_t { Unknown, Uncertain, Confirmed };

/* {
  "責務": {"RuleObservation": "1回の行動に対する予測と実際の合法性の記録を保持する"},
  "フィールド": {
    "subject_id": "規則の対象の識別子",
    "state_key": "観測した局面の識別子",
    "predicted_legal": "予測した合法性",
    "actual_legal": "環境が返した合法性",
    "model_version": "予測に使ったモデルの版",
    "interaction_index": "環境との相互作用の通し番号"
  },
  "補足": ["失敗した行動も価値が高いため、捨てずに保存する対象とする"]
} */
struct RuleObservation {
    std::string subject_id;
    std::string state_key;
    bool predicted_legal = false;
    bool actual_legal = false;
    std::uint64_t model_version = 0;
    std::uint64_t interaction_index = 0;
};

/* {
  "責務": {"is_counterexample": "予測と実際の合法性が食い違う観測かを判定する"},
  "処理": ["予測と実際を比べる"],
  "引数": {"observation": "判定する観測"},
  "戻り値": {"contradicted": "食い違えばtrue"}
} */
[[nodiscard]] bool is_counterexample(const RuleObservation& observation) noexcept;

/* {
  "責務": {"RuleBelief": "1つの合法性規則を Beta 事後分布として保持する"},
  "フィールド": {
    "config": "事前分布と確定判定の設定",
    "legal_count": "合法と観測した件数",
    "illegal_count": "違法と観測した件数",
    "contradiction_count": "予測と食い違った件数"
  },
  "処理": ["観測を件数に加算する", "事後平均と件数から状態を求める"],
  "補足": ["単一の確定表ではなく、確率と件数の分布として扱う", "競合する複数の規則候補は未実装（依存: Rule Hypothesis の定義）"]
} */
class RuleBelief {
  public:
    /* {
      "責務": {"RuleBelief": "設定を受け取り、観測0件の信念を作る"},
      "処理": ["設定を保存する", "件数をすべて0にする"],
      "引数": {"config": "事前分布と確定判定の設定"},
      "戻り値": {},
      "エラー": {"std::invalid_argument": "事前分布が有限で正でない、または確定の幅が0より大きく0.5未満でない場合"}
    } */
    explicit RuleBelief(RuleBeliefConfig config = {});

    /* {
      "責務": {"observe": "1回の観測を信念へ加え、食い違いの有無を返す"},
      "処理": [
        "評価段階が更新を許すか確かめる",
        "実際の合法性を件数へ加える",
        "予測と食い違えば食い違い件数を増やす"
      ],
      "引数": {
        "actual_legal": "環境が返した合法性",
        "predicted_legal": "予測した合法性",
        "phase": "評価段階"
      },
      "戻り値": {"contradicted": "予測と食い違えばtrue"},
      "副作用": {"legal_count・illegal_count・contradiction_count": "観測に応じて加算される"},
      "エラー": {"std::logic_error": "Frozen段階で呼ばれた場合"}
    } */
    bool observe(bool actual_legal, bool predicted_legal, EvaluationPhase phase);

    /* {
      "責務": {"probability_legal": "合法である事後平均を返す"},
      "処理": ["擬似件数と観測件数から事後平均を計算する"],
      "引数": {},
      "戻り値": {"probability": "0から1の合法確率"}
    } */
    [[nodiscard]] double probability_legal() const noexcept;

    /* {
      "責務": {"status": "観測件数と事後確率から未知・不確実・確定を判定する"},
      "処理": [
        "観測が0件なら未知とする",
        "件数の下限を満たし、事後平均が両端の幅の外にあれば確定とする",
        "それ以外は不確実とする"
      ],
      "引数": {},
      "戻り値": {"status": "ルール信念の状態"}
    } */
    [[nodiscard]] RuleStatus status() const noexcept;

    /* {
      "責務": {"evidence_count": "合法・違法の観測件数の合計を返す"},
      "処理": ["合法と違法の件数を加算する"],
      "引数": {},
      "戻り値": {"count": "観測件数"}
    } */
    [[nodiscard]] std::uint64_t evidence_count() const noexcept;

    /* {
      "責務": {"contradiction_count": "予測と食い違った件数を返す"},
      "処理": ["保存している食い違い件数を返す"],
      "引数": {},
      "戻り値": {"count": "食い違い件数"}
    } */
    [[nodiscard]] std::uint64_t contradiction_count() const noexcept;

    /* {
      "責務": {"config": "保持する設定を読み取り専用で返す"},
      "処理": ["設定への参照を返す"],
      "引数": {},
      "戻り値": {"config": "事前分布と確定判定の設定"}
    } */
    [[nodiscard]] const RuleBeliefConfig& config() const noexcept;

  private:
    RuleBeliefConfig config_;
    std::uint64_t legal_count_ = 0;
    std::uint64_t illegal_count_ = 0;
    std::uint64_t contradiction_count_ = 0;
};

/* {
  "責務": {"CounterexampleStore": "予測と食い違った観測を、捨てずに蓄積する"},
  "フィールド": {"records": "受け取った全観測（食い違いの有無を問わない）"},
  "処理": ["観測を追加する", "食い違いだけを抜き出す"],
  "補足": ["近傍状態の生成は未実装（依存: ゲーム側の状態生成器）"]
} */
class CounterexampleStore {
  public:
    /* {
      "責務": {"add": "観測を1件保存する"},
      "処理": ["食い違いの有無に関係なく末尾へ追加する"],
      "引数": {"observation": "保存する観測"},
      "戻り値": {},
      "副作用": {"records": "1件増える"}
    } */
    void add(RuleObservation observation);

    /* {
      "責務": {"records": "保存したすべての観測を古い順に返す"},
      "処理": ["内部の配列への参照を返す"],
      "引数": {},
      "戻り値": {"records": "保存した観測の一覧"}
    } */
    [[nodiscard]] const std::vector<RuleObservation>& records() const noexcept;

    /* {
      "責務": {"counterexamples": "食い違った観測だけを古い順に返す"},
      "処理": ["保存済みの観測を順に調べ、食い違うものを集める"],
      "引数": {},
      "戻り値": {"items": "食い違った観測の一覧"}
    } */
    [[nodiscard]] std::vector<RuleObservation> counterexamples() const;

  private:
    std::vector<RuleObservation> records_;
};

} // namespace kadoka::game_discovery
