#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ai_package {

/* 既定の主張の上限。生成数を無制限にしないための K budget である。Issue #418 の v0 例（8〜32）の下端寄りの 16 を採る。 */
inline constexpr std::size_t kDefaultActiveBudget = 16;

/* 新規主張の既定の事前信念。根拠が無い時の中立値 0.5 とする。Issue #418 */
inline constexpr double kDefaultPrior = 0.5;

/* 事前信念の重み。根拠の合計と同じ単位で数える。Issue #418 の「根拠が無いときは事前値に従う」を実現する値である。 */
inline constexpr double kPriorWeight = 1.0;

/* 同じ独立グループ内で k 件目（0始まり）の証拠に掛ける減衰率。同じ PV 由来の証拠を数えすぎないための値である。Issue #418 */
inline constexpr double kSameGroupDecay = 0.5;

/* 信念がこの値以上なら SUPPORTED とする（確定とはしない）。Issue #418 */
inline constexpr double kSupportedThreshold = 0.7;

/* 信念がこの値未満なら WEAKENED とする。Issue #418 */
inline constexpr double kWeakenedThreshold = 0.3;

/* 反証予算の配分割合（百分率）。順に生成、支持、反証、代替案、統合。合計は100。Issue #418 の例（15/20/35/10/20）による。 */
inline constexpr std::array<std::uint32_t, 5> kBudgetSplitPercent{15, 20, 35, 10, 20};

/*
{
  "責務": {
    "HypothesisType": "主張の種類（戦略・戦術・相手意図・因果・比較）を表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class HypothesisType : std::uint8_t {
    Strategic,
    Tactical,
    OpponentIntent,
    Causal,
    Comparative,
};

/*
{
  "責務": {
    "HypothesisStatus": "主張の状態を表す。確定は使わず、十分に支持されても SUPPORTED とする"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class HypothesisStatus : std::uint8_t {
    Proposed,
    Active,
    Supported,
    Weakened,
    Falsified,
    Revised,
    Dormant,
};

/*
{
  "責務": {
    "EvidenceDirection": "証拠が主張を支持するか、反証するかを表す"
  }
}
*/
enum class EvidenceDirection : std::uint8_t {
    Support,
    Refute,
};

/*
{
  "責務": {
    "HypothesisErrorCode": "主張台帳の入力検査と操作で起きる失敗の種別を表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class HypothesisErrorCode : std::uint8_t {
    EmptyClaim,
    EmptyScope,
    EmptySource,
    EmptyIndependenceGroup,
    MissingPrediction,
    EmptyPredictionText,
    NonFiniteValue,
    OutOfRange,
    UnknownHypothesis,
    InvalidState,
    InvalidFalsification,
    NoChangeInRevision,
    NonPositiveCost,
};

/*
{
  "責務": {
    "HypothesisError": "失敗コードと項目名つきの構造化された例外を伝える"
  },
  "フィールド": {
    "code": "失敗の種別",
    "field": "原因の項目名（特定できなければ空）"
  },
  "補足": [
    "std::invalid_argumentを継承する"
  ]
}
*/
class HypothesisError : public std::invalid_argument {
  public:
    /*
    {
      "責務": "失敗の種別・項目名・説明文から構造化された例外を作る",
      "引数": {
        "code": "失敗の種別",
        "field": "項目名",
        "message": "説明文"
      }
    }
    */
    HypothesisError(HypothesisErrorCode code, std::string field, const std::string& message);

    /*
    {
      "責務": "例外の失敗種別を返す",
      "戻り値": "失敗の種別",
      "副作用": "なし"
    }
    */
    [[nodiscard]] HypothesisErrorCode code() const noexcept {
        return code_;
    }

    /*
    {
      "責務": "例外の原因となった項目名を返す",
      "戻り値": "項目名（無い場合は空）",
      "副作用": "なし"
    }
    */
    [[nodiscard]] const std::string& field() const noexcept {
        return field_;
    }

  private:
    HypothesisErrorCode code_;
    std::string field_;
};

/*
{
  "責務": {
    "to_string": "主張の種類を安定した英字の文字列へ変換する"
  },
  "引数": {
    "type": "変換する種類"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(HypothesisType type) noexcept;

/*
{
  "責務": {
    "to_string": "主張の状態を安定した英字の文字列へ変換する"
  },
  "引数": {
    "status": "変換する状態"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(HypothesisStatus status) noexcept;

/*
{
  "責務": {
    "Prediction": "主張が真なら、ある検査でどの観測が出るはずかを表す（予測は必須）"
  },
  "フィールド": {
    "test": "検査の名前（空不可）",
    "expected_observation": "真なら現れるはずの観測（空不可）"
  }
}
*/
struct Prediction {
    std::string test{};
    std::string expected_observation{};
};

/*
{
  "責務": {
    "Evidence": "主張に対する1件の証拠を表す"
  },
  "フィールド": {
    "direction": "支持か反証か",
    "strength": "証拠の強さ（0以上1以下の有限値）",
    "source": "証拠の出どころ（空不可）",
    "independence_group": "独立性の単位。同じ出どころ由来の証拠は同じ群にする（空不可）"
  },
  "補足": [
    "同じ群の証拠は強い順に減衰して加算する（相関の補正）"
  ]
}
*/
struct Evidence {
    EvidenceDirection direction{EvidenceDirection::Support};
    double strength{0.0};
    std::string source{};
    std::string independence_group{};
};

/*
{
  "責務": {
    "Falsification": "反証に成功した記録。どの予測が外れ、どの深さで反例が出たかを残す"
  },
  "フィールド": {
    "failed_prediction": "外れた予測の添字（予測の範囲内）",
    "search_depth": "反例を見つけた探索の深さ（ply）",
    "counterexample": "反例の説明（空不可）",
    "explained_by": "代わりに説明する主張のid（無ければnullopt）"
  }
}
*/
struct Falsification {
    std::size_t failed_prediction{0};
    std::uint32_t search_depth{0};
    std::string counterexample{};
    std::optional<std::uint64_t> explained_by{};
};

/*
{
  "責務": {
    "NewHypothesis": "台帳へ新しい主張を登録するための入力を表す"
  },
  "フィールド": {
    "type": "主張の種類",
    "claim": "主張の文（空不可）",
    "scope": "主張が当てはまる範囲（空不可。他の局面へ無条件に転用しない）",
    "prior": "事前信念（0以上1以下）",
    "predictions": "予測（1件以上必須）",
    "created_at_ply": "生成時の手数"
  }
}
*/
struct NewHypothesis {
    HypothesisType type{HypothesisType::Strategic};
    std::string claim{};
    std::string scope{};
    double prior{kDefaultPrior};
    std::vector<Prediction> predictions{};
    std::uint32_t created_at_ply{0};
};

/*
{
  "責務": {
    "Hypothesis": "台帳に保存される主張の記録（証拠・反証・系譜を含む）"
  },
  "フィールド": {
    "id": "台帳内で一意な番号（1から連番）",
    "type": "主張の種類",
    "claim": "主張の文",
    "scope": "適用範囲",
    "prior": "事前信念",
    "predictions": "予測の一覧",
    "evidence": "証拠の一覧（追加順）",
    "status": "現在の状態",
    "parent_id": "改訂元の主張のid（無ければnullopt）",
    "revision_generation": "改訂の世代（初版は0）",
    "created_at_ply": "生成時の手数",
    "falsification": "反証の記録（反証されていなければnullopt）",
    "confidence": "証拠から算出した信念（厳密な事後確率ではない）"
  },
  "補足": [
    "反証された主張も削除せず保存する（棄却履歴）"
  ]
}
*/
struct Hypothesis {
    std::uint64_t id{0};
    HypothesisType type{HypothesisType::Strategic};
    std::string claim{};
    std::string scope{};
    double prior{kDefaultPrior};
    std::vector<Prediction> predictions{};
    std::vector<Evidence> evidence{};
    HypothesisStatus status{HypothesisStatus::Proposed};
    std::optional<std::uint64_t> parent_id{};
    std::uint32_t revision_generation{0};
    std::uint32_t created_at_ply{0};
    std::optional<Falsification> falsification{};
    double confidence{kDefaultPrior};
};

/*
{
  "責務": {
    "ProposeKind": "登録の結果の種別を表す"
  },
  "補足": [
    "Createdは新規、Duplicateは同じ種類・主張・範囲が既にある場合、RecalledFalsifiedは反証済みの同一主張の再提案を表す"
  ]
}
*/
enum class ProposeKind : std::uint8_t {
    Created,
    Duplicate,
    RecalledFalsified,
};

/*
{
  "責務": {
    "ProposeResult": "登録の結果として、種別と対象の主張のidを返す"
  },
  "フィールド": {
    "kind": "結果の種別",
    "id": "対象の主張のid"
  }
}
*/
struct ProposeResult {
    ProposeKind kind{ProposeKind::Created};
    std::uint64_t id{0};
};

/*
{
  "責務": {
    "BudgetSplit": "計算予算を5つの役割へ配分した結果を表す"
  },
  "フィールド": {
    "generation": "主張の生成",
    "support": "支持の検査",
    "falsification": "反証の検査",
    "alternatives": "代替案の生成",
    "synthesis": "最終判断の統合"
  },
  "補足": [
    "合計は必ず入力の総量と一致する"
  ]
}
*/
struct BudgetSplit {
    std::uint64_t generation{0};
    std::uint64_t support{0};
    std::uint64_t falsification{0};
    std::uint64_t alternatives{0};
    std::uint64_t synthesis{0};
};

/*
{
  "責務": {
    "split_budget": "総予算を配分比率で割り、端数を最大剰余法で配分する"
  },
  "処理": [
    "1: 各役割の比率に対する床値と剰余を求める",
    "2: 不足分を剰余の大きい順（同じなら役割の順）に1ずつ配る"
  ],
  "引数": {
    "total": "配分する総量（0以上）"
  },
  "戻り値": {
    "split": "役割ごとの配分（合計はtotalと一致）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
[[nodiscard]] BudgetSplit split_budget(std::uint64_t total);

/*
{
  "責務": {
    "falsification_value": "反証検査の価値を FalsificationValue = P * Impact * Confidence / Cost で求める"
  },
  "処理": [
    "1: 各値が有限で範囲内かを検査する",
    "2: コストが正かを検査する",
    "3: 式で価値を計算する"
  ],
  "引数": {
    "falsify_probability": "検査が反例を見つける確率（0以上1以下）",
    "decision_impact": "主張が意思決定に与える影響（0以上の有限値）",
    "confidence": "現在の信念（0以上1以下）",
    "test_cost": "検査の費用（正の有限値）"
  },
  "戻り値": {
    "value": "反証検査の価値"
  },
  "エラー": {
    "NonFiniteValue": "有限でない値",
    "OutOfRange": "確率・信念・影響が範囲外",
    "NonPositiveCost": "費用が0以下"
  }
}
*/
[[nodiscard]] double falsification_value(double falsify_probability, double decision_impact, double confidence,
                                         double test_cost);

/*
{
  "責務": {
    "HypothesisLedger": "主張の登録・証拠の追加・反証・改訂を行い、信念と状態を保つ台帳"
  },
  "フィールド": {
    "active_budget": "同時に ACTIVE として扱う主張の上限（K budget）",
    "hypotheses": "全ての主張（反証済みも含む、追加順）",
    "next_id": "次に払い出すid"
  },
  "処理": [
    "1: 入力を検査してから状態を変える（失敗時は台帳を変えない）",
    "2: 信念は証拠を群ごとに減衰させて集計し、事前信念と合わせて求める",
    "3: 予算を超える新規主張はDORMANTで保存する（捨てない）"
  ],
  "補足": [
    "反証済みの主張は削除せず、同じ主張の再提案を検出する"
  ]
}
*/
class HypothesisLedger {
  public:
    /*
    {
      "責務": "同時に有効な主張の上限を受け取って空の台帳を作る",
      "引数": {
        "active_budget": "有効な主張の上限（1以上）"
      },
      "エラー": {
        "OutOfRange": "上限が0"
      }
    }
    */
    explicit HypothesisLedger(std::size_t active_budget = kDefaultActiveBudget);

    /*
    {
      "責務": "新しい主張を登録する。同一の主張は既存の記録を返し、反証済みの同一主張は再提案として拒否する",
      "処理": [
        "1: 入力を検査する",
        "2: 反証済みの同一（種類・主張・範囲）があれば再提案として返す",
        "3: 同じ種類・主張・範囲の既存があればそのidを返す",
        "4: 有効な主張が上限未満ならPROPOSED、以上ならDORMANTで保存する"
      ],
      "引数": {
        "input": "登録する主張"
      },
      "戻り値": {
        "result": "登録の種別と対象のid"
      },
      "副作用": {
        "hypotheses": "新規の場合に1件追加する"
      },
      "エラー": {
        "EmptyClaim": "主張が空",
        "EmptyScope": "範囲が空",
        "MissingPrediction": "予測が0件",
        "EmptyPredictionText": "予測の検査名または期待観測が空",
        "NonFiniteValue": "事前信念が有限でない",
        "OutOfRange": "事前信念が0から1の範囲外"
      }
    }
    */
    ProposeResult propose(NewHypothesis input);

    /*
    {
      "責務": "主張に証拠を1件追加し、信念と状態を更新する",
      "処理": [
        "1: 証拠と対象を検査する（失敗時は変えない）",
        "2: 証拠を追加する",
        "3: 信念を再計算する",
        "4: 信念に応じて ACTIVE・SUPPORTED・WEAKENED を決める（反証・改訂・休眠は変えない）"
      ],
      "引数": {
        "id": "対象の主張のid",
        "evidence": "追加する証拠"
      },
      "副作用": {
        "hypotheses": "証拠・信念・状態を更新する"
      },
      "エラー": {
        "UnknownHypothesis": "idが存在しない",
        "InvalidState": "反証済み・改訂済みの主張",
        "NonFiniteValue": "強さが有限でない",
        "OutOfRange": "強さが0から1の範囲外",
        "EmptySource": "出どころが空",
        "EmptyIndependenceGroup": "独立グループが空"
      }
    }
    */
    void add_evidence(std::uint64_t id, const Evidence& evidence);

    /*
    {
      "責務": "主張を反証済みにし、反例の記録を残す（主張は削除しない）",
      "処理": [
        "1: 対象の状態と反証の記録を検査する",
        "2: 反証の記録と状態FALSIFIEDを保存する"
      ],
      "引数": {
        "id": "反証する主張のid",
        "record": "反証の記録"
      },
      "副作用": {
        "hypotheses": "状態と反証の記録を更新する"
      },
      "エラー": {
        "UnknownHypothesis": "idが存在しない",
        "InvalidState": "既に反証済み、または改訂済み",
        "InvalidFalsification": "外れた予測の添字が範囲外、または反例が空、または説明する主張が存在しない"
      }
    }
    */
    void falsify(std::uint64_t id, const Falsification& record);

    /*
    {
      "責務": "主張を改訂し、条件を狭めた新しい主張を世代つきで作る。元の主張はREVISEDにする",
      "処理": [
        "1: 元の状態を検査し、主張または範囲が変わっていることを確かめる",
        "2: 新しい主張を予測つきで登録する（系譜を親idで残す）",
        "3: 元の主張をREVISEDにする"
      ],
      "引数": {
        "id": "改訂元の主張のid",
        "claim": "改訂後の主張の文",
        "scope": "改訂後の範囲",
        "predictions": "改訂後の予測（1件以上）",
        "ply": "改訂が行われた手数"
      },
      "戻り値": {
        "id": "新しい主張のid"
      },
      "副作用": {
        "hypotheses": "新しい主張を追加し、元の主張の状態を変える"
      },
      "エラー": {
        "UnknownHypothesis": "idが存在しない",
        "InvalidState": "反証済みまたは改訂済み",
        "NoChangeInRevision": "主張と範囲が元と同じ",
        "EmptyClaim": "主張が空",
        "EmptyScope": "範囲が空",
        "MissingPrediction": "予測が0件",
        "EmptyPredictionText": "予測の検査名または期待観測が空"
      }
    }
    */
    std::uint64_t revise(std::uint64_t id, const std::string& claim, const std::string& scope,
                         const std::vector<Prediction>& predictions, std::uint32_t ply);

    /*
    {
      "責務": "idで主張を取り出す",
      "引数": {
        "id": "主張のid"
      },
      "戻り値": {
        "hypothesis": "主張の参照"
      },
      "エラー": {
        "UnknownHypothesis": "idが存在しない"
      }
    }
    */
    [[nodiscard]] const Hypothesis& get(std::uint64_t id) const;

    /*
    {
      "責務": "有効な主張（ACTIVE・SUPPORTED・WEAKENED・PROPOSED）のidを信念の高い順に返す",
      "処理": [
        "1: 対象の状態を満たす主張を集める",
        "2: 信念の降順、同じなら id の昇順で並べる"
      ],
      "戻り値": {
        "ids": "有効な主張のid（順位つき）"
      },
      "副作用": {
        "なし": "台帳を変えない"
      }
    }
    */
    [[nodiscard]] std::vector<std::uint64_t> ranked_active() const;

    /*
    {
      "責務": "最有力の有効な主張を返す。反証予算は先ずこの主張へ向ける",
      "戻り値": {
        "id": "最有力の主張のid（無ければnullopt）"
      },
      "副作用": {
        "なし": "台帳を変えない"
      }
    }
    */
    [[nodiscard]] std::optional<std::uint64_t> leading() const;

    /*
    {
      "責務": "同じ種類・主張・範囲の反証済みの主張があるかを調べる（再提案の防止）",
      "引数": {
        "type": "主張の種類",
        "claim": "主張の文",
        "scope": "範囲"
      },
      "戻り値": {
        "id": "反証済みの主張のid（無ければnullopt）"
      },
      "副作用": {
        "なし": "台帳を変えない"
      }
    }
    */
    [[nodiscard]] std::optional<std::uint64_t> find_falsified(HypothesisType type, const std::string& claim,
                                                              const std::string& scope) const;

    /*
    {
      "責務": "全ての主張の件数を返す（反証済みを含む）",
      "戻り値": {
        "count": "件数"
      },
      "副作用": {
        "なし": "台帳を変えない"
      }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept {
        return hypotheses_.size();
    }

  private:
    std::size_t active_budget_;
    std::vector<Hypothesis> hypotheses_{};
    std::uint64_t next_id_{1};

    /*
    {
      "責務": "idから台帳内の位置を探す",
      "引数": {
        "id": "主張のid"
      },
      "戻り値": {
        "index": "位置（無ければnullopt）"
      },
      "副作用": {
        "なし": "台帳を変えない"
      }
    }
    */
    [[nodiscard]] std::optional<std::size_t> index_of(std::uint64_t id) const;
};

} /* namespace kadoka::shogi::ai_package */
