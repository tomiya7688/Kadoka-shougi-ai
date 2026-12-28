# AIリーグ対局Scheduler v1

- 状態: v1 仕様
- 最終確認日: 2026-12-28

## 目的

`create_schedule()` は `ParticipantRegistry` から対局設定の一覧を生成します。対局の実行とRating更新は行いません。参加者はRegistryのID順に読み取るため、総当たりモードは同じ入力から常に同じ順序になります。

## 方式と先後

- `round_robin`: すべての異なる参加者ペアを列挙します。
- `random`: 総当たり対象はそのままに、seedを使って決定論的な擬似乱数順へ並べ替えます。厳密な確率的一様性ではなく、同じmodeとseedで結果を再現することを目的とします。round_robinとrandomでは乱数列の消費位置が異なるため、modeをまたいだ対局seedの一致は保証しません。
- 各ペアは2局を作り、2局目で先後を入れ替えます。これによりペアごとに先後が同数となり、全参加者についても先手数と後手数が一致します。
- 2名未満のRegistryは入力誤りとして拒否します。

3名なら3組のペアに各2局、合計6局を作ります。v1ではラウンド間の休み順やリーグ戦途中からの追加スケジュールは扱いません。

## 入力と例外

未対応のmodeと2名未満のRegistryは `std::invalid_argument` で拒否します。全対局数が `size_t` の範囲を超える場合は `std::length_error` を送出します。対局一覧の確保に必要なメモリが不足する場合は、標準コンテナから送出される `std::length_error` または `std::bad_alloc` が呼び出し側へ伝わります。参加者数に実装固有の上限は設けません。

## MatchConfig

各出力には連番 `match_id`（`match-`接頭辞と、1始まりで8桁以上にゼロ埋めした番号。例: `match-00000001`）、先手・後手のParticipantId、両参加者のtime-control config hash、対局固有seedを含めます。`match_id` は1回のschedule内で一意で、別のschedule呼び出しでは再利用されます。同じRegistry、mode、seedから、C++20標準で定義された `mt19937_64` を使ってmatch順・ID・対局seedを再現します。整数seedからのエンジン初期化も標準で定義された方式を使います。

randomモードは残数を `n` とするFisher-Yates手順を降順で適用します。各indexは `threshold = (0 - n) % n` を使った棄却法でengine出力から一様に選び、棄却されなかった出力を `value % n` に変換します。シャッフル後は同じengineから出力順に1値ずつ取り出し、各matchのseedへ割り当てます。round_robinはシャッフルを省くため、異なるmode間で対局seedの一致は保証しません。

## リーグの対局規則（#548）

公式・データ生成・benchmark は別の機能ではなく、`LeagueConfig`（`tools/ai_league/include/kadoka/league/league_config.hpp`）の値の違いです。`SchedulerOptions::league` に渡した設定は各 `MatchConfig::league` に写り、`run_league_match()` がそこからだけ `runtime::MatchLimits` を作ります。AI の設定は受け取らないため、個別の AI は規則を上書きできません。

設定ファイルは 1 行目が `schema=kadoka.league_config.v1`、以降が `key=value` です。`#` で始まる行と空行は読み飛ばします。全項目が必須で、欠落・重複・未知の項目は拒否します。`serialize_league_config()` で書き出し、`parse_league_config()` で読みます。

| key | 値 | `LeagueConfig` の既定値（公式） |
| --- | --- | --- |
| `profile` | `official` / `data_generation` / `benchmark` | `official` |
| `max_engine_attempts_per_turn` | `unlimited` または 0 以上の整数 | `unlimited` |
| `max_plies` | `unlimited` または 0 以上の整数 | `unlimited` |
| `max_match_duration_ms` | `unlimited` または 0 以上の整数（管理上の実行時間） | `unlimited` |
| `automatic_impasse_rule` | `jsa_500_moves` / `disabled` | `jsa_500_moves` |
| `mutual_impasse` | `enabled` / `disabled` | `enabled` |
| `mutual_impasse_policy` | `jsa_24_point` / `tournament_27_point_replay_tie` / `tournament_27_point_white_wins_tie` | `jsa_24_point` |
| `time_control` | `none` または `<持ち時間ms>+<秒読みms>`（先後共通） | `none` |

判断の理由は次のとおりです。

- 公式持ち時間の値は、既存の仕様に定めがありません。仮の数値を置くと公式の値と誤って読まれるため、既定は「公式時計なし」とし、運用者が設定ファイルで指定します（#548）。
- `profile` は記録のための区分です。区分ごとの分岐や値の制限は置かず、有限値と無制限をどの区分でも選べます。区分ごとに固定する案は、専用の runner を増やすのと同じになるため退けました。
- `profile` は対局の裁定に影響しないため、実効値の記録と hash には含めません。

接続していない部分: 並列実行と監視・隔離（#544）、正式終局を上限より優先する裁定順の残り（#543）、rating 更新の冪等化（#546）、Dataset Registry の lineage（#547）です。GUI には対局を実行する機能がないため、GUI への伝搬はありません。

## C++ API

`tools/ai_league/include/kadoka/league/match_scheduler.hpp` が `ScheduleMode`、`SchedulerOptions`、`MatchConfig` と `create_schedule()` を提供します。入力Registryを変更せず、出力は値型のvectorとして返します。
