# トレンド-マシン v0

- 状態: v0 実装の設計（一部未実装）
- 最終確認日: 2026-12-26
- 関連: [Issue #415](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/415)（親 #205）、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[Core 盤面と合法手](../../engine/include/kadoka/movegen.hpp)

## 要約

トレンド-マシンは、対戦相手が実際に指した局面と着手を append-only ログへ追記し、同一局面（完全一致）で最後に観測した相手の着手をそのまま指す AI です。未観測の局面は seed 付きの一様ランダムで合法手を選びます。選択基準は観測の新しさ（`sequence_id`）だけで、頻度・勝率・評価値は使いません。学習器は持ちません。

v0 で実装済みなのは、正規化された局面キー、相手着手の追記、最新索引、完全一致の参照、合法性の検証とランダム fallback、決定的な `sequence_id`、LIVE_TREND の即時反映、ログからの replay、過去時点の観測だけを取り出す `until` です。

未実装の項目は本書の最後にまとめ、依存先を `依存: #N` で示します。

## 実装の所在

| 種別 | パス |
| --- | --- |
| 公開ヘッダ | `tools/trend_machine/include/kadoka/trend_machine/trend_machine.hpp` |
| 実装 | `tools/trend_machine/src/trend_machine.cpp` |
| 試験 | `tests/trend_machine_test.cpp`（CTest 名 `kadoka_trend_machine_test`） |

## 観測と索引

- 書き込むのは相手の着手だけです。自分が指した手は DB に入れません。これにより自己模倣のループを避けます。
- `TrendMemory::observe` は、局面の合法手に含まれる着手だけを受け付けます。不正な着手は例外を投げ、DB を変えません。
- `sequence_id` は DB が割り当てる単調増加の番号です。timestamp は表示用で、選択には使いません。
- 索引は次の 2 種類です。
  - Global: 局面の完全一致から、全相手横断の最新観測を引きます。v0 の official 設定です。
  - PerOpponent: （局面, opponent_id）から相手ごとの最新観測を引きます。研究用です。
- `opponent_id` は観測の由来であり、検索の必須キーではありません。Global では参照しません。

## 選択

1. 局面の合法手を Core の `generate_legal_moves` で得ます。AI 側で合法性を再実装しません。
2. 完全一致の最新観測があり、その手が合法手に含まれるなら `trend_hit` で返します。
3. 最新観測が現局面で不合法なら `random_illegal_latest`、観測が無ければ `random_unobserved` として一様ランダムに選びます。
4. ランダムの乱数は seed から毎回作り直すため、同じ入力では同じ手になります。
5. 古い観測でも完全一致なら使います。減衰は行いません（TREND_DECAY は研究用の別 preset です）。

設定 `TrendMachineConfig` の既定 seed は `1` です。仮の値（#415）です。参加者 identity に含める seed の設計は #415 の後続で決めます。

## 保存と replay

- `TrendMemory::log()` は append-only ログを読み取り専用で返します。監査と snapshot に使います。
- `TrendMemory::replay(observations)` は、順不同の観測列を `sequence_id` で並べ直し、同じ索引を再構築します。`sequence_id` が 0 または重複する列は拒否します。
- `TrendMemory::until(N)` は、`sequence_id` が N 以下の観測だけで新しい DB を返します。元の DB は変えません。過去の benchmark へ未来の観測を混ぜないために使います。

## 未実装（依存つき）

| 項目 | 状態 | 依存 |
| --- | --- | --- |
| GAME_COMMIT（対局終了時に観測を反映） | 未実装（依存: 対局終了フック。Issue 番号は未確定） | 対局ハーネス |
| snapshot 管理（`db_snapshot_id`、`schema_version`、`ruleset`、`random_seed` の保存と参照） | 未実装（依存: #217 の Core ruleset 定義） | #217 |
| 参加者（Registry への登録、`pure_latest_opponent_move_v1` の Pure/Reference 名の登録） | 未実装（依存: #317） | #317、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md) |
| 対局ハーネスでの固定条件対局（取消・空候補・同点・終局・先後反転の試験） | 未実装（依存: #217） | #217 |
| dashboard（現在の hit/miss、TrendAge、変化回数、volatility heatmap） | 未実装（依存: #323） | #323 |
| 研究指標（ExactTrendHitRate、TrendChangeCount、TrendVolatility、TrendPoisonability など）と poisoning・oscillation の benchmark | 未実装（依存: #317） | #317 |
| TREND_PER_OPPONENT と TREND_DECAY の preset 化 | 研究用。本体は実装済みの索引（PerOpponent）のみ。減衰は未実装（依存: #415 の preset 設計） | #415 |

## 試験

- `kadoka_trend_machine_test` は、最新手の選択、完全一致の境界、ply の無視、相手別索引、不正観測の拒否、illegal latest の fallback、replay、`until`、Engine の再現性を確かめます。
</content>
