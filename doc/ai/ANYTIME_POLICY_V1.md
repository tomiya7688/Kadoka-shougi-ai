# Anytime Policy + Value v1

- 状態: v1（中核の実装済み。学習モデルと対局接続は未実装）
- 最終確認日: 2026-12-25
- 関連: [Issue #256](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/256)、[親 #205](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/205)、[関連 #213](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/213)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[Minimax Regret v1](../training/MINIMAX_REGRET_V1.md)

## 要約

Anytime Orchestratorは、段階（fast policy、value検証、候補展開、深い探索、再評価など）を期限つきで順に実行し、期限時点の best-known move を返します。1ms、10ms、100ms、1sごとに別のAIを持つ代わりに、同じ段階列が時間に応じて途中まで進む構造です。

v1で実装したのは、段階の実行・期限・best-known の選択・順位反転と期限超過の記録・実測時間による省略です。あわせて、段階の種類（`StageKind`）と、構成例の順に並んでいるかを判定する `follows_reference_order` を持ちます。予算帯（1ms、10ms、100ms、1s）ごとに、期限超過率・由来の内訳・順位反転を集計する `summarize_by_band` も持ちます。評価を行うモデルや、各ゲームへの接続は依存先があるため未実装です。

## 目的と範囲

- 目的: 途中結果を常に返せる探索構造を、ゲームに依存しない形で持つ。
- 対象: 候補手を添字（合法手の列における位置）で扱う段階と、その実行制御。
- 対象外: 評価モデルの学習、局面からの合法手生成、対局による棋力測定、ゲーム固有の時間管理。

## 構成

```mermaid
flowchart LR
  Caller["呼び出し側（合法手の列と既定手）"] --> Orchestrator["AnytimeOrchestrator"]
  Stages["段階の列（fast → value → expansion → deep → re-evaluation）"] --> Orchestrator
  Orchestrator --> Result["AnytimeResult（best-known move と記録）"]
  Orchestrator --> History["段階ごとの履歴（EMA・中断回数・反転回数）"]
  History --> Orchestrator
```

| 要素 | 役割 |
| ---- | ---- |
| `AnytimeStage` | 名前と実行関数。実行関数は `StageContext::expired` で期限を確認し、`StageOutput` を返す |
| `AnytimeOrchestrator::run` | 段階を順に実行し、完了した段階の最良を best-known とする |
| `AnytimeOrchestrator::history` | 同じ名前の段階の実測履歴を返す |
| `AnytimeResult` | 返す手、由来（完了・途中・既定）、段階ごとの記録、反転回数、期限超過の有無 |
| `StageKind` | 段階の種類（fast_policy、cheap_value_verification、candidate_expansion、deeper_search、re_evaluation）。ensemble は再評価の一形態として扱う |
| `follows_reference_order` | 段階の種類の列が、構成例の順に重複なく並んでいるかを判定する純粋関数。空の列と部分集合は true |
| `default_budget_bands` | 既定の予算帯（1ms、10ms、100ms、1s）を昇順で返す |
| `summarize_by_band` | 実行ごとの予算と結果を予算帯ごとに集計する純粋関数。期限超過率、完了・途中・既定の別、順位反転の総数を返す。棋力は含めない |

## 実行規則

| 場面 | 規則 |
| ---- | ---- |
| 開始前に期限切れ | 段階を実行せず `skipped_expired` と記録する |
| 履歴の平均時間が残り時間を超える | 段階を実行せず `skipped_predicted` と記録する。後続の段階は続けて確認する |
| 段階が完了 | 評価の最良を best-known にする。前の完了済みの最良と違えば順位反転として数える |
| 段階が期限で中断 | 途中結果を保持して以降の段階を実行しない |
| 完了した段階が無い | 中断した段階の途中結果を `partial` として返す |
| 途中結果も無い | 呼び出し側の既定手を `fallback` として返す。既定手も無ければ `nullopt` |
| 同点 | 列の先に現れた候補が勝つ |

完了した段階の結果は途中結果より優先します。途中で止めた段階の評価は、部分的な候補集合に基づくため、完了した段階の結果を上書きしません。

## 決めた値と根拠

| 項目 | 値 | 根拠 |
| ---- | ---- | ---- |
| 平滑化係数（EMA） | 0.2（既定値） | 直近およそ5回の実測を主に見る。実測のばらつきを抑えつつ、局面ごとの変化に追随させるための値。学習品質の保証値ではない |
| 同点の扱い | 先頭が勝つ | 結果が入力の順序だけで決まり、同じ入力から同じ結果を返すため |
| 途中結果の扱い | 完了済みが無いときだけ使う | 部分的な候補集合を完了した結果より優先すると、期限直前の不完全な評価で手が変わるため |

## 経験からの調整

- 履歴は `AnytimeOrchestrator` の生存中に保持し、同じ名前の段階の実測時間を `ema_micros` に入れます。
- 履歴が無い段階は予測せず実行します。初回の実行で実測を得るためです。
- 期限超過率は `overrun_rate()` で返します。期限超過は、段階が期限を確認せずに時間を使った場合に起きます。

## 検証

`kadoka_anytime_policy_test` は次を検査します。

- 完了した段階のうち最後の最良が返り、順位反転が数えられること。
- 期限で中断した段階の途中結果より、完了済みの最良が優先されること。
- 完了段階が無いときの途中結果と、既定手・`nullopt` の扱い。
- 予算0での期限切れ、同点、同じ最良での反転なし。
- 履歴の予測による省略と、後続の軽い段階の実行。
- 指数移動平均の値、期限超過率、不正入力（係数、負の予算、非有限な評価値、空の段階）の拒否。
- 段階の種類の名前が安定していること、構成例の順・空・部分集合が受理され、逆順・重複・未知の値が拒否されること。
- 既定の予算帯が 1ms、10ms、100ms、1s であること。予算帯の集計で、予算が一致する観測だけを数え、期限超過率と由来の内訳と順位反転を正しく集計し、観測の無い帯は0になること。負の予算が拒否されること。

## 未実装（依存: 先行の作業）

| 項目 | 依存先 |
| ---- | ---- |
| fast policy、cheap value verification、candidate expansion、deeper search、ensemble または re-evaluation の段階の実行関数 | 学習済みモデルと評価器（#205 の manifest と Strategy/Trainer 共通I/F） |
| 将来の段階（実行関数）へ渡す DecisionContext と Budget contract | [#213](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/213) |
| 各予算帯（1ms、10ms、100ms、1s）の棋力測定と、順位反転の対局結果への結び付け。期限超過率・由来・順位反転の予算帯別集計は `summarize_by_band` で実装済み | 対局ベンチマーク（league 系の評価基盤）。棋力の仕様は未確定（仕様不足） |
| Shougi、Chess、Othello の時間制御と、Tetris のリアルタイム判断への接続 | 各ゲームの Core adapter と合法手生成 |
| 期限超過率の本番運用での監視 | 上記の接続 |

## 仕様不足（#256）

次の項目は、Issue #256 の本文だけでは値や方式が決まらないため、推測で決めていません。決定者が仕様を定めるまで未実装のままにします。

| 項目 | 不足している内容 | 影響する作業 |
| ---- | ---------------- | ------------ |
| 予算帯ごとの棋力の指標 | 棋力を何で測るか（勝率、Elo 差など）、対局数、基準とする相手が未定 | 予算帯別の棋力測定 |
| 期限超過率の合格値 | 何%までの期限超過を許すかが未定。現状は率を返すだけで、判定はしない | 本番運用での監視と合否判定 |
| 段階の入出力 | 段階の実行関数が受け取る局面の表現、評価値のスケール（符号・範囲）、候補の表し方が未定。現状は合法手の添字と有限の評価値のみを扱う | 学習済み評価器の接続 |
| 予算帯と実行の対応 | 予算が帯の値と一致しない実行を集計から外すかどうか。現状は一致するものだけを数える | 予算帯別の集計の解釈 |
| 期限切れ時の手の扱い（リアルタイム） | Tetris の判断で期限を過ぎた場合に、既定手を使うか、手を出さないかが未定 | Tetris への接続 |
| 予算の契約 | DecisionContext と Budget contract の項目と単位は #213 で定める | 段階の実行関数の引数 |

## 関連文書

- [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md): 確信度の算出。段階の評価を使う側で併用する。
- [Minimax Regret v1](../training/MINIMAX_REGRET_V1.md): 途中打ち切りの区間（anytime regret bounds）の別実装。
