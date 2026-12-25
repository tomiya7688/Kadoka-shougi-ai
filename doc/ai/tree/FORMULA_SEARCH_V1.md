# 永遠に伸びるじゃがいもの芽 探索式 v1

- 目的: 木探索の子選択式（PUCT・UCT相当の式）を型付きASTとして表し、検証・評価・変異・系譜つきarchiveを行う基盤の仕様と実装状況を定めます。
- 状態: v1 基盤実装（Issue #433）。完了条件は一部が済、一部が部分、残りが未着手または仕様不足です（後述の状態表）。
- 最終確認日: 2026-12-25

## 要約

探索式は、子ノードの特徴量（Q・P・親と子の訪問数）から子の選択スコアを返す型付きASTです。ASTの検証（型・ノード数・深さ・定数の範囲）を通った式だけを評価します。評価は副作用・乱数・時刻に依存せず、ノード数の上限により実行時間が有界です。NaN・無限大・ゼロ除算などの無効値が出た場合は、基準式（PUCT）へ戻して失敗を記録します。

基準式は次のとおりです（Issue #433 の記述による）。

- PUCT: `Q + c * P * sqrt(N_parent) / (1 + N_child)`
- UCT: 基準式として同じ検証路で比べられるように実装されています。

v1 では、式の生成・変異・系譜archive・正規形による重複除去、固定局面screeningの段階計画、paired対局の集計、holdoutの分離、Championの昇格とrollbackの判定までを、対局実行を含まない純粋な部品として持ちます。対局の実行、USI・AI Package への接続、ablation、export は未着手または仕様不足です。

## 対象読者と使い方

探索式の研究者と、探索式を既存の探索木に組み込む開発者向けです。

- 式の検証と評価: `FormulaSpec` を作り、`validate` で検証し、`select` で子を選びます。
- 生成と変異: `formula_generator` の乱数生成と木の変異で候補を作り、`LineageArchive` に系譜つきで保存します。
- 選抜: `screening` の段階計画と同点を含む選抜、`paired_league` の集計とholdout分離を使います。
- 昇格: `ChampionRegistry` に、呼び出し側が与えた昇格条件で昇格させ、必要なら rollback します。

## 境界

| 境界 | 役割 | v1 の実装 |
| --- | --- | --- |
| `TreeSearchStrategy` | 子統計から子を選ぶ交換可能な戦略 | `tools/tree_strategy`（UCT・PUCT）を参照実装として使う |
| `FormulaSpec` | 型付きASTの検証・評価・正規形ハッシュ | `tools/formula_search/src/formula_spec.cpp` |
| `FormulaGenerator` | 乱数生成・木の変異・系譜archive | `tools/formula_search/src/formula_generator.cpp` |
| `screening` | 固定局面の段階計画と選抜 | `tools/formula_search/src/screening.cpp`（対局は含まない） |
| `paired_league` | paired集計・信頼区間・holdout分離 | `tools/formula_search/src/paired_league.cpp`（対局は含まない） |
| `ChampionRegistry` | Championの昇格・rollback | `tools/formula_search/src/champion_registry.cpp` |

- 式の評価は既存の `TreeSearchStrategy` の境界に従います。Engine・SearchRequest・SearchResult・ParticipantRegistry への接続は #498 の内部状態・接続仕様に従います（仕様不足。#498 の確定待ち）。
- 合法手・終局判定・履歴は既存のCore（#217）を使う予定です。v1 の式は合法性・終局証明を式の値で上書きしません。

## 式の仕様（v1）

- 版: `kSemanticsVersion = 1`。保護演算と丸め規則の意味を変えたら版を上げます。
- 上限: ノード数 `kMaxNodes = 32`（評価時間の上限を兼ねる）、深さ `kMaxDepth = 8`（根を1とする）、定数の絶対値 `kMaxConstantAbs = 1.0e6`。
- 保護除算: 分母の絶対値が `kDivisionEpsilon = 1.0e-12` 未満なら結果は 1.0 とします。
- 特徴量（`Feature`）: `Q`（子の平均価値、手番視点、未訪問は0）、`P`（子の事前確率）、`NParent`（親の訪問数の近似、最低1）、`NChild`（子の訪問回数）。
- 演算子（`Op`）: Constant・Feature（葉）、Add・Sub・Mul・ProtectedDiv・Min・Max・Abs・Log1p・SafeSqrt・Clip（実数）、Less（真偽）、Conditional（真偽による分岐）。
- 型: 実数（Real）と真偽（Bool）。型の不一致は検証で拒否します。
- 正規形: Add・Mul・Min・Max は交換可能として子を並べ替えます。正規形のハッシュから式IDを作ります。

## 状態表（Issue #433 の実装順序）

| 完了条件 | 状態 | 根拠と残件 |
| --- | --- | --- |
| FormulaSpec/AST/interpreter と UCT/PUCT 同値テスト | 済 | `tests/formula_spec_test.cpp` の PUCT・UCT 同値テストが通る（試験終了コード 0）。 |
| 数値安全性・合法性・決定論・時間上限のテスト | 部分 | NaN・無限大・保護演算・極端入力・決定性・ノード上限は試験済み。合法手の選択範囲と実時間の上限は未試験（実時間は #498 の予算計上と合わせて扱う）。 |
| 生成器・重複排除・系譜archive | 済 | `tests/formula_generator_test.cpp` で乱数生成・深さ上限・変異の系譜・archiveの重複除去・決定性を確認（試験終了コード 0）。 |
| 固定局面 screening と paired league、holdout 管理 | 部分 | 段階計画・同点選抜・paired集計・holdout分離は実装済み。固定局面の探索実行とpaired対局の実行は未着手（対局実行とエンジン接続は本モジュールに含めない）。 |
| Champion 昇格・rollback・USI/AI Package 統合 | 部分 | 昇格・rollback の判定と履歴は実装済み。昇格閾値の具体値は pilot で決めるため仕様不足（#433）。USI・AI Package 統合は仕様不足（#217・#498）。 |
| 複数予算・評価器での ablation、研究レポート | 未着手 | 対局実行が前提のため、screening と paired 対局の実行後に行う。 |
| 他AI向け探索式 export とライセンス・出典記録 | 未着手 | 関連論文の書誌・ライセンスは Research Registry #293 での確認が前提のため仕様不足（#293）。 |

## 未解決事項

- 昇格閾値（改善幅・不確実性・速度と安全性の制約）: pilot で決め、評価前に固定します。具体値は本書に書きません（仕様不足、#433）。
- 特徴量の拡張（depth・branching・remaining_budget_fraction・value_variance・uncertainty）: 観測可能性と教師の未来情報の禁止を満たす形で #433 の設計深化に従って追加します。v1 では未実装です（仕様不足、#433）。
- 式の評価時間の予算計上と、コンパイル版と interpreter の順位一致の検証: #498 の確定後に行います（仕様不足、#498）。
- 研究の打ち切り条件と予算上限、checkpoint と再開: 対局実行の設計に合わせて後で定めます（仕様不足、#433）。

## 関連

- [ノットマイナス v1](NOT_MINUS_V1.md)（seed付き候補順の選択器。同じ木探索の部品）
- [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)
- [Pure Tree v1 永続形式](PURE_TREE_V1.md)
