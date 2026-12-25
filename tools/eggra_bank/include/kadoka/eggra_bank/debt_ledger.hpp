#pragma once

// エッグラ銀行（Issue #389）の帳簿 DebtLedger を提供する。債務の発行・返済の配分・状態の判定・集計を行う。
// 依存: kadoka_shogi_eggra_bank（debt_model）。標準ライブラリのみ。EpisodeState（#378）への接続は後続単位。

#include "kadoka/eggra_bank/debt_model.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <vector>

namespace kadoka::eggra_bank {

/*
{
  "責務": { "LedgerConfig": "帳簿の上限と猶予の設定を保持する" },
  "フィールド": {
    "max_open_debts": "同時に未返済でいられる債務の数の上限（既定値 8、#389）",
    "default_grace_plies": "満期を過ぎてから Default とみなすまでの猶予の手数（既定値 4、#389）",
    "debt_spiral_depth": "再融資が連鎖した長さがこの値以上で Debt spiral とみなす（既定値 3、#389 仮）"
  },
  "補足": [
    "max_open_debts の既定値は Issue #389 の search budget（max_open_debts <= 8）に合わせた（#389）",
    "default_grace_plies の既定値は Issue #389 の repayment_pv_count <= 4 の桁に合わせた（#389）",
    "debt_spiral_depth の既定値 3 は仮の値で、対局評価で較正する（#389）"
  ]
}
*/
struct LedgerConfig {
    int max_open_debts = 8;      // 既定値 8（#389）
    int default_grace_plies = 4; // 既定値 4（#389）
    int debt_spiral_depth = 3;   // 既定値 3（#389 仮）
};

/*
{
  "責務": { "DebtEntry": "帳簿に記録された1件の債務を保持する" },
  "フィールド": {
    "id": "債務の識別子",
    "type": "債務の種類",
    "principal": "元本（正規化された債務単位）",
    "interest_rate": "発行時に決めた利率",
    "issued_ply": "発行した手数",
    "repaid": "これまでに返済された累計額",
    "declared_default": "破綻が明示されたかどうか",
    "plan": "発行時の返済計画（満期は plan.expected_maturity）"
  },
  "補足": ["残高 outstanding は保持せず、元本・利率・返済累計から手数ごとに求める（二重計上と食い違いを防ぐ）"]
}
*/
struct DebtEntry {
    DebtId id = 0;
    DebtType type = DebtType::Material;
    double principal = 0.0;
    double interest_rate = 0.0;
    int issued_ply = 0;
    double repaid = 0.0;
    bool declared_default = false;
    RepaymentPlan plan{};
};

/*
{
  "責務": { "RepaymentAllocation": "1回の返済で1件の債務へ配分された額を表す" },
  "フィールド": {
    "id": "返済先の債務の識別子",
    "amount": "配分された額（0 より大きい）"
  }
}
*/
struct RepaymentAllocation {
    DebtId id = 0;
    double amount = 0.0;
};

/*
{
  "責務": { "LedgerSummary": "帳簿の状態を手数時点で集計した結果を保持する（telemetry と GUI 用）" },
  "フィールド": {
    "total_outstanding": "全債務の残高の合計",
    "open_count": "未返済（Open と Delinquent）の債務の数",
    "delinquent_count": "期限超過（Delinquent）の債務の数",
    "closed_count": "完済（Closed）の債務の数",
    "default_count": "債務不履行（Default）の債務の数",
    "average_interest": "未返済債務の利率の平均（未返済が無ければ 0）"
  }
}
*/
struct LedgerSummary {
    double total_outstanding = 0.0;
    std::size_t open_count = 0;
    std::size_t delinquent_count = 0;
    std::size_t closed_count = 0;
    std::size_t default_count = 0;
    double average_interest = 0.0;
};

/*
{
  "責務": { "DebtLedger": "一局中の債務の帳簿を保持し、発行・返済配分・状態判定・集計を行う（EpisodeState の役割の純粋部分）" },
  "フィールド": {
    "config_": "帳簿の上限と猶予",
    "entries_": "発行順に並んだ全債務",
    "next_id_": "次に発行する債務の識別子"
  },
  "処理": [
    "issue で債務を発行し、上限と引数を検査する",
    "repay で利率の高い順、同じ利率なら古い順、同じなら識別子の小さい順に返済を配分する",
    "status と outstanding で手数ごとの状態と残高を求める",
    "summarize で集計する"
  ],
  "副作用": { "entries_": "issue と repay と mark_default で書き換える", "next_id_": "issue で進める" },
  "エラー": { "invalid_argument": "引数や設定が範囲外、上限超過、未知の識別子" },
  "補足": ["候補の試算は DebtLedger を変更せず、commit_loan（loan_policy）だけが issue を呼ぶ"]
}
*/
class DebtLedger {
  public:
    /*
    {
      "責務": { "DebtLedger": "設定を受け取って空の帳簿を作る" },
      "引数": { "config": "上限と猶予の設定（上限は 1 以上、猶予は 0 以上）" },
      "戻り値": {},
      "副作用": {},
      "エラー": { "invalid_argument": "設定が範囲外" }
    }
    */
    explicit DebtLedger(LedgerConfig config = LedgerConfig{});

    /*
    {
      "責務": { "issue": "債務を1件発行して帳簿へ記録する（selected move の採用時だけ呼ぶ）" },
      "処理": [
        "元本・利率・発行手数・返済計画を検査する",
        "発行時点の未返済件数が上限未満かを確かめる",
        "次の識別子で債務を追加する"
      ],
      "引数": {
        "type": "債務の種類",
        "principal": "元本（正の有限値）",
        "issued_ply": "発行した手数（0 以上）",
        "plan": "返済計画"
      },
      "戻り値": { "id": "発行された債務の識別子" },
      "副作用": { "entries_": "債務を1件追加する", "next_id_": "1つ進める" },
      "エラー": { "invalid_argument": "引数が範囲外、または未返済件数が上限に達している" }
    }
    */
    DebtId issue(DebtType type, double principal, int issued_ply, const RepaymentPlan& plan);

    /*
    {
      "責務": { "repay": "返済額を決定的な順序で未返済の債務へ配分する" },
      "処理": [
        "返済額が 0 以上の有限値かを確かめる",
        "残高が正の債務を、利率の高い順、発行の古い順、識別子の小さい順に並べる",
        "順に残高を上限として返済額を配分し、返済累計を増やす"
      ],
      "引数": {
        "amount": "返済に充てる額（0 以上）",
        "ply": "返済した手数"
      },
      "戻り値": { "allocations": "配分先と配分額の一覧（配分順）" },
      "副作用": { "entries_": "各債務の返済累計を増やす" },
      "エラー": { "invalid_argument": "返済額が 0 以上の有限値でない" },
      "補足": ["同じ未来の利益を複数の債務へ二重計上しないため、配分は返済額の合計を超えない"]
    }
    */
    std::vector<RepaymentAllocation> repay(double amount, int ply);

    /*
    {
      "責務": { "repay_from": "指定した返済源で返済できる債務だけへ、決定的な順序で返済額を配分する（RepaymentDetector の配分）" },
      "処理": [
        "返済額が 0 以上の有限値かを確かめる",
        "残高が正で、返済源が債務の種類の返済に使える債務だけを repay と同じ順に並べる",
        "順に残高を上限として配分し、返済累計を増やす"
      ],
      "引数": {
        "source": "実際に起きた返済源",
        "amount": "返済に充てる額（0 以上）",
        "ply": "返済した手数"
      },
      "戻り値": { "allocations": "配分先と配分額の一覧（配分順）。対応する債務が無ければ空" },
      "副作用": { "entries_": "配分された各債務の返済累計を増やす" },
      "エラー": { "invalid_argument": "返済額が 0 以上の有限値でない、または未知の返済源" },
      "補足": ["対応表は is_repayment_source_for に従う（Issue #389）"]
    }
    */
    std::vector<RepaymentAllocation> repay_from(RepaymentSource source, double amount, int ply);

    /*
    {
      "責務": { "mark_default": "債務を破綻として明示する（返済計画の崩壊を Core の結果から知らせる入口）" },
      "引数": { "id": "破綻させる債務の識別子" },
      "戻り値": {},
      "副作用": { "entries_": "該当債務の declared_default を真にする" },
      "エラー": { "invalid_argument": "未知の識別子" }
    }
    */
    void mark_default(DebtId id);

    /*
    {
      "責務": { "status": "指定した債務の手数時点の状態を返す" },
      "処理": [
        "残高が0以下なら Closed とする",
        "破綻が明示されていれば Default とする",
        "満期前なら Open、満期から猶予内なら Delinquent、猶予を超えれば Default とする"
      ],
      "引数": {
        "id": "債務の識別子",
        "ply": "判定する手数"
      },
      "戻り値": { "status": "債務の状態" },
      "副作用": {},
      "エラー": { "invalid_argument": "未知の識別子" }
    }
    */
    [[nodiscard]] DebtStatus status(DebtId id, int ply) const;

    /*
    {
      "責務": { "outstanding": "指定した債務の手数時点の残高を返す" },
      "引数": {
        "id": "債務の識別子",
        "ply": "評価する手数"
      },
      "戻り値": { "balance": "残高（0 以上）" },
      "副作用": {},
      "エラー": { "invalid_argument": "未知の識別子" }
    }
    */
    [[nodiscard]] double outstanding(DebtId id, int ply) const;

    /*
    {
      "責務": { "total_outstanding": "全債務の手数時点の残高の合計を返す（与信の露出に使う）" },
      "引数": { "ply": "評価する手数" },
      "戻り値": { "total": "残高の合計（0 以上）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] double total_outstanding(int ply) const;

    /*
    {
      "責務": { "open_count": "手数時点で未返済（Open と Delinquent）の債務の数を返す（上限の判定に使う）" },
      "引数": { "ply": "評価する手数" },
      "戻り値": { "count": "未返済の債務の数" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t open_count(int ply) const;

    /*
    {
      "責務": { "summarize": "手数時点の帳簿の状態を集計する" },
      "引数": { "ply": "集計する手数" },
      "戻り値": { "summary": "残高の合計・件数・平均利率" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] LedgerSummary summarize(int ply) const;

    /*
    {
      "責務": { "entries": "帳簿に記録された全債務を発行順に返す" },
      "引数": {},
      "戻り値": { "entries": "債務の一覧（読み取り専用）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const std::vector<DebtEntry>& entries() const noexcept;

    /*
    {
      "責務": { "config": "帳簿の設定を返す" },
      "引数": {},
      "戻り値": { "config": "上限と猶予の設定（読み取り専用）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const LedgerConfig& config() const noexcept;

    /*
    {
      "責務": { "record_refinance": "新規の債務が旧債務の返済に充てられたことを、新規から旧への由来として帳簿に記録する（Issue #389 の REFINANCE）" },
      "処理": [
        "両方の識別子が帳簿にあるかを確かめる",
        "旧債務の識別子が新規より小さい（先に発行された）ことを確かめる",
        "同じ組が既に記録されていれば拒否する",
        "新規の由来に旧債務の識別子を追加する"
      ],
      "引数": {
        "new_id": "充当して発行された新規債務の識別子",
        "old_id": "返済に充てられた旧債務の識別子"
      },
      "戻り値": {},
      "副作用": { "origins_": "新規の由来に旧債務を追加する" },
      "エラー": { "invalid_argument": "未知の識別子、旧が新以上、同じ組の重複" },
      "補足": ["由来は帳簿の状態（残高・状態）を変えない。候補の試算では呼ばず、採用された着手の後に呼ぶ（#378 の規則）"]
    }
    */
    void record_refinance(DebtId new_id, DebtId old_id);

    /*
    {
      "責務": { "refinanced_from": "債務を発行するために充当された旧債務の識別子を、記録された順に返す" },
      "引数": { "id": "新規債務の識別子" },
      "戻り値": { "old_ids": "充当された旧債務の識別子の一覧（由来が無ければ空）" },
      "副作用": {},
      "エラー": { "invalid_argument": "未知の識別子" }
    }
    */
    [[nodiscard]] std::vector<DebtId> refinanced_from(DebtId id) const;

    /*
    {
      "責務": { "refinance_depth": "再融資が連鎖した長さを返す（由来が無ければ 0、由来があれば旧債務の連鎖の最長 + 1）" },
      "処理": [
        "由来の旧債務ごとに連鎖の長さを求める",
        "最も長い連鎖に 1 を足す"
      ],
      "引数": { "id": "債務の識別子" },
      "戻り値": { "depth": "連鎖の長さ（0 以上）" },
      "副作用": {},
      "エラー": { "invalid_argument": "未知の識別子" },
      "補足": ["由来は旧から新へだけ記録されるため、再帰は必ず終わる"]
    }
    */
    [[nodiscard]] int refinance_depth(DebtId id) const;

    /*
    {
      "責務": { "is_debt_spiral": "新規債務が旧債務の返済に充てられる連鎖が、設定の深さ以上かを判定する（Issue #389 の Debt spiral）" },
      "処理": ["refinance_depth を求め、config の debt_spiral_depth 以上かを返す"],
      "引数": { "id": "債務の識別子" },
      "戻り値": { "spiral": "Debt spiral とみなすなら真" },
      "副作用": {},
      "エラー": { "invalid_argument": "未知の識別子" }
    }
    */
    [[nodiscard]] bool is_debt_spiral(DebtId id) const;

  private:
    LedgerConfig config_{};
    std::vector<DebtEntry> entries_{};
    DebtId next_id_ = 1;
    // 新規債務の識別子から、充当された旧債務の識別子の列への対応（再融資の由来、#389）
    std::map<DebtId, std::vector<DebtId>> origins_{};

    /*
    {
      "責務": { "allocate": "返済額を決定的な順序で債務へ配分する（repay と repay_from の共通処理）" },
      "処理": [
        "返済額を検査する",
        "残高が正の債務を、返済源の指定がある場合は対応する種類だけに絞って並べる",
        "利率の高い順、発行の古い順、識別子の小さい順に配分する"
      ],
      "引数": {
        "amount": "返済に充てる額（0 以上）",
        "ply": "返済した手数",
        "source": "返済源の指定（無ければ全債務が対象）"
      },
      "戻り値": { "allocations": "配分先と配分額の一覧（配分順）" },
      "副作用": { "entries_": "配分された各債務の返済累計を増やす" },
      "エラー": { "invalid_argument": "返済額が 0 以上の有限値でない" }
    }
    */
    std::vector<RepaymentAllocation> allocate(double amount, int ply, std::optional<RepaymentSource> source);
};

} // namespace kadoka::eggra_bank
