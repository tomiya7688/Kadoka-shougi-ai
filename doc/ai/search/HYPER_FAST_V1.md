# Hyper Fast v1

- 目的: どの瞬間に止められても、その時点でできるだけまともな手を返す「候補更新型」の公式AI Hyper Fast の仕様、C 高速コアの境界、計測結果、完了条件の達成状況を定めます。
- 状態: v1 実装（Issue #503）。完了条件は一部が達成、一部が部分、残りが未達です（後述の状態表）。
- 最終確認日: 2026-12-25
- 関連: [探索要求 Search Request v1](../../specifications/SEARCH_REQUEST_V1.md)、[持ち時間と探索時間の要件](../../development/TIME_CONTROL_V1.md)、[αβ探索 v1](../tree/ALPHA_BETA_SEARCH_V1.md)、[競技個体 Registry v1](../PARTICIPANT_REGISTRY_V1.md)

## 要約

Hyper Fast は、極端に短い時間でも合法で致命的でない手を返し、時間が増えるほど候補の順位を更新する AI です。通常の評価関数型が「与えられた時間で探索精度を高める」のに対し、Hyper Fast は first useful move、anytime quality、latency を第一目的にします。

実装は 3 層です。

1. C コア（`tools/hyper_fast/src/hyper_fast_core.c`）: 確保をしない固定 ABI。cheap scan、候補表、候補更新、軽量評価、小さな静的探索、期限と中断の確認を持ちます。
1. C++ 境界（`hyper_fast.cpp`）: 正本の `Position`・合法手・千日手判定を C コアの working state へ変換し、`SearchRequest` と履歴を受けます。
1. League・ベンチ・学習（`hyper_fast_league.cpp`、`hyper_fast_bench.cpp`）: Registry 登録、公式 League と data-generation League の対局、quality-latency benchmark、offline の重み学習です。

合法手の列挙、局面遷移、千日手と連続王手の裁定は、既存の Core を正本にします。C コアは合法手を再実装せず、境界で受け取った合法手の中からだけ手を選びます。C コアの内部には、探索用の擬似合法手の生成（取る手・全応手）がありますが、これは評価の読みにだけ使い、返す手の合法性には使いません。

## 対象範囲と対象外

- 対象: 1 手の探索、`SearchRequest` と履歴の受け取り、anytime の取得、telemetry、candidate trajectory、dataset provenance、Registry 登録、対局ハーネス、benchmark、offline 学習。
- 対象外: 巨大 NN の推論、対局中の online learning、深い完全探索、Hyper Fast 専用の合法手判定の正本化、評価関数型（#206）の評価器そのものの呼び出し。

## 探索の流れ

| Phase | 内容                                                                                                  | 実装            |
| ----- | --------------------------------------------------------------------------------------------------- | ------------- |
| 0     | 合法手が 0 なら `no_moves`、1 つなら即返す（`single_move`）。複数なら合法手の先頭を fallback として `best_so_far` に確保する           | `hf_begin`    |
| 1     | cheap scan。全合法手を 1 work unit ずつ採点する。採点した候補は順位表へ逐次挿入し、`best_so_far` を更新する                            | `scan_unit`   |
| 2     | candidate narrowing。上位 K と、tactical（取り・王手）枠、diversity（駒種）枠を active にする。K は合法手数と残り work から決める        | `narrow`      |
| 3     | progressive refinement。追加計算 1 単位を、今もっとも順位を変えそうな active 候補へ割り当てる。外した候補は予備から昇格し、最善が下がったときは外した候補を復活させる | `refine_unit` |

候補の段階（stage）は次のとおりです。段階が進むほど値は実際に近づきます。

| stage | 計算                                                      |
| ----- | ------------------------------------------------------- |
| 1     | cheap scan: 評価差、取り・成りの補正、王手、敵玉への近さ、目的地の取られる危険           |
| 2     | 1 手の tactical probe: 新しく利く敵駒の脅威、敵玉の周りの利きの増減             |
| 3     | 相手の forcing reply scan: 着手後に相手が取り合いで得る最大の価値             |
| 4 以上  | 取り合いだけの静的探索（深さ `max_qdepth`）。小さなキャッシュ（256 エントリ）を使う      |
| 最終    | 相手の全擬似合法手 + 静的探索（`full_stages` 段階）。全応手で玉を取られる場合は詰みとして扱う |

優先度は「段階の不確かさ − 最善との差」です。最善自身と王手の候補には加点します。王手の候補は、点が低くても外しません（捨て駒の詰みを落とさないためです）。

## Anytime の契約

- `best_so_far` は常に合法手です。`hf_begin` の直後から有効で、完了した候補更新だけを逐次反映します。期限や中断で途中になった更新は捨てます。
- `hf_snapshot_get` は任意の時点で `Best(t)`・`TopK(t)`・`Score(t)`・`Confidence(t)` と telemetry を返します。
- `hf_run` は何度でも呼べて、続きから再開します。停止条件（work unit・probe 数・期限・中断）は累計で比べます。
- 停止理由は `converged`・`work_limit`・`probe_limit`・`deadline`・`cancel`・`single_move`・`no_moves` です。

期限の決め方は次のとおりです。

1. `SearchLimits.time_limit` があれば、それと `hard_deadline_ms`（既定 10000）の小さい方です。
1. 時間も `node_limit` も固定 work も無ければ `default_time_ms`（暫定 50。#503）です。
1. `node_limit` は work unit の上限として扱います。`fixed_work_units` を指定すると時計を使わない決定的な動作になります。
1. 期限と中断は、scan では 8 単位ごと、refine では 1 単位ごと、静的探索では 16 節点ごとに確認します。

## 停止時の手の選び方（Issue #503）

どの停止理由（`converged`・`work_limit`・`probe_limit`・`deadline`・`cancel`）でも、返す手は同じ規則で決まります。

1. 返す手は順位表の先頭（rank 0）です。`hf_snapshot.best` と `hf_candidate_by_rank(0)` の手は一致します（#503）。
2. 順位は FastScore の降順です。同点は合法手の添字が小さい方を先にします。決定的な再現のためです（#503）。
3. 順位表に入るのは採点済みの候補だけです。添字が `scanned` 以上の候補は、まだ採点していないので返す手になりません（#503）。
4. 途中で止まった候補更新は捨てます。返す手は、完了した更新を反映した後の順位表で決まります（#503）。
5. 採点済みの候補が 1 つも無い時の手は、合法手の先頭（fallback）です（#503）。
6. 合法手の集合は正本の `generate_legal_moves` が決めます。C コアは、その集合の中からしか手を選びません（#503）。

この規則は学習した値を使いません。停止閾値の学習（予算別の停止閾値、keep/drop 閾値）は未達で、依存先は学習の実行です（#503）。試験は `hyper_fast_core_test` の `test_stop_time_selection` です（#503）。

## C ABI

公開ヘッダーは `tools/hyper_fast/include/kadoka/hyper_fast/hyper_fast_core.h` です。ABI の版は `HF_ABI_VERSION`（1）、コアの版は `HF_CORE_VERSION` です。

| 関数                                          | 役割                                     |
| ------------------------------------------- | -------------------------------------- |
| `hf_context_size` / `hf_init`               | コンテキストを呼び出し側が 1 回だけ確保して初期化する（コアは確保しない） |
| `hf_params_preset`                          | 重みのプリセット（0 手書き、1 学習済み tiny）            |
| `hf_begin`                                  | 局面と正本の合法手を受け、fallback を確保する            |
| `hf_run`                                    | 停止条件まで cheap scan と refinement を進める    |
| `hf_snapshot_get`                           | Best・TopK・Score・Confidence・telemetry   |
| `hf_candidate_by_rank` / `_by_index`        | 候補の順位順・添字順の取得（初期順位と最終順位を含む）            |
| `hf_trajectory_count` / `hf_trajectory_get` | candidate trajectory のイベント取得           |
| `hf_set_hint` / `hf_clear_hint`             | 定跡の hint を指定・取り消す（hf_begin は hint を保つため局面ごとに設定し直す。#503） |
| `hf_static_eval`                            | 手番側視点の FastScore                       |
| `hf_now_ns`                                 | 単調時計。期限の基準                             |

位置は 81 バイトの盤面（下位 4 bit が `PieceType`、`HF_COLOR_WHITE_BIT` が後手）、持ち駒 7 種 × 2、手番です。升の添字は `(段 - 1) × 9 + (筋 - 1)` で、Core の `Board` と同じ並びです。

## 定跡 hint（Issue #503）

`HyperFastConfig.opening_provider` に `kadoka::opening::OpeningProvider` を渡すと、探索は局面の SFEN を識別子に定跡の候補を取り、合法手のうち「信頼度 × 重み」が最大の手を C コアの hint として渡します（`select_opening_hint`）。同点は先に並んだ候補です。

- hint は cheap scan の加点だけに使います。最終的に返す手は探索が決め、定跡の手を直接返すことはしません。
- 合法手に含まれない候補は捨てます。定跡が無い局面では hint を使いません（`HyperFastOutcome.opening_hint_used` が false）。
- 既定は `nullptr`（無効）です。定跡を使う個体だけ `config_hash` に `opening_provider` の名前を入れ、使わない個体の hash は変えません。
- 供給源の所有は呼び出し側です。Hyper Fast は供給源を保存も更新もしません。

## 軽量評価（FastScore）

整数だけを使い、動的確保を使いません。盤上と持ち駒の価値、駒の前進（玉は逆に減点）を `work_make`・`work_unmake` で差分更新します。着手の特徴は、取り、成り、王手、敵玉への近さ、玉の移動、目的地の取られる危険、新しく利く敵駒の脅威、敵玉の周りの利きの増減です。重みは `hf_params` の固定小数点（1.0 = 16）です。SIMD は採用していません（計測で有効と確認できていないためです。#503）。

## 学習（offline）

対局中の online learning はしません。`bench::tune_params` が、teacher の評価値に対する平均 regret が下がるよう、9 個の重みを座標降下で調整します。

| 項目      | 値                                                                    |
| ------- | -------------------------------------------------------------------- |
| teacher | αβ（玉安全評価）で各合法手の後を深さ 2 まで読んだ評価値（着手を含め深さ 3）                            |
| 学習局面    | seed 1001 のランダム対局から 80 局面。検証局面は seed 2002 の 60 局面                    |
| 学習時の予算  | 固定 160 work unit                                                     |
| 結果      | 学習局面の平均 regret 151.1 → 116.5、検証局面 167.7 → 153.7                      |
| 採用した重み  | `w_capture` 24、`w_hang` 32、`w_attack_delta` 20（ほかは既定 16 と 8）。プリセット 1 |

再現は `hyper_fast_bench tune 80` です。プリセットは C コアへ定数として埋め込んでいます。checkpoint store への登録は未達です（#503）。

## candidate trajectory と provenance

`HyperFastConfig.record_trajectory` を有効にした dataset/debug preset だけが記録します。official latency benchmark では無効にして、計測の overhead を分けます。

スキーマ版は 1 です。1 回の判断が 1 行の JSON（`trajectory_to_json`）になります。

| 項目                                                                                     | 内容                                        |
| -------------------------------------------------------------------------------------- | ----------------------------------------- |
| `position_id`、`side`、`selected_move`、`stop_reason`、`final_result`                      | 局面（SFEN）、手番、選んだ手、停止理由、対局の結果               |
| `candidates[].move`、`initial_rank`、`final_rank`                                        | 候補、cheap scan 直後の順位、最終順位                  |
| `rank_timeline`、`score_timeline`                                                       | (work unit, 順位 / 評価値) の列                  |
| `work_units`、`first_seen_best_at`、`dropped_at`、`revived_at`、`selected`、`teacher_value` | 計算量、best 初出、外した時点、戻した時点、採用、teacher の値（任意） |
| `provenance`                                                                           | 下表                                        |

| provenance 項目                       | 内容                           |
| ----------------------------------- | ---------------------------- |
| `source_ai`                         | 常に `hyper_fast`              |
| `engine`、`checkpoint`、`config_hash` | エンジン名と版、プリセット名、設定の hash      |
| `c_core_version`                    | C コアの版                       |
| `budget_class`、`hardware_profile`   | 予算の名前、wall-clock 比較時のハードウェア名 |
| `trajectory_schema_version`         | 1                            |

dataset registry への登録は、出自の record だけ行えます（`make_trajectory_dataset_metadata` と `register_trajectory_dataset`）。接続の仮定は次のとおりです（#503）。

- `source_type` は `self_play`、生成元は `hyper_fast` と C コアの版です。
- 対戦相手は League の組ごとに異なるため、相手の欄は空です。
- `search_config_hash` は provenance の `config_hash` から `sha256:` 接頭辞を除いた 64 桁 hex です。
- 学習を行わないため `training_config_hash` は空です。作成日時と利用条件は呼び出し側が渡します。
- 全判断の engine・config hash・C コアの版が同じでなければ拒否します。

trajectory 本体は `write_trajectory_jsonl` で JSON Lines として追記できます。1 判断が 1 行で、既存ファイルの末尾へ追記します。書き込みや開く操作に失敗すると例外にします。

## Registry と League

- `ai_id = hyper_fast`、`primary_class = search`、`backend = c`、`training_required = optional`、`deterministic = configurable`（固定 work のとき true）、`history_aware = true`、`supports_anytime_result = true`、`supports_candidate_trajectory = true` を `search_config_hash` に入れます。
- 個体 ID は、プリセット、固定 work、`scan_only`、C コアの版、時間設定、`budget_class`、`hardware_profile` から決まります。
- `run_hyper_fast_league` は公式 League の総当たり、`run_hyper_fast_data_generation_league` は対局しながら trajectory を集め、`final_result`（win・loss・draw・unresolved）を埋めます。相手は任意の `Engine` です。
- 実際の League の運用（相手の組み合わせの選定、結果の集計）は ai_league の運用に委ねます。

## 計測結果

計測は `hyper_fast_bench 60 503`（60 局面、seed 503、Release、gcc 13.3.0、Intel Xeon 2.30GHz）です。teacher は αβ（玉安全評価）深さ 3 です。regret は 1 局面あたり上限 2000 cp、blunder は regret 300 cp 以上です。「mate miss」は、teacher が詰みを読んだ局面を外した割合で、該当局面が少なく（この集合では 1 局面）、傾向の根拠にはなりません。

### 固定 work unit（決定的）

| work unit | top1  | top3  | regret cp | blunder | p50 ms | p99 ms |
| --------- | ----- | ----- | --------- | ------- | ------ | ------ |
| 16        | 33.3% | 56.7% | 376.8     | 33.3%   | 0.033  | 0.113  |
| 64        | 50.0% | 70.0% | 234.5     | 20.0%   | 0.088  | 1.418  |
| 256       | 50.0% | 80.0% | 145.2     | 10.0%   | 0.865  | 4.967  |
| 1024 以上   | 50.0% | 83.3% | 139.0     | 8.3%    | 1.181  | 6.338  |

1024 以上では全候補の段階が最大になり `converged` で止まるため、値は変わりません。

### 壁時計の予算と比較対象

| 方式                          | top1  | top3  | regret cp | blunder | p50 ms | p99 ms  |
| --------------------------- | ----- | ----- | --------- | ------- | ------ | ------- |
| hyper_fast 0ms（fallback のみ） | 3.3%  | 18.3% | 828.7     | 68.3%   | 0.030  | 0.108   |
| hyper_fast 1ms              | 50.0% | 81.7% | 143.0     | 10.0%   | 0.822  | 1.017   |
| hyper_fast 5ms 以上           | 50.0% | 83.3% | 139.0     | 8.3%    | 0.80   | 4.6     |
| alpha_beta 1ms              | 58.3% | 90.0% | 175.0     | 16.7%   | 19.385 | 58.520  |
| alpha_beta 10ms             | 60.0% | 90.0% | 173.7     | 16.7%   | 23.636 | 72.632  |
| alpha_beta 50ms             | 86.7% | 96.7% | 59.7      | 3.3%    | 65.200 | 113.591 |
| greedy 1-ply                | 43.3% | 66.7% | 302.0     | 33.3%   | 0.023  | 0.088   |
| random legal                | 11.7% | 30.0% | 842.8     | 65.0%   | 0.015  | 0.067   |

- Hyper Fast は 1ms で、時間制限つきの αβ（1〜10ms の指定）より regret が小さく、実遅延は 1/20 以下です。ただし αβ は指定した時間上限を大きく超えるため（既存の αβ は上限の時間確認が粗いためです）、同一の実時間での比較ではありません。実時間が近い比較は「hyper_fast 1ms」と「greedy 1-ply」以外にありません。
- 評価関数型 #206 は、この版の時点で Engine としてコードに存在しません。比較対象は、既存の `AlphaBetaSearch`（玉安全評価）で代用しています。#206 との比較は未達です（#503）。
- 時間を増やしても 5ms 以降の品質が上がらないのは、候補更新が尽きて `converged` で止まるためです。より深い読み（全幅の探索）で時間を使い切る段階は未実装です（#503）。

### 初期 Top-K 再現率（cheap scan 直後）

Top-1 60.0%、Top-3 73.3%、Top-8 83.3%（teacher の最善手が上位 K に入る割合）です。

### C の性能（Release、1 スレッド）

| 項目                               | 値                       |
| -------------------------------- | ----------------------- |
| 局面の変換（`to_core_position`）        | 11 ns / 局面              |
| 合法手 → 候補表（`hf_begin`）            | 388 ns / 局面             |
| cheap scan                       | 87 ns / 手               |
| 候補更新（stage 2 以降の平均）              | 約 2.5 µs / 更新           |
| make / unmake の往復                | 約 2 ns                  |
| 1ms 期限の超過（p50 / p99、変換・合法手生成を含む） | -0.22 / 0.062 ms        |
| probe 速度                         | 約 340 万〜450 万 probe / 秒 |
| hot loop の確保                     | 0 回                     |

hot loop の確保 0 は、`hyper_fast_core_test`（`hf_begin` から `hf_run` まで C++ の確保 0 回）と、`hyper_fast_no_alloc_test`（C コアの静的ライブラリが `malloc`・`free` 系を参照しない）で確かめています。

## 検査

| 検査                            | 内容                                                                                       |
| ----------------------------- | ---------------------------------------------------------------------------------------- |
| `hyper_fast_core_test`        | ABI、変換の往復、符号、Phase 0、anytime の単調性、停止時の手の選び方（#503）、取り・捨て駒、決定性、期限・中断（別スレッド含む）、確保 0、多数局面の合法性                |
| `hyper_fast_engine_test`      | SearchRequest と履歴、trajectory と provenance、連続王手の反則手を返さないこと、trajectory の JSON Lines 書き出し、Registry、公式・data-generation League、ランダムに負けないこと |
| `hyper_fast_bench_test`       | 局面生成の決定性、quality-latency の傾向、αβ との比較、offline 学習                                          |
| `hyper_fast_no_alloc_test`    | C コアが確保関数を参照しないこと                                                                        |
| `KADOKA_ENABLE_SANITIZERS=ON` | 上記 3 つの試験を ASan と UBSan で実行（指摘 0）                                                        |

性能報告の再現は `hyper_fast_bench 60 503` です（引数は局面数と seed）。

## 完了条件の状態

| 完了条件                                       | 状態  | 根拠・未達の扱い                                                                            |
| ------------------------------------------ | --- | ----------------------------------------------------------------------------------- |
| Hyper Fast C core と安定した C ABI              | 達成  | `hyper_fast_core.h`、ABI 版 1                                                         |
| #217 の SearchRequest と履歴の adapter          | 達成  | `HyperFastEngine::search(const SearchRequest&)`                                     |
| Core の規則を再実装せず合法手を返す                       | 達成  | 合法手は `generate_legal_moves` のみ。千日手は `adjudicate_repetition`                         |
| hot loop の確保 0                             | 達成  | 試験 2 件                                                                              |
| fallback、cheap scan、progressive な候補更新      | 達成  | Phase 0 から 3                                                                        |
| 任意中断で `best_so_far` を返す                    | 達成  | `test_anytime_invariant`                                                            |
| hard deadline と cancel の試験                 | 達成  | `test_deadline_and_cancel`                                                          |
| 軽量評価                                       | 達成  | 整数・差分更新。SIMD は未採用（#503）                                                             |
| 固定 work の決定的 benchmark                     | 達成  | `hyper_fast_bench`                                                                  |
| 1ms、5ms、10ms などの quality-latency benchmark | 達成  | 上の計測結果                                                                              |
| #206 の時間制限つき基準との比較                         | 部分  | 既存 αβ で代用。#206 本体との比較は未達（#503）                                                      |
| offline で学習した tiny パラメータのプリセット             | 部分  | 9 個の重みのみ。keep/drop 閾値、予備方針、refinement 優先度、予算別の停止閾値の学習は未達（#503）                      |
| candidate trajectory のスキーマ                 | 達成  | スキーマ版 1                                                                             |
| dataset provenance                         | 達成  | 必須項目を持つ。出自の record を dataset registry へ登録できる。trajectory 本体は JSON Lines で書き出せる          |
| 公式 League 登録                               | 達成  | Registry 登録と対局ハーネス。名簿への追記は[第1次 League 名簿](../../development/FIRST_LEAGUE_ROSTER.md) |
| data-generation League 登録                  | 部分  | ハーネスは達成。RandomAvoid・specialist・過去の checkpoint を含む実運用の相手の組は未達（#503）                  |
| sanitizer と correctness の試験                | 達成  | 連続王手の千日手を避ける経路の統合試験のほか、`KADOKA_ENABLE_SANITIZERS=ON`（ASan と UBSan、recover 無効）で Hyper Fast の 3 試験が通過（`ctest -R hyper_fast`）|
| C 性能報告                                     | 部分  | 本書。cache miss 感度と profile-guided 最適化は未達（#503）                                       |

既定値と未達項目の扱いは次のとおりです（#503）。

### 既定値の理由

値は手書きの初期値です。学習や計測で選んでいないため、下表の理由は設計上の選択です。調整は学習の実行（未達項目を参照）で行います。

| 既定値                              | 理由                                                                 | Issue |
| -------------------------------- | ------------------------------------------------------------------ | ----- |
| `default_time_ms = 50`           | 時間も節点も指定されない時の上限。時間制限の無い探索で無限に続けないため。50 ms は予算クラスの一つ（#503） | #503 |
| `hard_deadline_ms = 10000`       | 持ち時間要件の 1 手 10 秒。どの設定でもこれを超えない（#503）                              | #503 |
| `k_base=12`、`k_min=4`、`k_max=24` | 初期の active 候補数。cheap scan の順位表の大きさに合わせ、K の下限と上限で探索量を一定の範囲に保つため（#503） | #503 |
| `reserve_slots=2`、`diversity_slots=2`、`tactical_slots=3` | 静かな好手と駒種の多様性、取り・王手の候補を落とさないための枠。合計が K の下限を超えない小さい値にするため（#503） | #503 |
| `prune_margin=400`               | 最善との差がこの値（cp）を超えた候補を active から外す。大きな駒損に相当する差を基準にするため（#503） | #503 |
| `revive_margin=150`              | 外した候補を戻す差の閾値。`prune_margin` より小さくして、順位が戻りやすい側に寄せるため（#503） | #503 |
| `max_qdepth=3`、`q_node_budget=96` | 取り合いの静的探索の深さと節点数の上限。1 更新の平均 2.5 µs（計測）に収めるため（#503） | #503 |
| `full_stages=2`                  | 最終段階で相手の全応手を読む段階の数。全応手の探索は高コストのため、最後の 2 段階に限るため（#503） | #503 |

### 未達項目と依存先

| 項目 | 状態 | 理由・依存先 | Issue |
| --- | --- | --- | --- |
| #206 の評価関数との比較 | 未達 | 評価関数型（#206）の評価器を単独で呼べる実装が、現在の CMake の対象とコードに無い（README の記述のみ）。依存先は #206 の評価器。比較には既存の αβ で代用している | #503 |
| 学習済みプリセットの checkpoint store への登録 | 未達 | `preset_checkpoint` は学習パイプラインの学習済み checkpoint を前提とし、未学習の保存を拒否する。現在の 9 個の重みは `hyper_fast_bench tune` の結果で、学習パイプラインを通していない。学習の実行は本作業では行わない（#503） | #503 |
| keep/drop 閾値、予備の方針、refinement 優先度、予算別の停止閾値の学習 | 未達 | 学習の実行が必要。本作業では学習を実行しない（#503） | #503 |
| data-generation League の実運用の相手の組 | 未達 | 相手（RandomAvoid、specialist、過去の checkpoint）の選定は ai_league の運用に依存する。本作業では対局を実行しない（#503） | #503 |
| teacher の provenance 分離（self-play、公式 AI 群、外部棋譜） | 未達 | 自己生成データと外部棋譜を生成する仕組みが未実装。依存先は data-generation League の実運用（#503） | #503 |
| cache miss 感度と profile-guided 最適化 | 未達 | 未計測。計測はプロファイラでの確認が前提で、本作業では実施しない（#503） | #503 |
| SIMD の採用 | 未採用 | 計測で効果を確認していないため採用しない（#503） | #503 |
| 候補更新が尽きたあとの深い読み | 未達 | 時間を使い切る全幅探索の段階は未実装。完了条件には含まれない（#503） | #503 |
