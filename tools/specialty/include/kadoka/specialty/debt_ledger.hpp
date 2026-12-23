#pragma once

// {
//   責務: [エッグラ銀行の帳簿を提供する（DebtEntry・RepaymentPlan・DebtLedgerState と、候補手の借入判定 LoanDecision）。現在の損失を借金として記録し、利息・期限・返済・債務不履行を管理する],
//   依存: [kadoka_shogi_specialty（EpisodeState）] [kadoka_shogi_core（Position）]
// }

#include "kadoka/position.hpp"
#include "kadoka/specialty/episode_state.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::specialty {

/*
{
  "責務": "DebtType: 借金の種類（駒損・手損・玉形悪化）。v0 は3種のみ",
  "補足": [
    "Material は歩単位の駒損、Tempo は手損、KingSafety は玉形悪化の損失を表す。単位は歩（Issue #389）"
  ]
}
*/
enum class DebtType : std::uint8_t { Material, Tempo, KingSafety };

/*
{
  "責務": "RepaymentSource: 返済源（将来の回収の種類）。v0 は3種のみ",
  "補足": [
    "MaterialRecovery は駒の取り返し、InitiativeConversion は主導権の回復、KingAttackGain は玉への攻めによる利得"
  ]
}
*/
enum class RepaymentSource : std::uint8_t { MaterialRecovery, InitiativeConversion, KingAttackGain };

/*
{
  "責務": "DebtStatus: 借金の状態。期限の判定は DebtLedgerState が行う",
  "補足": [
    "Open: 未返済で期限前。Delinquent: 期限超過で一部返済済み。Closed: 完済。Defaulted: 債務不履行（終端）"
  ]
}
*/
enum class DebtStatus : std::uint8_t { Open, Delinquent, Closed, Defaulted };

/*
{
  "責務": "LoanReject: 借入が承認されなかった理由。承認時は None",
  "補足": [
    "判定の優先順は OpenDebts・Exposure・Credit・DefaultRisk"
  ]
}
*/
enum class LoanReject : std::uint8_t { None, OpenDebts, Exposure, Credit, DefaultRisk };

/*
{
  "責務": "DebtBankConfig: 銀行の固定パラメータ（与信上限・利率・承認閾値・債務不履行の罰則）",
  "フィールド": {
    "max_total_exposure": "未返済元本と利息の合計の上限（歩）",
    "max_open_debts": "同時に未返済にできる借金の数",
    "min_credit": "承認する最小の信用度（CreditScore）",
    "max_default_risk": "承認する最大の債務不履行リスク [0,1]",
    "default_penalty": "債務不履行1リスクあたりの罰則（歩）",
    "existing_penalty_per_unit": "未返済残高1歩あたりの既存債務の減点（スコア換算前）",
    "score_scale": "採算（歩）を [-1,1] のスコアへ収める除数",
    "grace_plies": "期限超過後に債務不履行へ移るまでの猶予手数",
    "rate_material・rate_tempo・rate_king_safety": "種類ごとの1手あたりの単利"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし（値の妥当性は呼び出し側の責任）"
  ]
}
*/
struct DebtBankConfig {
    double max_total_exposure = 12.0;        // 仮の値 #389
    std::size_t max_open_debts = 8;          // #389 の v0 algorithm（max_open_debts <= 8）
    double min_credit = 1.0;                 // 仮の値 #389
    double max_default_risk = 0.3;           // 仮の値 #389
    double default_penalty = 2.0;            // 仮の値 #389
    double existing_penalty_per_unit = 0.05; // 仮の値 #389
    double score_scale = 4.0;                // 仮の値 #389
    std::uint32_t grace_plies = 4;           // 仮の値 #389
    double rate_material = 0.08;             // 仮の値 #389
    double rate_tempo = 0.12;                // 仮の値 #389
    double rate_king_safety = 0.25;          // 仮の値 #389

    /*
    {
      "責務": "interest_rate: 借金の種類ごとの1手あたりの単利を返す",
      "引数": {
        "type": "借金の種類"
      },
      "戻り値": {
        "rate": "単利（非負）"
      },
      "副作用": [
        "なし"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    [[nodiscard]] double interest_rate(DebtType type) const;
};

/*
{
  "責務": "RepaymentPlan: 借入時に指定する返済計画（返済源・見込み返済額・見込み期限・信頼度）",
  "フィールド": {
    "source": "返済源",
    "expected_repayment": "見込み返済額（歩・非負）",
    "expected_maturity_ply": "見込み期限（絶対手数）",
    "confidence": "返済の信頼度 [0,1]"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし（範囲の検査は detect_debts が行う）"
  ]
}
*/
struct RepaymentPlan {
    RepaymentSource source{RepaymentSource::MaterialRecovery};
    double expected_repayment{0.0};
    std::uint32_t expected_maturity_ply{0};
    double confidence{0.0};
};

/*
{
  "責務": "DebtEntry: 帳簿に記録された1件の借金（元本・利率・発生手数・期限・返済済み額・計画・状態）",
  "フィールド": {
    "id": "帳簿内の通し番号（1から）",
    "type": "借金の種類",
    "principal": "元本（歩・正）",
    "interest_rate": "1手あたりの単利",
    "issued_ply": "発生した手数",
    "maturity_ply": "期限の手数",
    "repaid": "返済済みの額（歩）",
    "repayment_confidence": "返済の信頼度",
    "default_risk": "債務不履行リスク [0,1]",
    "plan": "返済計画（期待返済額は按分済み）",
    "status": "状態"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct DebtEntry {
    std::uint32_t id{0};
    DebtType type{DebtType::Material};
    double principal{0.0};
    double interest_rate{0.0};
    std::uint32_t issued_ply{0};
    std::uint32_t maturity_ply{0};
    double repaid{0.0};
    double repayment_confidence{0.0};
    double default_risk{0.0};
    RepaymentPlan plan{};
    DebtStatus status{DebtStatus::Open};

    /*
    {
      "責務": "required_at: 指定の手数までに返すべき額（元本×(1+利率×経過手数)）を返す",
      "引数": {
        "ply": "判定する手数（issued_ply 未満なら発生時点として扱う）"
      },
      "戻り値": {
        "required": "必要返済額（歩・非負）"
      },
      "副作用": [
        "なし"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    [[nodiscard]] double required_at(std::uint32_t ply) const;

    /*
    {
      "責務": "outstanding_at: 指定の手数時点の未返済残高を返す",
      "引数": {
        "ply": "判定する手数"
      },
      "戻り値": {
        "outstanding": "required_at(ply) から repaid を引いた残高（0以上）"
      },
      "副作用": [
        "なし"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    [[nodiscard]] double outstanding_at(std::uint32_t ply) const;
};

/*
{
  "責務": "DebtProposal: 候補手が生む損失（駒損・手損・玉形悪化の費用）と返済計画。探索の証拠（PV）から呼び出し側が作る",
  "フィールド": {
    "material_cost・tempo_cost・king_safety_cost": "種類ごとの損失（歩・非負）",
    "plan": "返済計画（期待返済額は全種類で合計した値）",
    "default_risk": "債務不履行リスク [0,1]"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし（範囲の検査は detect_debts が行う）"
  ]
}
*/
struct DebtProposal {
    double material_cost{0.0};
    double tempo_cost{0.0};
    double king_safety_cost{0.0};
    RepaymentPlan plan{};
    double default_risk{0.0};
};

/*
{
  "責務": "LoanDecision: 1件の借入候補に対する採算と承認の判定結果",
  "フィールド": {
    "approved": "承認したか",
    "reject": "不承認の理由（承認時は None）",
    "credit_score": "信用度（返済見込み×信頼度÷必要返済額）",
    "interest": "満期までの利息（歩）",
    "required_at_maturity": "満期の必要返済額（歩）",
    "loan_value": "採算（期待返済額−元本−利息−罰則）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct LoanDecision {
    bool approved{false};
    LoanReject reject{LoanReject::None};
    double credit_score{0.0};
    double interest{0.0};
    double required_at_maturity{0.0};
    double loan_value{0.0};
};

/*
{
  "責務": "detect_debts: 候補手の損失を借金の候補（DebtEntry・未発行）に分け、期待返済額を元本の比で按分する（DebtDetector）",
  "処理": [
    "1: 損失が正の種類だけを借金にする",
    "2: 期待返済額を元本の比で按分し、二重計上しない",
    "3: 期限が発生手数より後かを確かめる"
  ],
  "引数": {
    "proposal": "候補手の損失と返済計画",
    "ply": "発生する手数（現在の手数）",
    "config": "銀行の設定"
  },
  "戻り値": {
    "requests": "種類順の借金の候補（id は 0。状態は Open）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "損失や信頼度が範囲外、または期限が ply 以下なら invalid_argument"
  ]
}
*/
std::vector<DebtEntry> detect_debts(const DebtProposal& proposal, std::uint32_t ply, const DebtBankConfig& config);

/*
{
  "責務": "DebtLedgerState: 対局中の借金の帳簿（EpisodeState）。採用された着手だけで更新し、候補の preview では変更しない",
  "フィールド": {
    "config": "銀行の設定",
    "ply": "採用された着手数",
    "entries": "発行順の借金（id 昇順・発生手数は非減少）",
    "next_id": "次に払い出す id"
  },
  "副作用": [
    "on_transition で ply・repaid・status を書き換える"
  ],
  "エラー": [
    "期限・残高の検査は各メソッドの記載に従う"
  ]
}
*/
class DebtLedgerState final : public EpisodeState {
  public:
    DebtBankConfig config{};
    std::uint32_t ply = 0;
    std::vector<DebtEntry> entries{};
    std::uint32_t next_id = 1;

    /*
    {
      "責務": "on_game_start: 対局の開始時に帳簿を空にする",
      "引数": {
        "start": "対局の開始局面（内容は使わない）"
      },
      "戻り値": [
        "なし"
      ],
      "副作用": [
        "ply・entries・next_id を初期化する"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    void on_game_start(const shogi::Position& start) override;

    /*
    {
      "責務": "on_transition: 採用された着手を帳簿へ反映する（取った駒の価値で同じ側の駒損の借金を返し、期限と債務不履行を判定する）",
      "処理": [
        "1: 移動先に駒があれば、相手の材料の減少を Material の返済額として Material 借金へ按分返済する",
        "2: ply を1つ進める",
        "3: 期限を判定し状態を更新する"
      ],
      "引数": {
        "before": "指す前の局面",
        "move": "採用された指し手",
        "after": "指した後の局面"
      },
      "戻り値": [
        "なし"
      ],
      "副作用": [
        "ply・entries（repaid・status）を書き換える"
      ],
      "エラー": [
        "移動先のマスが不正な場合は Position::at の例外に従う"
      ]
    }
    */
    void on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) override;

    /*
    {
      "責務": "total_outstanding: 未返済（Open と Delinquent）の残高の合計を返す（現在の手数時点）",
      "引数": [
        "なし"
      ],
      "戻り値": {
        "total": "残高の合計（歩・非負）"
      },
      "副作用": [
        "なし"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    [[nodiscard]] double total_outstanding() const;

    /*
    {
      "責務": "open_debt_count: 未返済（Open と Delinquent）の借金の数を返す",
      "引数": [
        "なし"
      ],
      "戻り値": {
        "count": "件数"
      },
      "副作用": [
        "なし"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    [[nodiscard]] std::size_t open_debt_count() const;

    /*
    {
      "責務": "preview_loans: 借金の候補の採算と承認を、帳簿を変えずに判定する（候補の評価用）",
      "処理": [
        "1: 候補を順に、先行する候補の元本を含めた露出と件数で判定する",
        "2: 帳簿は変更しない"
      ],
      "引数": {
        "requests": "借金の候補（detect_debts の結果）"
      },
      "戻り値": {
        "decisions": "候補と同じ順の判定結果"
      },
      "副作用": [
        "なし"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    [[nodiscard]] std::vector<LoanDecision> preview_loans(const std::vector<DebtEntry>& requests) const;

    /*
    {
      "責務": "issue_loans: 採用された着手の借金の候補のうち承認されたものを帳簿へ発行する（選ばれた手だけで呼ぶ）",
      "処理": [
        "1: preview_loans と同じ規則で判定する",
        "2: 承認された候補に id と現在の手数を付けて追加する"
      ],
      "引数": {
        "requests": "借金の候補（detect_debts の結果）"
      },
      "戻り値": {
        "ids": "発行した借金の id の列（承認順）"
      },
      "副作用": [
        "entries と next_id を書き換える"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    std::vector<std::uint32_t> issue_loans(const std::vector<DebtEntry>& requests);

    /*
    {
      "責務": "apply_repayment: 指定の種類の未返済借金へ返済額を按分する（発生の古い順に全額返し、残りを次へ回す）",
      "処理": [
        "1: entries を発行順に見る",
        "2: 未返済で残高が残るものへ、残りの返済額の範囲で加える",
        "3: 残高が0になったら Closed にする"
      ],
      "引数": {
        "type": "返済の対象となる種類",
        "amount": "返済額（歩・非負）"
      },
      "戻り値": {
        "applied": "実際に充当した額（歩）"
      },
      "副作用": [
        "entries の repaid と status を書き換える"
      ],
      "エラー": [
        "amount が負なら invalid_argument"
      ]
    }
    */
    double apply_repayment(DebtType type, double amount);

  private:
    /*
    {
      "責務": "update_status: 期限と残高から各借金の状態を更新する",
      "処理": [
        "1: 残高が0なら Closed",
        "2: 期限到来で Open は一部返済なら Delinquent・無返済なら Defaulted",
        "3: Delinquent は猶予後に Defaulted"
      ],
      "引数": [
        "なし"
      ],
      "戻り値": [
        "なし"
      ],
      "副作用": [
        "entries の status を書き換える"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    void update_status();
};

/*
{
  "責務": "evaluate_loan: 1件の借金の候補を、現在の露出と件数のもとで採算と承認を判定する（純粋関数）",
  "処理": [
    "1: 満期の必要返済額と利息を求める",
    "2: 信用度と採算を求める",
    "3: 件数・露出・信用度・債務不履行リスクの順に承認を判定する"
  ],
  "引数": {
    "request": "借金の候補",
    "config": "設定",
    "exposure": "現在の未返済の合計（歩）",
    "open_count": "現在の未返済件数",
    "ply": "発生手数（判定の基準）"
  },
  "戻り値": {
    "decision": "判定結果"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
LoanDecision evaluate_loan(const DebtEntry& request, const DebtBankConfig& config, double exposure,
                           std::size_t open_count);

} // namespace kadoka::specialty
