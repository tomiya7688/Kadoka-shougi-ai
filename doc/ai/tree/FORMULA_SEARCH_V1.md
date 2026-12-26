# 探索式 v1（永遠に伸びるじゃがいもの芽）

- 目的: MCTSの子選択式を型付きASTで表し、検証・評価・生成・重複除去・系譜つきの保管までを定義します。
- 状態: v1 一部実装（#433）。育成・評価・Champion昇格は未実装です。
- 最終確認日: 2026-12-26

## 要約

探索式は、子の統計（Q・P・N_parent・N_child）から子の得点を計算する有限の木です。任意コード・I/O・再帰・無制限ループは持ちません。ノード数と深さに上限があり、評価時間は有界です。無効な値（NaN・無限大）が出た時は基準のPUCTへ戻し、その事実を記録します。

v1 で実装済みなのは、式の表現と検証、保護演算、UCT/PUCTに対応する参照式、式による子選択、決定的な生成器、正規形で重複を除く系譜つきarchiveです。研究のための評価（段階的なscreening・paired league・holdout）と、Champion昇格・rollback・USI統合は未実装です。

## 対象読者と使い方

探索の子選択式を試す C++ 開発者向けです。式を作るには `make_puct_formula`・`make_uct_formula`、任意の型付きASTから作るには `FormulaSpec` を使います。生成した式の保管には `FormulaArchive` を使います。

- 実装: `tools/formula_search/include/kadoka/formula_search/formula_spec.hpp`、`formula_archive.hpp`
- 実装: `tools/formula_search/src/formula_spec.cpp`、`formula_archive.cpp`
- 試験: `tests/formula_spec_test.cpp`、`tests/formula_archive_test.cpp`

## 受入条件と実装状況

Issue #433 の実装順序に対応します。

| 項目 | 状況 | 根拠・残件 |
| --- | --- | --- |
| FormulaSpec・AST・評価器と UCT/PUCT 同値テスト | 実装済み | 95f83a0。`kadoka_formula_spec_test` が PUCT・UCT の参照式と既存戦略の選択が一致することを確かめる |
| 数値安全性・合法性・決定論のテスト | 実装済み | 保護演算、NaN・無限値の戻り、検証拒否、同じ入力の同じ出力。`kadoka_formula_spec_test` と `kadoka_formula_archive_test` |
| 時間上限のテスト | 一部実装 | ノード数・深さの上限で評価時間を有界にしている。実時間の計測（nodes/sec）は未実装（依存: #428） |
| 生成器・重複排除・系譜archive | 実装済み | 本書「生成器」「archive」を参照 |
| 固定局面 screening と paired league、holdout 管理 | 未実装（依存: #217、#428） | 対局の履歴と終局判定を使う評価経路が必要 |
| Champion 昇格・rollback・USI/AI Package 統合 | 未実装（依存: #217、#498） | 既存の Engine・SearchRequest・ParticipantRegistry への接続仕様（#498）が必要 |
| 複数予算・評価器での ablation と研究レポート | 未実装（依存: 上の2項目） | screening と league が前提 |
| 他AI向け探索式 export とライセンス・出典記録 | 未実装（依存: #293） | Research Registry への論文・実装の登録が前提 |

## 式の表現

### 型と演算子

- 型は実数（Real）と真偽（Bool）の2種類です。根は実数でなければなりません。
- 葉は定数（Constant）と特徴量（Feature）です。特徴量は Q・P・N_parent・N_child の4つです。
- 演算子は Add・Sub・Mul・ProtectedDiv・Min・Max（2子）、Abs・Log1p・SafeSqrt（1子）、Clip（3子）、Less（2子、真偽を返す）、Conditional（真偽・実数・実数の3子）です。
- Add・Mul・Min・Max は交換可能とし、正規形では子を並べ替えます。

### 上限と有限性

| 名前 | 値 | 意味 |
| --- | --- | --- |
| kMaxNodes | 32 仮の値（#433） | 最大ノード数。評価時間の上限を兼ねる |
| kMaxDepth | 8 仮の値（#433） | 最大深さ（根を1とする） |
| kMaxConstantAbs | 1.0e6 仮の値（#433） | 定数の絶対値の上限 |
| kDivisionEpsilon | 1.0e-12 仮の値（#433） | 保護除算で分母を0とみなす閾値 |

上の値は本文に根拠がないため仮の値です（#433）。pilot の結果で決め直し、変更時は `kSemanticsVersion` を増やします。

### 保護演算（版1）

- ProtectedDiv は分母の絶対値が kDivisionEpsilon 未満なら 1.0 を返します。
- SafeSqrt と Log1p は負の入力を 0 に丸めてから計算します。
- Clip は min(max(x, lo), hi) で計算します。
- Conditional は第1子が 0 以外なら第2子を、そうでなければ第3子を返します。
- どのノードかの結果が非有限になると、式全体を無効にして基準式（PUCT）へ戻します（`FormulaStrategy::select_traced` が `fallback_used` を記録します）。

### 正規形と式の同一性

正規形は前置記法の文字列です。定数は17桁で書き、-0.0 は 0.0 とします。`canonical_hash` は版番号と正規形の文字列から FNV-1a 64bit で作ります。ハッシュは索引の補助に使い、同一性の判定は正規形の文字列で行います。

## 生成器

`generate_random_formula(seed, max_depth)` は、同じ種と深さに同じ式を返します。

- 乱数は splitmix64 で作ります。`std::uniform_int_distribution` は処理系で結果が違うため使いません。
- 根から再帰的に、型・深さ・残りのノード数の範囲で演算子を選びます。3回に1回は葉にします。
- 子の最小ノード数（実数は1、真偽は3）と最小の高さ（実数は1、真偽は2）を先に予約し、上限を超える演算子は選びません。
- 葉の定数は -2.0 から 2.0 の 0.25 刻みです（仮の値（#433））。
- 出来た木は `FormulaSpec` の検証を通します。生成器は実戦に必須ではありません。将来の提案器も同じ検証契約を通します。

## archive

`FormulaArchive` は探索式を正規形の文字列で重複除去して保存します。

- 各項目は式、正規形の文字列、ハッシュ、親の添字、世代を持ちます。
- 親がない式は世代0です。親がある式は親の世代の最大値に1を足した世代になります。
- 添字は追加順に0から振られ、取り消しはしません。
- 親の添字が範囲外なら `std::out_of_range` を送出します。

系譜は親の添字で辿れます。系譜の保存先は呼び出し側が決めます。永続化（checkpoint）と再開は未実装です（依存: #498）。

## 依存関係

| Issue | 関係 | 現状 |
| --- | --- | --- |
| #217 | Core の履歴・合法手・終局判定を使う評価経路 | 未実装（依存: #217） |
| #428 | 目的別評価と計測の基準 | 未実装（依存: #428） |
| #498 | Engine・SearchRequest・ParticipantRegistry への接続仕様 | 未実装（依存: #498） |
| #293 | Research Registry への登録 | 未実装（依存: #293） |
| #45 | UCT/PUCT の基準実装 | 既存の tree_strategy を使う |
| #237 | Algorithm Discovery との関係 | 独立（連携は未定） |

## 未解決事項

- 上限（kMaxNodes・kMaxDepth）と定数範囲は pilot で決めます。
- 時間上限の実測と、式計算費用の計上方法は #428 の計測基準に合わせて決めます。
- 系譜の永続化、Champion の rollback、再開 checkpoint は未実装です。
- 意味的な重複（正規形が違っても値が同じ式）の検出は行いません。完全同値とは断定しません。

## 検証

| 試験 | 内容 | 終了コード |
| --- | --- | --- |
| kadoka_formula_spec_test | 保護演算、検証拒否、正規形、UCT/PUCT同値、無効値の戻り、極端入力、決定性 | 0 |
| kadoka_formula_archive_test | 生成器の上限と決定性、0深さの拒否、正規形による重複除去と系譜、範囲外の拒否 | 0 |

試験は Release・`-g0`・`-j1` で、作業場の外の一時ディレクトリにビルドして実行しました。
