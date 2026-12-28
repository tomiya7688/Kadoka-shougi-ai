# リーグ対局規則の設定 v1（LeagueConfig）

- 目的: 公式・データ生成・benchmark で共通のリーグ対局規則の設定を定めます。
- 状態: 現行仕様です（#548）。
- 最終確認日: 2026-12-28
- 関連: [ヘッドレス対局 Runtime](HEADLESS_MATCH_RUNTIME.ja.md)、[対局Scheduler](../ai/LEAGUE_MATCH_SCHEDULER_V1.md)、[対局データの書き出し](../training/LEAGUE_DATASET_EXPORT_V1.md)、[Rating Store](../ai/LEAGUE_RATING_STORE_V1.md)

> 要約: リーグは1つの機能で、種類ごとの違いは `LeagueConfig` の値だけです。公式の手数と不正着手の再試行は無制限で、0 は無制限ではありません。実効値と識別子を対局ログ、データセット、rating pool に残します。

## 設定ファイル

`schema` は `league_config.v1` で必須です。`profile` は `official`（省略時）か `benchmark` で、書いた項目だけが上書きされます。未知のキー、`null`、負数、範囲外は拒否します。設定例は `tools/ai_league/configs/` にあります。

| キー                           | 値                                         | official        | benchmark      |
| ------------------------------ | ------------------------------------------ | --------------- | -------------- |
| `max_plies`                    | 整数か `"unlimited"`                       | 無制限          | 512            |
| `max_engine_attempts_per_turn` | 整数か `"unlimited"`                       | 無制限          | 3              |
| `admin_time_limit_ms`          | 整数か `"unlimited"`                       | 無制限          | 無制限         |
| `jsa500_moves_rule`            | 真偽値                                     | true            | true           |
| `mutual_impasse_enabled`       | 真偽値                                     | true            | true           |
| `mutual_impasse_policy`        | `jsa_24_point` など3種                     | `jsa_24_point`  | `jsa_24_point` |
| `time_control`                 | `"none"` か `main_time_ms` と `byoyomi_ms` | 300000 と 10000 | `"none"`       |
| `schedule`                     | `mode`、`seed`                             | 総当たり、0     | 総当たり、0    |

データ生成は専用の profile を持ちません。有限値か無制限を項目ごとに書いて選びます。

## 伝搬と上書きの禁止

`load_league_config` → `scheduler_options`（対局表） → `run_league_match`（共通 runner） → `to_match_limits`（runtime）の順に伝わります。上限と公式時計は `LeagueConfig` だけから作り、参加者ごとの項目はありません。対局表の上限が設定と違う時、`run_league_match` は実行を拒否します。探索設定（`SearchLimits`）は規則ではないため、runner の引数で渡します。

個体別の `run_league`（pure_thompson、pure_flat_monte_carlo、pure_cma_es）は、引数の `MatchLimits` の有限な安全設定をそのまま使い、対局表にはその実効値を記録します。

CLI は `kadoka_league_config show <file>` で実効値と識別子を表示します。リーグを扱う GUI は main にないため、GUI の伝搬はありません。

## 記録と再現

`describe_league_config` は版付きの1行 JSON で、そのまま設定ファイルとして読み直せます。`league_config_hash` はその FNV-1a 64bit（`fnv1a64:` 接頭辞）です。対戦配分（`schedule`）は規則ではないため含めません。

- 対局ログ兼棋譜: `serialize_league_match_record` の `league_game.v1`（指し手は USI）に、`league_config` と `league_config_hash` を入れます。
- データセット: `export_games.py` が識別子を検査し、`manifest.json` の `league_configs` に入れます。
- rating pool: `record_league_result` が pool を1つの規則に結び付けます（保存形式の `C` 行）。別の規則の結果と、規則の無い履歴への後付けは拒否します。指し直しと未解決は rating に反映しません。規則の無い従来の pool は形式が変わりません。

## 停止と安全

不正な手は履歴に入らず、公式時計を消費します。無制限の再試行は、公式時計（時間切れ負け）か `cancel_requested` で終わります。公式時計なしで無制限にする場合、呼び出し側は停止要求を必ず渡します。探索中に応答しない Engine の中断と隔離は #544 の担当です。管理停止は `Unresolved`（`Cancelled`）で、正式終局が優先します（#543）。

## 案の比較

- 公式の持ち時間: 「なし」の案は、不正な手を返し続ける AI が終わらないため退けました。D-52 の持ち時間5分と1手10秒を秒読みとして使う案を採用しました。値は仮です（#548）。
- 上限の表現: 0 を無制限にする案は、既存の 0 の意味が変わるため退けました。`"unlimited"` と明示し、内部は `std::optional` です。
- 識別子: SHA-256 の案は依存が増えるため退け、実効値の全文も併せて保存します。改ざん検出が目的ではありません。
- rating pool: 別ファイルに記録する案は、pool と離れると混在を防げないため退けました。

## 打切り率と学習分布の比較

`kadoka_league_config compare 20 1` は、ランダム、学習初期（30% で不正な手）、長期戦（駒を取らず未出現の局面を選ぶ）の各ペアを、benchmark と無制限（公式時計なし）で比べます。長期戦のペアは、実物の長期戦AI（カタツムリ、かたいやつ）の代役で、仮のものです（#548）。`pos_*` は手数の区間ごとの局面数です。

2026-12-28 の結果です（各20局、seed 1、開始局面は平手）。

| ペア           | 設定      | 打切り局数 | 平均手数 | 最大手数 | pos_1_100 | pos_101_300 | pos*301* |
| -------------- | --------- | ---------- | -------- | -------- | --------- | ----------- | -------- |
| ランダム       | benchmark | 0          | 371      | 500      | 2000      | 3579        | 1851     |
| ランダム       | 無制限    | 0          | 371      | 500      | 2000      | 3579        | 1851     |
| 学習初期       | benchmark | 20         | 27       | 79       | 540       | 0           | 0        |
| 学習初期       | 無制限    | 0          | 381      | 500      | 2000      | 3620        | 2015     |
| 長期戦（代役） | benchmark | 0          | 490      | 500      | 2000      | 4000        | 3817     |
| 長期戦（代役） | 無制限    | 0          | 490      | 500      | 2000      | 4000        | 3817     |

不正な手を返す AI は、3回の上限で全局が打ち切られ、中盤以降の局面が学習データに残りません。手数の上限512は、500手規則が有効な間は先に働きません。

## 未接続

- データ生成リーグの参加者と対戦配分（#500、#549）、個体別の学習実行からの共通 runner の利用。
- 探索中の中断と隔離（#544）、結果の冪等な反映（#546）、dataset の lineage（#547）。
- 実物の長期戦AIでの比較（該当 AI の実装後）。
