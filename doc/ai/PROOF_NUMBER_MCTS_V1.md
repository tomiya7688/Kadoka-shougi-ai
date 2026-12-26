# 数学者エレメンダール v1（Proof-Number MCTS）

- 目的: Issue #436 の数学者エレメンダールの仕様と、実装段階ごとの達成状況を定めます。
- 状態: 部分実装（証明数の基本部品と命題型のみ実装。探索本体・独立 checker は未実装）
- 最終確認日: 2026-12-26
- 関連: [シーソー v1](SEESAW_V1.md)、[千日手の裁定](../specifications/REPETITION_ADJUDICATION.md)、[対局結果契約](../specifications/GAME_OUTCOME.md)、[Engine Runtime Contract](../specifications/ENGINE_RUNTIME.ja.md)

## 要約

数学者エレメンダールは、PN-MCTS（Proof-Number Monte Carlo Tree Search）を主軸に、統計的な有望手探索と論理的な勝敗証明を同じ探索木で進める公式AIの設計です。推定勝率と証明済みの結果を混同しません。詰み専用ではなく、全局面を戦うことを目的にします。

証明数（pn）と反証数（dn）は、固定した証明対象の命題について、根側を OR、相手側を AND として更新します。未展開の合法手は pn=1, dn=1 として扱い、全応答を確認せずに AND を証明しません。

現時点で実装しているのは、証明数の共通更新則、確定状態の判定、命題型の妥当性検査です。探索本体、将棋 Core との接続、独立 checker は依存先（#217）の完了後に実装します。

## 対象と対象外

| 項目                                                 | 扱い                                              | 根拠                                  |
| ---------------------------------------------------- | ------------------------------------------------- | ------------------------------------- |
| pn/dn の飽和加算・確定状態・OR/AND 更新則            | 実装（`kadoka_shogi_proof_number`）              | Issue #436 の実装順序 2・実装着手仕様 v2 |
| 命題型 PropositionSpec（妥当性検査・期限判定・同一性） | 実装（`proposition.hpp`）                         | Issue #436 の命題型・設計深化 II         |
| 独立証明 checker（OR witness・AND 全応答の再検証）    | 未実装（依存: #217）                              | checker は Core の合法手・終局判定が必要 |
| 将棋 Core（履歴・合法手・終局判定）との接続          | 未実装（依存: #217）                              | 実装着手仕様 v2                         |
| reference PN-MCTS と探索木の統合                      | 未実装（依存: #217、既存 Engine/SearchRequest 接続） | 実装詳細 v3（#498）                      |
| 予算配分の拡張・固定評価器 ablation                   | 未実装（依存: reference PN-MCTS と checker）       | 設計深化 II の証明予算 scheduler         |
| 学習データ生成・Champion 昇格・rollback              | 未実装（依存: 段階 3〜5 の完了）                   | 学習・実戦の節                          |

## 証明数の更新則

| 節点 | pn（証明に必要な作業量の見込み）     | dn（反証に必要な作業量の見込み）     |
| ---- | ------------------------------------ | ------------------------------------ |
| OR   | 子の pn の最小。未展開手があれば 1 を候補に加える | 子の dn の和（飽和加算）。未展開数を加える |
| AND  | 子の pn の和（飽和加算）。未展開数を加える | 子の dn の最小。未展開手があれば 1 を候補に加える |

- 子も合法手も無い OR は pn=kInfinity, dn=0（根側に合法手が無い負け）とします。子も合法手も無い AND は pn=0, dn=kInfinity とします。
- pn=0 は証明済み、dn=0 は反証済みを表します。pn と dn が共に 0 の入力は不正として拒否します。
- pn と dn は確率でも正確な必要ノード数でもありません。

## 命題型

PropositionSpec は、証明対象を次の項目で表します。

- predicate: 判定する述語の識別子（空不可）。意味の解釈は #217 の契約で定めます。
- target_side: 根側（Root）または相手側（Opponent）。根側の勝利の反証と、相手側の勝利の証明を同じ値として扱いません。
- quantifier: 強制勝利（ForcedWin）、非敗北（NonLoss）、強制敗北（ForcedLoss）。戦術的目標は含めず、補助命題として別に扱います。
- horizon_plies: 手数の期限（半手単位）。nullopt は無期限です。期限付き命題では残りの手数を証明のキーに含めます（後続実装）。手数切れを無期限命題の反証にしません。0 手の期限は拒否します。
- ruleset・history_context: ルール版と履歴文脈の識別子（空不可）。履歴の異なる局面を同じ証明として再利用しないために使います。

## 完了条件の達成状況（Issue #436 実装順序）

| 段階                                                       | 状態     | 理由                                                       |
| ---------------------------------------------------------- | -------- | ---------------------------------------------------------- |
| 1. PN-MCTS 原論文・先行研究・ライセンス確認と研究登録       | 未実装（#436） | 文献確認と登録は本実装の範囲外です。                       |
| 2. pn/dn・命題・solved status の共通 schema、独立証明 checker | 一部実装 | schema と更新則・命題型は実装済みです。独立 checker は未実装（依存: #217）。 |
| 3. 小規模ゲームで全探索正解と照合、履歴依存・部分展開テスト | 未実装   | 小規模ゲームの Core が必要です（依存: #217）。             |
| 4. reference PN-MCTS と通常 MCTS の比較                    | 未実装   | 探索本体は Core と Engine 契約が必要です（依存: #217）。   |
| 5. 将棋統合、予算配分拡張、固定評価器 ablation              | 未実装   | 段階 3・4 の後に行います。                                 |
| 6. 学習データ生成、Champion 昇格・rollback・リーグ登録      | 未実装   | 段階 4・5 の後に行います（#436 内の後段）。                 |

## テスト

- `kadoka_proof_number_test`: pn/dn の飽和、確定状態、OR/AND 更新、未展開手、視点反転、不正入力を検証します。
- `kadoka_proposition_test`: PropositionSpec の空の識別子・0 手の期限の拒否、期限判定、同一性（履歴文脈と対象側の違い）を検証します。

## 検証

```
cmake -S . -B <一時ディレクトリ> -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE=-g0 -DBUILD_TESTING=ON
cmake --build <一時ディレクトリ> --target kadoka_proof_number_test kadoka_proposition_test -j1
<一時ディレクトリ>/kadoka_proof_number_test
<一時ディレクトリ>/kadoka_proposition_test
```

## 関連

- 命題・証明の正しさは学習器から独立させ、証明済みの結果は推定より優先します。
- 未確定の枝の価値は保持し、証明探索だけで時間を使い切りません。
- 評価は通常 UCT/PUCT、MCTS-Solver、純 PN/df-pn、原論文 PN-MCTS、Kadoka 拡張を同じ条件で比べる計画です（段階 4 以降）。
