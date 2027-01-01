# 探索戦略の交換可能な境界（UCT・PUCT）（v1）

- 目的: 探索木の子ノード統計から次に訪問する子を選ぶ `TreeSearchStrategy` の共通インターフェースと、UCT（参照実装）、PUCT（事前確率の差し込み口）、訪問と価値の更新（backup）の仕様を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-25
- 親ページ: [着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

探索の戦略は、子ノードの統計（訪問回数、価値の合計、事前確率）を受け取り、次に訪問する子の添字を返します。戦略を差し替えても探索の他の部分は変わりません。UCT は未訪問の子を優先し、平均価値と探索項の和が最大の子を選びます。PUCT は、事前確率を探索項の重みに使います。事前確率は学習で作る値の差し込み口で、この文書では値の作り方は定めません。

## 範囲

- 対象: `TreeSearchStrategy` の共通I/F、`ChildStats`、`backup`、`UctStrategy`、`PuctStrategy`、不正入力の拒否、Pure Tree の辺から子統計への接続（`pure_tree_binding.hpp`）。
- 対象外: 局面の展開と合法手の生成（探索木そのもの）、Policy/Value の学習、Auto Tuning（#51）。

## インターフェース

| 名前                     | 役割                                                                                |
| ---------------------- | --------------------------------------------------------------------------------- |
| `ChildStats`           | 訪問回数 `visits`、価値の合計 `value_sum`、事前確率 `prior` を持ちます。`mean_value()` は未訪問なら 0 を返します。 |
| `backup(child, value)` | 訪問回数を 1 増やし、価値を合計に加えます。価値が非有限なら拒否し、何も変えません。                                       |
| `UctStrategy(c)`       | score = 平均価値 + c * sqrt(ln N / n) を最大にします。N は子の訪問回数の合計、n は子の訪問回数です。               |
| `PuctStrategy(c)`      | score = 平均価値 + c * prior * sqrt(N) / (1 + n) を最大にします。                             |
| `edge_to_child_stats(edge, prior)` | Pure Tree の辺（`PureTreeEdge`）の統計を `ChildStats` へ写します。訪問回数は uint32 に収まらないと拒否し、切り捨てません。価値の合計は平均価値と訪問回数の積です。 |
| `select_edge_index(strategy, edges, prior_of)` | 候補の辺を子統計へ写し、戦略の `select_child` で選んだ辺の添字を返します。`prior_of` が空なら全辺の事前確率は 0 です。 |

## 規則

- 未訪問の子（UCT）は、他の子より先に選びます。
- 同点は先の添字を選びます。
- 子が無いときは `nullopt` を返します。
- 事前確率が負または非有限のときは `invalid_argument` です。
- 探索係数 c が負または非有限のときは、戦略を作る時点で `invalid_argument` です。
- 計算は標準ライブラリの平方根と対数だけを使い、乱数は使いません。同じ統計なら同じ結果になります。

## 検査

`kadoka_tree_search_strategy_test`（CTest 登録）で次を確かめます。

- backup が訪問回数と合計を更新し、非有限値を拒否すること。
- UCT が未訪問を優先し、同点では先を選ぶこと。係数 0 では平均の高い子を選ぶこと。
- PUCT が事前確率の高い子を選ぶこと。
- 子が無いとき `nullopt` になり、負の事前確率と負の係数が拒否されること。
- 更新を繰り返すと、真の価値が高い子に訪問が集まること。
- 係数 c が NaN・無限大のとき、UCT と PUCT の両方を戦略を作る時点で拒否すること（#45）。
- 事前確率が NaN・無限大のとき拒否し、無限大の価値を backup が拒否して訪問数を変えないこと（#45）。
- PUCT で事前確率 0 の未訪問の子に探索項が入らず、訪問済みで平均価値の高い子が選ばれること（#45）。

## Pure Tree との接続

- 接続点は `tools/tree_strategy/include/kadoka/tree_strategy/pure_tree_binding.hpp` の 2 関数だけです。どちらも純粋関数で、Pure Tree の木を書き換えません。
- 既定値: 事前確率関数（`prior_of`）が空のときは全辺の事前確率を 0 とします。UCT は事前確率を使わないので結果は変わりません。PUCT で空を渡すと探索項が 0 になり、平均価値だけで選びます。理由は、事前確率の作り方（学習）を本文書の範囲外としているためです。
- 退けた案: (a) `PureTreeEdge` に事前確率の欄を足す案は、Pure Tree の永続形式を変えるため退けました。(b) 戦略が `PureTree` を直接読む案は、戦略を木の型に縛るため退けました。
- 訪問と価値の更新は、子統計に `backup` を使います。木へ書き戻す処理は Pure Tree 側の API（`PureTree`）で行い、この文書では定めません。
- 辺の平均価値は `[-1, 1]` の範囲で、Pure Tree 側の検査（`validate_pure_tree`）が担保します。この接続では有限性だけを検査します。
- 検査: `kadoka_tree_strategy_pure_tree_binding_test`（CTest 登録）で、写しの値、訪問回数の上限、不正入力の拒否、UCT・PUCT の辺選択、直接呼び出しとの一致を確かめます。

## 未実装の範囲（依存先）

- 改善判定（#428）: 同一条件の未学習評価で固有目的（同予算棋力・探索効率）が改善したかの測定は、この文書では行いません。採用条件の閾値は実測後に定めるため、本文書では値を置きません（#45）。
- Policy/Value 学習: 事前確率を学習で作る部分は対象外です。学習の実行は、runner（`tools/heavy_job/run_heavy_slot.sh`）が main に入るまで行いません（#45）。
- Auto Tuning（#51）: 係数 c の自動調整は対象外です（#45）。
- StrategyEngine（`origin/claude/ai-issue-210-cont2-1798200000` の `tools/strategy_engine`）: 本文書の I/F は子統計を対象とし、StrategyEngine とは別の型のため重複させていません。StrategyEngine は main に未取り込みのため、接続は行いません（#45）。
