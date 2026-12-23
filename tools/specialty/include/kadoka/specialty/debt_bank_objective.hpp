#pragma once

// {
//   責務: [エッグラ銀行の評価 DebtBankObjective を提供する（候補手の借入の採算と承認を、既存の未返済残高の減点と合わせてスコアにする）],
//   依存: [kadoka_shogi_specialty（SpecialtyObjective・DebtLedgerState）]
// }

#include "kadoka/specialty/debt_ledger.hpp"
#include "kadoka/specialty/objective.hpp"

#include <functional>
#include <optional>

namespace kadoka::specialty {

/*
{
  "責務": "DebtProposalProvider: 候補手から借金の提案（損失・返済計画）を求める関数。探索の証拠（PV）から呼び出し側が与える",
  "引数": {
    "candidate": "候補の文脈"
  },
  "戻り値": {
    "proposal": "借金の提案。借金を生まない候補は nullopt"
  },
  "副作用": [
    "呼び出し側の定義に従う（評価は状態を変えないこと）"
  ],
  "エラー": [
    "呼び出し側の定義に従う"
  ]
}
*/
using DebtProposalProvider = std::function<std::optional<DebtProposal>(const CandidateContext& candidate)>;

/*
{
  "責務": "DebtBankObjective: 候補手の借入による採算（承認された借金の LoanValue の合計）から既存の未返済残高の減点を引いて評価する",
  "処理": [
    "1: episode を DebtLedgerState として読む（別種なら情報なしの結果を返す）",
    "2: 既存の未返済残高に減点係数をかけた値を求める",
    "3: 提案があれば preview で承認と採算を判定する",
    "4: (承認採算 − 既存減点) を score_scale で割り [-1,1] に収める",
    "5: 信頼度は承認された借金の平均の信用度を [0,1] にした値"
  ],
  "フィールド": {
    "provider": "候補から借金の提案を求める関数（空なら提案なし）"
  },
  "副作用": [
    "なし（episode を変更しない）"
  ],
  "エラー": [
    "結果が範囲外なら invalid_argument"
  ]
}
*/
class DebtBankObjective final : public SpecialtyObjective {
  public:
    /*
    {
      "責務": "DebtBankObjective: 提案の供給元を受け取って評価器を作る",
      "引数": {
        "provider": "借金の提案を求める関数（空なら全候補が提案なし）"
      },
      "戻り値": [
        "なし"
      ],
      "副作用": [
        "なし"
      ],
      "エラー": [
        "なし"
      ]
    }
    */
    explicit DebtBankObjective(DebtProposalProvider provider);

    /*
    {
      "責務": "evaluate: 候補1手を銀行の観点で評価する",
      "引数": {
        "candidate": "候補の文脈（before と move を使う）",
        "episode": "対局状態（DebtLedgerState として読む。変更しない）"
      },
      "戻り値": {
        "result": "score は承認採算と既存減点から求めた値、confidence は承認された借金の信用度の平均（0〜1に丸める）、metrics に existing_outstanding・principal・expected_repayment・interest・loan_value・approved・rejected を持つ"
      },
      "副作用": [
        "なし"
      ],
      "エラー": [
        "結果が範囲外なら invalid_argument"
      ]
    }
    */
    [[nodiscard]] ObjectiveResult evaluate(const CandidateContext& candidate,
                                           const EpisodeState& episode) const override;

  private:
    DebtProposalProvider provider_;
};

} // namespace kadoka::specialty
