# AIリーグ対局Scheduler v1

- 状態: v1 仕様
- 最終確認日: 2026-12-05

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

## 対局上限の扱い（#548）

`SchedulerOptions::limits`（`MatchLimitPolicy`）がリーグ共通の管理上の上限を持ちます。項目は手数上限（`max_plies`）、1手番の探索回数上限（`max_engine_attempts_per_turn`）、管理上の実行時間（`admin_time_limit_ms`）、JSA500手規則の有効・無効（`jsa500_moves_rule`）です。

- 既定は `official_match_limit_policy()` で、手数・再試行・実行時間は無制限（空の `std::optional`）、500手規則は有効です。無制限は0と同じ意味にしません。
- データ生成とbenchmarkは、`benchmark_match_limit_policy()`（手数512、1手番3回）などの有限値を明示して選びます。既存の安全設定と互換を保ちます。
- 0は有限値として扱います（手数0は対局を開始せず、再試行0は直ちに停止します）。
- 管理上の実行時間は公式時計（持ち時間）と独立です。既定は無制限です（#548）。
- 無制限の手数は500手規則の無効化を意味しません。500手規則は `jsa500_moves_rule` で別に決めます。
- 個別の参加者（AI）は上限を上書きできません。上限は `create_schedule` の入力から全 `MatchConfig` に同じ値として入ります。

`MatchConfig` の `limit_policy_text`（`describe_match_limit_policy()` の正規化文字列、schema `league_match_limit_policy.v1`）と `limit_policy_hash`（`match_limit_policy_hash()`、`fnv1a64:` 接頭辞付き）に、実効値を記録します。

未接続の範囲（#548）: この scheduler の方針は、runtime の `MatchLimits` へ変換する処理をまだ持ちません。`run_headless_match` を呼ぶ各 runner（pure_thompson、pure_flat_monte_carlo、pure_cma_es）と CLI・設定ファイル・GUI への伝搬、各対局ログ・棋譜・データセット・rating pool への保存は、共通の `LeagueConfig` と #543・#544（正式終局の優先、探索中の中断の独立監視）の完了後に行います。runner の学習実行も、runner（tools/heavy_job/run_heavy_slot.sh）が main に入るまでは行いません。

## C++ API

`tools/ai_league/include/kadoka/league/match_scheduler.hpp` が `ScheduleMode`、`SchedulerOptions`、`MatchConfig` と `create_schedule()` を提供します。入力Registryを変更せず、出力は値型のvectorとして返します。
