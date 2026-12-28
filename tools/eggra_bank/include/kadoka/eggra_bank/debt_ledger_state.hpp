#pragma once

// エッグラ銀行（Issue #389）の DebtLedger を EpisodeState（#378）にする。候補の試算は状態を変えず、採用された着手だけ発行する。
// 依存: kadoka_shogi_eggra_bank、debt_detector、kadoka_shogi_specialty（EpisodeState）。

#include "kadoka/eggra_bank/debt_detector.hpp"
#include "kadoka/eggra_bank/telemetry.hpp"
#include "kadoka/specialty/episode_state.hpp"

#include <optional>

namespace kadoka::eggra_bank {

/*
{
  "責務": { "MovePreview": "候補手の与信の試算結果を保持する" },
  "フィールド": {
    "requests": "検出した損失ごとの申込み",
    "decisions": "申込みごとの判定（同じ手の先の申込みを反映する）",
    "approved": "全件が承認されたか（損失が無ければ真）",
    "score": "銀行スコア"
  }
}
*/
struct MovePreview {
    std::vector<LoanRequest> requests;
    std::vector<LoanDecision> decisions;
    bool approved = true;
    double score = 0.0;
};

/*
{
  "責務": { "DebtLedgerState": "一局の帳簿を保持し、実際の遷移で発行・返済・状態の変化を反映する" },
  "処理": [
    "preview で帳簿の写しに対して与信を試算する",
    "select で採用した手の申込みを保留する",
    "on_transition で返済、保留の発行、状態の事象の記録を行う"
  ],
  "フィールド": {
    "owner_": "帳簿の持ち主の色",
    "policy_": "与信の方針",
    "config_": "検出の設定",
    "ledger_": "帳簿",
    "material_": "直近の自分の手番の駒の損得",
    "shelter_": "直近の自分の手番の囲いの点",
    "pending_": "採用済みで未発行の手と試算",
    "statuses_": "記録済みの債務の状態",
    "events_": "事象の記録"
  }
}
*/
class DebtLedgerState final : public specialty::EpisodeState {
  public:
    /*
    {
      "責務": { "DebtLedgerState": "持ち主と設定を受け取って空の帳簿を作る" },
      "引数": { "owner": "持ち主の色", "policy": "与信の方針", "config": "検出の設定" }
    }
    */
    explicit DebtLedgerState(shogi::Color owner, LoanPolicy policy = {}, DetectorConfig config = {});

    /*
    {
      "責務": { "on_game_start": "帳簿と事象を空にし、基準の損得と囲いを記録する" },
      "引数": { "start": "開始局面" },
      "副作用": { "state": "全状態を初期化する" }
    }
    */
    void on_game_start(const shogi::Position& start) override;

    /*
    {
      "責務": { "on_transition": "実際に指された手を帳簿へ反映する（RepaymentDetector）" },
      "処理": [
        "自分の王手は手損の返済にする",
        "自分の手番に戻った時、駒得と囲いの回復を同じ種類の債務の返済にする",
        "保留した手が指されたら承認済みの債務を発行する",
        "完済・期限超過・債務不履行の変化を記録する"
      ],
      "引数": { "before": "指す前の局面", "move": "指し手", "after": "指した後の局面" },
      "副作用": { "state": "帳簿・基準値・事象を更新し、保留を消す" }
    }
    */
    void on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) override;

    /*
    {
      "責務": { "preview": "候補手の損失・返済計画・与信・銀行スコアを帳簿を変えずに求める（candidate preview）" },
      "引数": {
        "before": "持ち主の手番の局面",
        "move": "候補手",
        "continuations": "候補手の後の読み筋",
        "base_value": "探索の基準評価"
      },
      "戻り値": { "preview": "試算結果" },
      "エラー": { "invalid_argument": "持ち主の手番でない、または不正な手" }
    }
    */
    [[nodiscard]] MovePreview preview(const shogi::Position& before, const shogi::Move& move,
                                      const std::vector<std::vector<shogi::Move>>& continuations,
                                      double base_value) const;

    /*
    {
      "責務": { "select": "採用した手の試算を保留する（実際に指されるまで帳簿は変えない）" },
      "引数": { "move": "採用した手", "preview": "その手の試算" },
      "副作用": { "pending_": "保留を置き換える" }
    }
    */
    void select(const shogi::Move& move, MovePreview preview);

    /*
    {
      "責務": { "ledger": "帳簿を読み取り専用で返す" },
      "戻り値": { "ledger": "帳簿" }
    }
    */
    [[nodiscard]] const DebtLedger& ledger() const noexcept {
        return ledger_;
    }

    /*
    {
      "責務": { "events": "対局開始からの事象を返す（telemetry の保存元）" },
      "戻り値": { "events": "発生順の事象" }
    }
    */
    [[nodiscard]] const std::vector<BankEvent>& events() const noexcept {
        return events_;
    }

  private:
    /*
    {
      "責務": { "record": "債務の現在の値から事象を1件追加する" },
      "引数": { "kind": "事象の種類", "id": "債務の識別子", "amount": "事象の額", "ply": "手数" },
      "副作用": { "events_": "1件追加する" }
    }
    */
    void record(BankEventKind kind, DebtId id, double amount, int ply);

    /*
    {
      "責務": { "pay": "同じ種類の債務へ返済し、配分を事象にする" },
      "引数": { "type": "債務の種類", "amount": "返済額", "ply": "手数" },
      "副作用": { "ledger_": "返済する", "events_": "PAYMENT を追加する" }
    }
    */
    void pay(DebtType type, double amount, int ply);

    shogi::Color owner_;
    LoanPolicy policy_;
    DetectorConfig config_;
    DebtLedger ledger_{};
    double material_ = 0.0;
    int shelter_ = 0;
    std::optional<std::pair<shogi::Move, MovePreview>> pending_{};
    std::vector<DebtStatus> statuses_{};
    std::vector<BankEvent> events_{};
};

} // namespace kadoka::eggra_bank
