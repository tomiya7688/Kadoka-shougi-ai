# かたいやつ用 Over-Defense / Passivity 回帰判定（v1）

- 目的: 公式AI「かたいやつ」が「安全に勝てる手」を拒否する過剰防御・消極化（Passivity）へ退化していないかを、手の役割の列から数えて基準と比べる純粋関数を定めます。
- 状態: 実装済み（純粋判定のみ。テスト付き、CMake に登録済み）。役割を決める判定基準（Core）・対局の実行・学習への接続は未実装です（依存: Core / 対局評価）。安全性指標（safe-regret・千日手依存）の純粋判定を追補しました（閾値は呼び出し側が指定）。
- 最終確認日: 2026-12-24
- 親ページ: [設計書の目次](../../README.md)
- 関連: [Issue #299 の元となる方針（#201 / #379 / #380）](../../ai_catalog/ISSUES_301-252.md)、[悪手評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」の第一目的は負けないことです。そのため、長期戦・千日手・粘りそのものは消極化とはみなしません。この文書が扱うのは、**守りの手の割合が基準より増えた（過剰防御）**、または\*\*攻めの手の割合が基準より減った（消極化）\*\*かを、閾値を超える差で判定する純粋関数です。

実装は `tools/passivity_regression/passivity_regression.py` の 2 関数です。手の役割（守り・攻め・その他）は呼び出し側が与えます。役割を決める基準は Core 側の未実装項目で、この関数は基準を持ちません。閾値も既定値を持たず、呼び出し側が必ず指定します。

## 背景と範囲

- 解決する問題: 悪手回避だけを最適化すると、安全だが何も進めない「消極的」なAIへ退化し得ます（[Issue #299](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/299)）。Champion 昇格前に、その退化を数値で検出する必要があります。
- 対象: 手ごとの役割の列（`defense` / `attack` / `other`）から、守り・攻めの割合を集計すること。現在の列と基準の列を比べて回帰を判定すること。
- 対象外:
  - 守りの手・攻めの手を判定する基準（Core の責務）。
  - 対局の実行と、対局記録から役割の列を作ること（対局評価の責務）。
  - 学習への接続と、Champion Gate への統合（依存: 上記の完了後）。
  - 勝ち切り率・pressure の放棄など、Issue #299 の他の指標（未実装。安全手の regret と千日手の依存は追補の節を参照）。

## 要件

- 利用者が達成すること: 候補の AI が基準より守りに偏りすぎていないか、攻めを手放していないかを、対局の役割の列から確かめる。
- 機能要件:
  - 役割の列の件数と、守り・攻め・その他の件数と割合を返す。
  - 現在と基準の割合の差が閾値を超えたら回帰とする。過剰防御と消極化を別々に返す。
- 品質要件・制約:
  - 標準ライブラリのみを使う。
  - 件数 0 の列と範囲外の役割は拒否する。割合を既定値で埋めない。
  - 閾値は 0 以上 1 以下の有限な実数に限り、既定値を置かない。
- 前提条件: 役割の列は呼び出し側が作る。

## 設計

- 構成要素と責務:
  - `summarize_roles(moves)`: 役割の列から件数と割合を求める。
  - `judge_over_defense_regression(current_moves, baseline_moves, *, threshold)`: 2 つの列を集計し、差を閾値と比べる。
- データ形式・状態: 手の役割は文字列 `"defense"`・`"attack"`・`"other"` の 3 種類です。割合は小数（0.0 から 1.0）です。純粋関数で、状態を持ちません。
- 判定式:
  - 過剰防御: `守りの割合（現在）− 守りの割合（基準）` が閾値を超えたら回帰。
  - 消極化: `攻めの割合（基準）− 攻めの割合（現在）` が閾値を超えたら回帰。
  - 差が閾値ちょうどのときは回帰としません（「超えたら」の定義）。
  - 差は小数 12 桁で丸めてから比べます（浮動小数の誤差で判定が揺れないため）。
- 閾値の値: 既定値を置きません。Issue #299 は閾値を「実測後に定義する」としており、既存の Champion Gate の `max_regression`（0 以上の実数）にも具体値はありません。そのため、この v1 では呼び出し側が値を決めます。実測に基づく値は未実装 / 依存: 対局評価での実測。
- 代替案と採用理由:
  - 既定の閾値を置く案: 実測がないため値に根拠がなく、退けました。
  - 既存の `tools/defense_metrics`（評価値の悪化量に基づく指標）を流用する案: 指標の対象（悪化量）が異なるため、流用せず別の純粋判定として分けました。
  - 役割の判定を本モジュールに含める案: 判定基準は Core の責務であり、退けました。

## 入力・出力・エラー

- 入力: `moves` は手の役割の list。`threshold` は keyword-only の数値（省略不可）。
- 出力（`judge_over_defense_regression`）: `current`、`baseline`（`summarize_roles` の結果）、`defense_rate_diff`、`attack_rate_drop`、`threshold`、`over_defense_regressed`、`passivity_regressed`、`regressed`。
- エラー: list でない・件数 0・範囲外の役割・bool/nan/無限大/0 から 1 の外の閾値は `ValueError`。閾値を省くと `TypeError`。

## 長期戦の扱い

手数が長いことだけでは回帰としません。役割の割合が基準と同じなら、手数が増えても回帰としません。この性質は `tests/passivity_regression_test.py` で確かめます。

## 失敗時・運用

- 失敗パターン: 役割の列が空、または範囲外の役割を含む場合は、判定せずに例外で止めます。
- 移行・ロールバック: 新しい関数の追加だけで、既存の処理は変えません。

## 検証

- 実行: `python3 -I tests/passivity_regression_test.py` と `python3 -I tests/passivity_safety_metrics_test.py`（CMake の ctest `passivity_regression_test` と `passivity_safety_metrics_test` に登録）。
- 正常系: 手計算の割合と差、過剰防御の検出、消極化の検出、長期戦で割合が同じなら回帰としないこと。
- 異常系: 件数 0、範囲外の役割、list 以外、不正な閾値（bool・nan・範囲外）、閾値の省略。
- 完了条件: 上記テストの通過、`check_json_comments`・`check_shortcuts`・`check_docs`・`check_links` の通過。

## 安全性指標 v1 の追補（safe-regret・千日手依存）

実装は `tools/passivity_regression/safety_metrics.py`、テストは `tests/passivity_safety_metrics_test.py`（CMake: `passivity_safety_metrics_test`）です。局面ごとの判断は `{"chosen": 手, "candidates": [{"move", "risk"（小さいほど安全）, "utility"（大きいほど良い）, "is_repetition"（千日手の手か。千日手依存だけ必要）}]}` の形で、呼び出し側が作ります。

- `judge_safe_regret(decisions, *, risk_limit)`: 危険度が `risk_limit` 以下の候補（安全候補）の中で、選んだ手が最良 utility からどれだけ離れたかを集計します。選んだ手が危険なら採点せず `n_unsafe_choice` に数えます。採点 0 件のとき平均と最大は `None` です。
- `judge_repetition_dependency(decisions, *, risk_tolerance, advantage_margin)`: 千日手を選んだ局面で、危険度が選んだ手の `risk_tolerance` 以内かつ utility が `advantage_margin` 以上高い非千日手があれば依存とみなします。率は全局面数に対する割合です。千日手が最も安全で他が明らかに危険な局面は依存としません。
- 閾値（`risk_limit`・`risk_tolerance`・`advantage_margin`）は既定値を持ちません。値は実測後に定めます（依存: 対局評価での実測）。
- 長期戦の扱い: 200 局面すべてで安全な最良手を選ぶ場合は regret 0、千日手の代案が同程度に有利でない場合は依存 0 になることを試験で確かめます（`test_long_game_is_not_penalized`）。代案も千日手なら依存としないことも試験します。
- 完了条件の状況（Issue #299）:
  - 達成: safe-regret、context-aware repetition dependency（純粋関数と試験）。長期戦を罰しないこと（試験）。
  - 仕様不足（飛ばした項目）: winning conversion（「十分な優勢」の基準が未定）、safe opportunity rejection / unnecessary retreat（「明確な機会」「大きく捨てた」の基準と、material / activity の扱いが未定）、pressure abandonment（SURVIVE / PRESSURE の分類基準が未定）。
  - 依存先待ち: Champion Gate への統合、benchmark fixtures（局面セットは対局評価の依存）、#379 / #380 との整合の確認。

## 未実装（依存先つき）

- 守り・攻めの役割を決める判定基準（依存: Core）。
- 対局記録から役割の列を作ること、対局の実行（依存: 対局評価）。
- 実測に基づく閾値の決定（依存: 対局評価での実測）。
- Champion Gate への統合と学習への接続（依存: 上記すべて）。
- Issue #299 の winning conversion（勝ち切りの判定基準が必要。仕様不足）、safe opportunity rejection / unnecessary retreat（機会の閾値が必要。仕様不足）、pressure abandonment（SURVIVE/PRESSURE の分類が必要。依存: Core）。
- benchmark fixtures（局面セットの作成。依存: 対局評価）。

## 関連資料

- 実装: `tools/passivity_regression/passivity_regression.py`
- テスト: `tests/passivity_regression_test.py`（CMake: `passivity_regression_test`）
- 関連 Issue: #299（本件）、#201（防御性能の基準）、#379 / #380（辞書順の目的）
