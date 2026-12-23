# 永遠に伸びるじゃがいもの芽 v0 設計（探索式の型付きAST）

- 目的: MCTS の子選択式を、検証可能な式（FormulaSpec）として表し、その式の保護演算・検証・正規化ハッシュ・PUCT との同値を定める。
- 状態: v0 部分実装（Issue #433 の依存なし部分）。型付き式・検証・保護演算・式ID・PUCT式・失敗時の fallback を実装済み。Core 接続・生成器・league・Champion 昇格は未実装（依存は各節に明記）。
- 最終確認日: 2026-12-23
- 関連文書: [探索戦略の交換可能な境界（UCT・PUCT）（v1）](../training/TREE_SEARCH_STRATEGY_V1.md)、[ROM v0](ROM_DISENGAGEMENT_V0.md)

## 要約

「永遠に伸びるじゃがいもの芽」は、MCTS の枝選択式そのものを式として表し、生成・検証・比較して進化させる公式AIです。v0 では、依存なしに作れる部分だけを実装します。具体的には、式の木（AST）、保護演算の意味（protected-v1）、検証と上限、正規化した式ID、PUCT を式で書いたものと既存 PuctStrategy の同値、式が失敗した時に PUCT へ戻す規則です。UCT の式化、生成器、Core 接続、対局による選抜は後続の単位です。

## 範囲

- 対象: `tools/formula_search`（ライブラリ `kadoka_shogi_formula_search`、ヘッダ `kadoka/formula_search/formula_search.hpp`）、`tests/formula_search_test.cpp`（試験 `kadoka_formula_search_test`）。
- 依存: `kadoka_shogi_tree_strategy`（`ChildStats` と `PuctStrategy`）。Core・探索エンジン・対局には依存しません。
- 実装済み（v0）: 演算種別と引数の個数、検証（`validate_expression`）、保護演算、式の正規化と式ID（`FormulaSpec`）、評価（`evaluate`）、PUCT式（`make_puct_spec`）、子の特徴量（`extract_features`）、失敗時の fallback を持つ方策（`FormulaPolicy`）。

## 構成

```mermaid
flowchart LR
  Build[ExpressionBuilder] --> Expr[Expression]
  Expr --> Val[validate_expression]
  Val --> Spec[FormulaSpec 正規形と式ID]
  Stats[ChildStats] --> Feat[extract_features]
  Spec --> Eval[evaluate]
  Feat --> Eval
  Eval -->|有限| Pick[最大の子]
  Eval -->|失敗| Puct[PuctStrategy へ fallback]
```

## 式の表現

- 式は `Node` の配列と根の添字で表します（`Expression`）。子の添字は必ず親より小さくします。これにより循環と前方参照を型の段階で排除し、評価は添字の順に1回ずつ行えます。
- 型は実数だけです。bool と int の型は後続単位です（実数だけで PUCT を表せるため）。
- 演算は次の表のとおりです。

| 種別                                         | 引数  | 意味                                    |
| ------------------------------------------ | --- | ------------------------------------- |
| Constant / Feature                         | 0   | 有限の定数、または特徴量                          |
| Neg / Abs / Log1p / SafeSqrt               | 1   | 符号反転、絶対値、protected の log1p・平方根        |
| Add / Sub / Mul / ProtectedDiv / Min / Max | 2   | 四則、保護除算、最小・最大                         |
| Clip / Conditional                         | 3   | `min(max(x, lo), hi)`、`x > 0 ? a : b` |

## 保護演算（protected-v1）

| 演算                 | 条件     | 結果  |
| ------------------ | ------ | --- |
| ProtectedDiv(a, b) | b = 0  | 0   |
| SafeSqrt(x)        | x ≤ 0  | 0   |
| Log1p(x)           | x ≤ -1 | 0   |

保護演算の意味は版として固定します。意味を変える時は版を上げ、式IDにも版を含めます（v0 の式IDは protected-v1 の意味を前提にします）。

## 特徴量（feature-v1）

| 添字  | 名前       | 値                  |
| --- | -------- | ------------------ |
| 0   | Q        | 子の平均価値（手番視点、未訪問は0） |
| 1   | P        | 子の事前確率             |
| 2   | N_parent | 子の訪問数の合計を1以上に丸めた値  |
| 3   | N_child  | 子の訪問回数             |

- 未実装（依存: 探索の状態と Core の履歴）: depth・branching・remaining_budget_fraction。
- 未実装（依存: 評価器の不確実性）: value_variance・uncertainty と、未観測フラグ。

## 検証と上限

| 上限                           | 初期値 | 根拠                                             |
| ---------------------------- | --- | ---------------------------------------------- |
| max_depth（根から葉までのノード数）       | 8   | #433 初期設定。既存の類似実装に式の上限は無いため、小さな式に制限する初期値として選んだ |
| max_nodes（ノード数。評価時の実行命令数と一致） | 64  | #433 初期設定。同上                                   |
| max_abs_constant（定数の絶対値）     | 1e6 | #433 初期設定。有限性は必須、桁は PUCT の係数として十分な範囲           |

- 検証の不備は `ValidationError` で返します（空、ノード数超過、根の範囲外、引数の個数違い、前方参照、特徴量の範囲外、非有限の定数、定数の上限超過、深さ超過）。
- `FormulaSpec::create` は不備があれば `std::invalid_argument` を送出します。

## 評価と失敗

- 評価は入力の特徴量が有限かを検査し、各ノードの値が有限かを検査します。非有限の値が出たら `evaluate` は `nullopt` を返します。
- `FormulaPolicy` は子ごとに評価し、strict な比較で最大を選びます（同点は先の添字）。1つの子でも失敗したら、そのノードの比較は全部 PUCT に揃えて選び直し、`used_fallback` を真にします。式と PUCT を一つの比較に混ぜないためです。
- 事前確率が負または非有限なら `invalid_argument` を送出します（PuctStrategy と同じ扱いです）。

## 式ID

- 正規形は前置記法の文字列です。定数は `%.17g` で書き、-0 は +0 に統一します。
- 式IDは正規形の FNV-1a 64 ビットハッシュを16桁の16進数にしたものです。
- 代数的同値（定数畳み込みなど）による重複排除は未実装です（依存なし。後続単位）。

## PUCT 同値

- `make_puct_spec(c)` は `Q + ((c·P)·√N_parent)/(1+N_child)` を、既存 `PuctStrategy` と同じ演算順序で組みます。
- 試験では、係数 0・0.5・1・2.5 のそれぞれで、乱数の子統計を 300 局面ずつ与え、既存 `PuctStrategy` と同じ子を選ぶことを確かめます。fallback は起きないことも確かめます。
- UCT の式化は未実装です（依存: 未訪問の子を最優先する規則を式でどう表すかの仕様決定）。`ln` の演算と未訪問の扱いを先に決めます。

## 未実装の部分

| 部分                                                                  | 状態                                    |
| ------------------------------------------------------------------- | ------------------------------------- |
| Engine / SearchRequest / ParticipantRegistry への接続、USI・AI Package 統合 | 未実装（依存: Core の探索要求と参加者 Registry）      |
| 合法手・終局・先後反転・取消の fixture                                             | 未実装（依存: Core 履歴・合法手・終局判定 #217）        |
| depth・branching・budget・value_variance・uncertainty の特徴量              | 未実装（依存: 探索の状態、評価器の不確実性）               |
| UCT の式化（未訪問優先の規則を含む）                                                | 未実装（依存: 未訪問の処理の仕様決定）                  |
| 生成器（GP の変異・交叉・初期集団）、系譜 archive、重複排除                                 | 未実装（依存: 式の生成予算と保存形式。生成器自体は本 v0 の後続単位） |
| screening、paired league、holdout 管理、複数予算の ablation                   | 未実装（依存: 対局評価と league）                 |
| Champion 昇格・rollback・再現可能な対局 manifest                               | 未実装（依存: Champion Registry と対局評価）      |
| 式の計算費用の実測、interpreter と compiled の順位一致                              | 未実装（依存: 探索実行基盤）                       |
| bool・int 型、代数的同値による重複排除                                             | 未実装（依存なし。後続単位）                        |

## 検証

- `kadoka_formula_search_test` は次を確かめます。PUCT式と既存 PUCT の同値（乱数 1200 局面）、特徴量の取り出し、検証の拒否（空・超過・前方参照・特徴量・定数・深さ）と上限ちょうどの受け入れ、保護演算の具体値、オーバーフローと NaN で nullopt になること、失敗時の fallback、同点は先頭、式IDの一致と不一致、不正な係数の拒否。
- 検査: `python3 tools/check_json_comments.py origin/main HEAD`、`python3 tools/check_shortcuts.py --base origin/main --head HEAD`、`python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/ai/SYMBOLIC_SEARCH_FORMULA_V0.md`。

## 未解決事項

- UCT の未訪問優先を式でどう表すか（上の未実装表を参照）。
- 上限の初期値（深さ 8、ノード 64、定数 1e6）が実験で妥当かは、固定局面の pilot で決めます。
- 式の計算費用と、探索全体の時間予算への計上方法は未定です（依存: 探索実行基盤）。
