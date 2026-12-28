# リーグ共通設定 v1

- 目的: リーグ全体で共通の対局規則と管理上限を、保存・伝搬・再現できる形で定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-28
- 関連: [Headless Match Runtime](HEADLESS_MATCH_RUNTIME.ja.md)、[対局スケジューラ](../ai/LEAGUE_MATCH_SCHEDULER_V1.md)、[Rating Store](../ai/LEAGUE_RATING_STORE_V1.md)、[データ書き出し](../training/LEAGUE_DATASET_EXPORT_V1.md)

## 要約

`runtime::LeagueConfig` は用途（`profile`）と `MatchLimits` を持ちます。版付きの設定ファイルから読み、全局へ同じ値を渡します。実効値と識別子は、対局結果、対局ログ、棋譜、データセット、rating pool に記録します。

## 用途ごとの既定値

| profile | 手数上限と再試行上限 | 500手規則 |
| --- | --- | --- |
| `official` | 無制限 | 有効（別の設定で無効にできます） |
| `data_generation` | 512手、3回（有限値か無制限へ変更できます） | 有効 |
| `benchmark` | 512手、3回（有限値か無制限へ変更できます） | 有効 |

## 設定ファイル

1行に1つの `key=value` を書きます。空行と `#` で始まる行は無視します。全キーが必須で、欠落、重複、未知のキー、不正な値はエラーです。

```text
schema=kadoka.league_config.v1
profile=official
max_plies=unlimited
max_engine_attempts_per_turn=unlimited
automatic_impasse_rule=jsa_500_moves
mutual_impasse_agreement=enabled
mutual_impasse_policy=jsa_24_point
black_time_control=none
white_time_control=none
max_match_duration_ms=unlimited
```

- 上限は `unlimited` か非負の整数です。`0` は無制限ではありません。
- 持ち時間は `none` か `持ち時間ms:秒読みms` です。
- 500手規則、合意持将棋、持ち時間、対局実行時間の上限は、互いに独立です。
- `max_match_duration_ms` に達すると `Unresolved`（`MatchDurationLimit`）で止まります。停止要求と同じく、各出力の後で判定し、正式な終局を優先します。`0` は最初の非終局の出力で止まります。応答しない Engine の中断は対象外です（#544）。

## 伝搬と記録

| 段階 | 方法 |
| --- | --- |
| 計画 | `SchedulerOptions::match_rules_hash` が全 `MatchConfig` へ写ります |
| runner | `to_match_limits()` の結果を `run_headless_match` へ渡します。Thompson と flat Monte Carlo は `MatchLimits` を受け取り、pure CMA-ES は `run_league` の `rules` 引数を使います |
| CLI | pure tabu search と pure simulated annealing の match は、引数6に設定ファイルを受け取ります。指定時は引数4の手数上限を使いません |
| 対局結果・ログ | `MatchResult::limits_record`、`limits_hash`。各 `LeagueRun` とpure CMA-ES のログにも記録します |
| 棋譜 | `record_terminal(outcome, record)` が終局イベントの `match_limits` に書きます（任意の項目で、従来の棋譜も読めます） |
| データセット | [データ書き出し](../training/LEAGUE_DATASET_EXPORT_V1.md) が行の記録をマニフェストへ写します |
| rating pool | `RatingStore::set_match_rules_hash` が `R` 行に保存し、異なる規則の混在を拒否します |

## 判断と退けた案

- 設定形式は固定順の `key=value` にしました。JSON は読み取り側の依存が増えるため退けました。
- 実行時間の超過は `Cancelled` と分けました。打切りの原因を集計で区別するためです。
- pure tabu search などの benchmark の明示的な手数上限は、設定ファイルを指定しない限り従来のままです。

## 未接続の部分

- `usi_match` は独自の設定（`max_plies`）を使い、行に実効値を書きません。共通設定への接続は未実施です。
- 現行の GUI（`tools/ui_server`）に対局上限の設定画面はありません。
- 対局IDごとの rating 更新（#546）と Dataset Registry の lineage（#547）は、この識別子を受け取る側の実装が必要です。

## 打切り率と手数分布の比較

`tests/league_config_test.cpp` が、500手規則を無効にした固定seedの6局で、無作為AIと長期戦の代役（駒を取らず成らない手を優先）を比べます。安全上限は1500手（暫定値 #548）です。代役は実際の長期戦特化AIではないため、その比較は未実施です（#548）。

計測結果（2026-12-28、seed 100〜105と200〜205）: 512手を超えた局は、無作為AIが6局中3局（手数 215、216、424、1373、1430、1500）、長期戦の代役が6局中6局（全局が安全上限の1500手）でした。512手の上限はこの割合で局を打ち切り、長期戦型の学習分布から512手より後の局面を除きます。公式リーグは無制限を既定にします。標本は小さく、強さや一般の分布を示すものではありません。
