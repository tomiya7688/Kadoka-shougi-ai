#pragma once

// エッグラ銀行（Issue #389）の DebtDetector・RepaymentDetector・返済計画の生成を、Core の局面から求める。
// 依存: kadoka_shogi_eggra_bank、kadoka_shogi_core（Position・合法手）。

#include "kadoka/eggra_bank/loan_policy.hpp"
#include "kadoka/position.hpp"

#include <vector>

namespace kadoka::eggra_bank {

/*
{
  "責務": { "DetectorConfig": "駒の価値（角=8 の正規化単位）と検出の単位・探索予算を保持する" },
  "フィールド": {
    "piece_values": "PieceType の順の価値",
    "king_safety_unit": "玉の囲いの点が1下がるごとの元本",
    "tempo_unit": "手損1回の元本と、王手1回の返済額",
    "pv_count": "返済計画に使う読み筋の上限",
    "horizon": "読み筋を追う最大の手数"
  }
}
*/
struct DetectorConfig {
    // None, 歩, 香, 桂, 銀, 金, 角, 飛, 玉, と, 成香, 成桂, 成銀, 馬, 龍
    std::array<double, 15> piece_values{0, 1, 3, 3, 5, 6, 8, 10, 0, 6, 6, 6, 6, 11, 13}; // 仮の価値（#389）
    double king_safety_unit = 1.0;                                                       // 仮の単位（#389）
    double tempo_unit = 1.0; // 本文の手損の例（#389）
    int pv_count = 4;        // 探索予算（#389）
    int horizon = 16;        // 仮の上限（#389）
};

/*
{
  "責務": { "DetectedDebt": "候補手が生む即時損失1件を保持する" },
  "フィールド": { "type": "債務の種類", "principal": "元本（正）" }
}
*/
struct DetectedDebt {
    DebtType type = DebtType::Material;
    double principal = 0.0;
};

/*
{
  "責務": { "material_balance": "指定した色から見た駒の損得（盤上と持駒の差の半分。駒1枚の損がその価値になる）を返す" },
  "引数": { "position": "局面", "owner": "基準の色", "config": "駒の価値" },
  "戻り値": { "balance": "駒の損得" }
}
*/
double material_balance(const shogi::Position& position, shogi::Color owner, const DetectorConfig& config);

/*
{
  "責務": { "king_shelter": "玉の周囲8マスの味方の駒の数から、相手の利きがあるマスの数を引いた点を返す" },
  "引数": { "position": "局面", "owner": "玉の色" },
  "戻り値": { "shelter": "囲いの点（玉が無ければ 0）" }
}
*/
int king_shelter(const shogi::Position& position, shogi::Color owner);

/*
{
  "責務": { "detect_debts": "手番側の候補手が生む駒損・玉形悪化・手損を検出する（DebtDetector）" },
  "処理": [
    "駒損は相手の応手の駒取りと自分の取り返しまでを読み、最も悪い損得との差にする",
    "玉形は指した直後の囲いの点の低下にする",
    "手損は取りも成りもしない玉以外の駒の後退にする"
  ],
  "引数": { "before": "指す前の局面", "move": "合法な候補手", "config": "価値と単位" },
  "戻り値": { "debts": "損がある種類だけの一覧" },
  "エラー": { "invalid_argument": "合法手でない" }
}
*/
std::vector<DetectedDebt> detect_debts(const shogi::Position& before, const shogi::Move& move,
                                       const DetectorConfig& config);

/*
{
  "責務": { "build_repayment_plan": "読み筋から実現する返済を数えて返済計画を作る" },
  "処理": [
    "先頭から pv_count 本の読み筋を horizon 手まで進める",
    "自分の手番に戻るたびに駒得・囲いの回復を、自分の王手ごとに手損の返済を数える",
    "確信度は返済が現れた読み筋の割合、見込み額はそれらの平均、満期は最後の返済の手数の最大にする"
  ],
  "引数": {
    "before": "指す前の局面",
    "move": "候補手",
    "continuations": "候補手の後の読み筋（相手の手から。探索の SearchEvidence から渡す）",
    "type": "返済する債務の種類",
    "config": "価値と予算"
  },
  "戻り値": { "plan": "返済計画（返済が無ければ見込み額と確信度は 0）" },
  "エラー": { "invalid_argument": "候補手か読み筋に不正な手がある" }
}
*/
RepaymentPlan build_repayment_plan(const shogi::Position& before, const shogi::Move& move,
                                   const std::vector<std::vector<shogi::Move>>& continuations, DebtType type,
                                   const DetectorConfig& config);

} // namespace kadoka::eggra_bank
