#pragma once

// {
//   責務: [エッグラ銀行（#389）の債務台帳 v0 を提供する。損失を借金として記帳し、利息・期限・延滞・Default と融資承認・銀行スコアを計算する],
//   依存: [kadoka_shogi_specialty（EpisodeState）]
// }

#include "kadoka/specialty/episode_state.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::specialty {

// {
//   責務: [DebtType: 借金の種類（駒損・手損・玉形・空間・機動・構造・主導権）を表す],
//   補足: [v0 の判定器は Material・Tempo・KingSafety のみ使う。残りは台帳の型として先に定義する（#389）]
// }
enum class DebtType { Material, Tempo, KingSafety, Space, Mobility, Structure, Initiative };

// {
//   責務: [DebtStatus: 借金の状態（未返済・延滞・完済・Default）を表す],
//   補足: [Open は期限前の未返済、Delinquent は期限到来時点で残額がある状態、Closed は完済、Default は期限後も残る状態]
// }
enum class DebtStatus { Open, Delinquent, Closed, Default };

// {
//   責務: [RepaymentSource: 返済源（回収の見込みとなる将来の出来事の種類）を表す],
//   補足: [v0 の定義。返済源の検出は探索証拠（#217 完了後）に依存するため、本値は計画の記録だけに使う（#389）]
// }
enum class RepaymentSource {
    MaterialRecovery,
    PromotionGain,
    KingAttackGain,
    BreakthroughGain,
    InitiativeConversion,
    ForcedSequenceGain
};

// {
//   責務: [RepaymentPlan: 借金を発行する時点で決める返済計画（返済源・見込み額・期限・確度）を保持する],
//   フィールド: [source: 返済源] [expected_repayment: 見込みの返済額（0以上）] [expected_maturity_ply: 返済期限の手数] [confidence: 返済の確度（0〜1）],
//   エラー: [値の範囲が不正な計画は DebtLedgerV0 の発行で invalid_argument になる]
// }
struct RepaymentPlan {
    RepaymentSource source = RepaymentSource::MaterialRecovery;
    double expected_repayment = 0.0;
    std::uint32_t expected_maturity_ply = 0;
    double confidence = 0.0;
};

// {
//   責務: [DebtEntry: 一件の借金（元本・利率・発行と期限・残額・計画・状態）を保持する],
//   フィールド: [id: 台帳内の連番] [type: 借金の種類] [principal: 元本（0より大きい）] [interest_rate: 1手あたりの単利率] [issued_ply: 発行した手数] [maturity_ply: 返済期限の手数] [outstanding: 未返済の残額] [default_risk: 発行時の Default 危険度（0〜1）] [plan: 返済計画] [status: 状態],
//   副作用: [なし（値の保持のみ）],
//   エラー: [なし]
// }
struct DebtEntry {
    std::uint32_t id = 0;
    DebtType type = DebtType::Material;
    double principal = 0.0;
    double interest_rate = 0.0;
    std::uint32_t issued_ply = 0;
    std::uint32_t maturity_ply = 0;
    double outstanding = 0.0;
    double default_risk = 0.0;
    RepaymentPlan plan;
    DebtStatus status = DebtStatus::Open;
};

// {
//   責務: [BankConfigV0: 銀行の設定値（利率・上限・閾値・延滞の猶予・重み）を保持する],
//   フィールド: [interest_rates: 借金の種類ごとの単利率] [max_open_debts: 同時に未返済にできる件数上限] [credit_limit: 未返済残額の合計上限] [min_credit: 融資承認の信用度の下限] [max_default: 融資承認の Default 危険度の上限] [default_grace_plies: 期限後に Default とみなすまでの猶予手数] [existing_debt_penalty: 既存の未返済残額1単位あたりの控除] [default_risk_weight: 新規の Default 危険度の控除の重み],
//   補足: [全ての既定値は仮の値（#389）。実測の後に決める]
// }
struct BankConfigV0 {
    // 借金の種類ごとの単利率（仮の値。#389）
    double interest_rates[7] = {
        0.08, // Material（#389）
        0.12, // Tempo（#389）
        0.25, // KingSafety（#389）
        0.05, // Space（#389）
        0.10, // Mobility（#389）
        0.10, // Structure（#389）
        0.12, // Initiative（#389）
    };
    // 同時に未返済にできる件数の上限（仮の値。#389）
    std::size_t max_open_debts = 8;
    // 未返済残額の合計の上限（仮の値。#389）
    double credit_limit = 10.0;
    // 融資承認の信用度の下限（仮の値。#389）
    double min_credit = 0.5;
    // 融資承認の Default 危険度の上限（仮の値。#389）
    double max_default = 0.3;
    // 期限後に Default とみなすまでの猶予手数（仮の値。#389）
    std::uint32_t default_grace_plies = 0;
    // 既存の未返済残額1単位あたりの控除（仮の値。#389）
    double existing_debt_penalty = 0.5;
    // 新規の Default 危険度の控除の重み（仮の値。#389）
    double default_risk_weight = 2.0;
};

// {
//   責務: [DebtLedgerV0: 一局の債務台帳（EpisodeState）。借金の発行可否・返済の配分・期限と状態の遷移を扱う],
//   処理: [1: 対局開始時に台帳を空にし手数を0にする] [2: 採用された着手の後に手数を進め、期限と状態を更新する] [3: 借金の発行・返済は呼び出し側が採用された着手についてだけ行う],
//   フィールド: [entries: 台帳の借金一覧（発行順）] [ply: 対局開始からの手数] [next_id: 次に払い出す借金の番号] [config: 銀行の設定値],
//   副作用: [on_game_start と on_transition で内部状態を書き換える。issue_debt と apply_repayment も書き換える],
//   エラー: [元本・計画の値が範囲外なら invalid_argument]
// }
class DebtLedgerV0 final : public EpisodeState {
  public:
    // 台帳の借金一覧（発行順）
    std::vector<DebtEntry> entries;
    // 対局開始からの手数
    std::uint32_t ply = 0;
    // 次に払い出す借金の番号
    std::uint32_t next_id = 1;
    // 銀行の設定値
    BankConfigV0 config;

    // {
    //   責務: [DebtLedgerV0: 既定の設定で空の台帳を作る],
    //   引数: [なし],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    DebtLedgerV0() = default;

    // {
    //   責務: [on_game_start: 対局の開始局面で台帳を空にし手数を0にする],
    //   引数: [start: 対局の開始局面（内容は使わない）],
    //   戻り値: [なし],
    //   副作用: [entries・ply・next_id を初期化する],
    //   エラー: [なし]
    // }
    void on_game_start(const shogi::Position& start) override;

    // {
    //   責務: [on_transition: 採用された着手の後に手数を進め、期限と状態を更新する],
    //   処理: [1: 手数を1つ進める] [2: 残額0の借金を Closed にする] [3: 期限到来かつ残額ありを Delinquent にする] [4: 猶予を過ぎた残額ありを Default にする],
    //   引数: [before: 指す前の局面（使わない）] [move: 採用された指し手（使わない）] [after: 指した後の局面（使わない）],
    //   戻り値: [なし],
    //   副作用: [ply と各借金の status を書き換える],
    //   エラー: [なし]
    // }
    void on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) override;

    // {
    //   責務: [can_issue: 借金を発行できるかを、台帳を変えずに判定する（候補の試算評価に使う）],
    //   処理: [1: 件数上限を超えないかを見る] [2: 未返済残額の合計に元本を足して上限を超えないかを見る],
    //   引数: [principal: 新規の元本],
    //   戻り値: [発行できれば true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    bool can_issue(double principal) const;

    // {
    //   責務: [issue_debt: 採用された着手について借金を1件発行し台帳へ記録する],
    //   処理: [1: 発行可否（can_issue）を確かめる] [2: 計画の値と元本を検査する] [3: 利率を種類ごとの設定から決めて記録する] [4: 番号を払い出す],
    //   引数: [type: 借金の種類] [principal: 元本（0より大きい）] [plan: 返済計画] [default_risk: 発行時の Default 危険度（0〜1）],
    //   戻り値: [発行した借金の番号。発行できなければ std::nullopt],
    //   副作用: [entries と next_id を書き換える],
    //   エラー: [元本・確度・危険度が範囲外、または計画の期限が発行手数より前なら invalid_argument]
    // }
    std::optional<std::uint32_t> issue_debt(DebtType type, double principal, const RepaymentPlan& plan,
                                            double default_risk);

    // {
    //   責務: [apply_repayment: 返済額を未返済の借金へ古い順に配分して減らす（決定論的な配分）],
    //   処理: [1: 未返済（Open または Delinquent）を発行順に並べる] [2: 残額を先頭から減らす] [3: 残額0になった借金を Closed にする],
    //   引数: [amount: 返済額（0以上）],
    //   戻り値: [実際に配分した額],
    //   副作用: [entries の outstanding と status を書き換える],
    //   エラー: [amount が負なら invalid_argument]
    // }
    double apply_repayment(double amount);

    // {
    //   責務: [total_outstanding: 未返済残額の合計（Closed と Default を除く）を返す],
    //   引数: [なし],
    //   戻り値: [未返済残額の合計],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    double total_outstanding() const;

    // {
    //   責務: [open_count: 未返済（Open または Delinquent）の件数を返す],
    //   引数: [なし],
    //   戻り値: [未返済の件数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    std::size_t open_count() const;
};

// {
//   責務: [required_repayment: 時点 now_ply における必要な返済額（元本 × (1 + 利率 × 経過手数)）を返す],
//   処理: [1: 経過手数を発行手数から求める（負にならない）] [2: 元本・利率・経過から必要額を求める],
//   引数: [debt: 借金] [now_ply: 現在の手数],
//   戻り値: [必要な返済額],
//   副作用: [なし],
//   エラー: [なし]
// }
double required_repayment(const DebtEntry& debt, std::uint32_t now_ply);

// {
//   責務: [credit_score: 返済能力（確度 × 見込み返済額 ÷ 必要返済額）を返す],
//   処理: [1: 必要返済額が0以下なら 0 を返す] [2: 確度 × 見込み返済額 ÷ 必要返済額 を返す],
//   引数: [confidence: 返済の確度] [expected_repayment: 見込み返済額] [required: 必要返済額],
//   戻り値: [信用度（0以上）],
//   副作用: [なし],
//   エラー: [なし]
// }
double credit_score(double confidence, double expected_repayment, double required);

// {
//   責務: [loan_value: 新規融資の採算（見込み返済 − 元本 − 利息 − Default 罰則）を返す],
//   処理: [1: 利息を 元本 × 利率 × 期間 で求める] [2: 見込み返済から元本・利息・罰則を引く],
//   引数: [plan: 返済計画] [principal: 元本] [interest_rate: 単利率] [issued_ply: 発行手数] [default_penalty: Default 罰則],
//   戻り値: [採算値],
//   副作用: [なし],
//   エラー: [なし]
// }
double loan_value(const RepaymentPlan& plan, double principal, double interest_rate, std::uint32_t issued_ply,
                  double default_penalty);

// {
//   責務: [approve_loan: 新規融資を承認するかを判定する（信用度の下限と Default 危険度の上限を両方満たすこと）],
//   処理: [1: 信用度が min_credit 以上かを見る] [2: Default 危険度が max_default 以下かを見る] [3: 両方満たせば承認する],
//   引数: [score: 信用度] [default_risk: Default 危険度] [config: 銀行の設定値],
//   戻り値: [承認なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool approve_loan(double score, double default_risk, const BankConfigV0& config);

// {
//   責務: [bank_score: 銀行スコア（基礎値 + 融資の採算 − 既存残額の控除 − 新規 Default 危険度の控除）を返す],
//   処理: [1: 基礎値に融資の採算を足す] [2: 既存の未返済残額に既存控除の重みを掛けて引く] [3: 新規の Default 危険度に重みを掛けて引く],
//   引数: [base_value: 基礎値] [expected_loan_profit: 融資の採算] [existing_outstanding: 既存の未返済残額] [new_default_risk: 新規の Default 危険度] [config: 銀行の設定値],
//   戻り値: [銀行スコア],
//   副作用: [なし],
//   エラー: [なし]
// }
double bank_score(double base_value, double expected_loan_profit, double existing_outstanding, double new_default_risk,
                  const BankConfigV0& config);

} // namespace kadoka::specialty
