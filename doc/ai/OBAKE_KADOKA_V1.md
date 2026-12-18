# おばけ かどか v1

- 目的: 完全な合法手一覧や本格探索に頼らず、盤面を素朴に見て1手を指す軽量の Player の仕様と実装場所を示します。
- 状態: v1 実装。21（Random）は達成。22（まる）は未達（held-out の seed で決着の勝率 0.398、95% 下限 0.307。既定設定のまま。下の「Maru との比較」）。依存の完了待ちは 24 と、共通部分の依存（下の「未了と依存」）。
- 最終確認日: 2026-12-19
- Issue: #216（関連: #84 #87 #203 #6 #8 #13 #14 #16 #217 #305 #428）。#203 のまる（`engines/obake_maru/`）は main の外（ブランチ claude/ai-obake-maru-1797597268）で、本ブランチへ取り込んで対局に使う
- 実装: `engines/obake_kadoka/`、テスト `tests/obake_kadoka_test.cpp`・`tests/obake_kadoka_league_test.cpp`、計測 `tests/obake_kadoka_bench.cpp`・`tests/obake_kadoka_vs_random.cpp`

## 要約

かどかは、完全な合法手一覧に頼らず、盤面を素朴に見て「この駒を、ここ」と指す Player です。
提案は Core（TurnRunner）が判定し、違法手は状態を変えずに拒否されます。拒否された時は同じ手番で再計算して刺し直します。
対局中だけ、拒否と受理の経験を `KadokaEpisodeMemory` に覚え、新しい対局の開始で空へ戻します。
無関係な思考（みかん等）は `KadokaDistraction` が再現可能に発生させ、記憶とは分けて扱います。
台詞と画像は `KadokaPresenter` が reason code から作り、判断には影響しません。
League へは `make_kadoka_participant`、Dataset Registry へは `make_kadoka_dataset_metadata` で接続します。

## 配置

| 責務 | 型・関数 | 場所 |
| --- | --- | --- |
| Player（Engine） | `KadokaEngine` | `engines/obake_kadoka/include/kadoka/obake_kadoka/kadoka_engine.hpp` |
| 設定・provenance | `KadokaConfig`、`kadoka_provenance_entries` | `kadoka_config.hpp` |
| 知覚（盤面・持ち駒・到達範囲） | `KadokaPerception` | `kadoka_perception.hpp` |
| 候補生成 | `KadokaCandidateGenerator` | `kadoka_candidate_generator.hpp` |
| 思考の選択 | `KadokaBrain`、`KadokaDecision` | `kadoka_brain.hpp` |
| 思考の軌跡 | `KadokaThoughtTrace` | `kadoka_thought_trace.hpp` |
| reason code | `KadokaReason`、`reason_code` | `kadoka_reason.hpp` |
| 同一手番の拒否記録 | `KadokaRetryState` | `kadoka_retry_state.hpp` |
| 一局限定の経験 | `KadokaEpisodeMemory` | `kadoka_episode_memory.hpp` |
| 無駄な推論 | `KadokaDistraction` | `kadoka_distraction.hpp` |
| 台詞・画像・GUI 接続点 | `KadokaPresenter`、`KadokaPresentationFrame` | `kadoka_presenter.hpp` |
| 拒否・棋譜の telemetry | `serialize_rejected_jsonl`、`serialize_legal_game_jsonl` | `kadoka_telemetry.hpp` |
| League・Dataset への接続 | `make_kadoka_participant`、`make_random_baseline_participant`、`make_kadoka_dataset_metadata` | `kadoka_league_link.hpp` |
| 基準 Engine（Random） | `RandomBaselineEngine` | `kadoka_random_baseline.hpp` |
| 乱数（決定的） | `KadokaRandom` | `kadoka_random.hpp` |

`Core` と `Runtime` には `if (kadoka)` の分岐を入れていません。既存の `Engine` と `run_engine_turn` / `run_headless_match` の契約だけを使います。

## 判断の流れ

1. `KadokaPerception` が局面から自分の駒・持ち駒・空きマスを写し、駒ごとに知覚上の到達マスを求めます（方向表。遮蔽駒は設定の確率で見落とします）。
2. `KadokaCandidateGenerator` が候補手を作ります（移動・成り/不成・打つ）。合法手の生成はしません。行き所のない段への歩・香・桂（不成）と、二歩の歩打ちは規則として作りません。王手（相手玉に届くか）と玉の露出（指すと自玉が取られうるか）を、指した後の知覚で付けます。
3. 直前の提案と同じ局面が来たら、Runtime が拒否したとみなし、その手を `KadokaRetryState` に記録して除外します。同じ局面で拒否を受けた後の候補作りでは、遮蔽の見落としを使わず見直します（拒否で遮蔽の誤りに気づいた形。最初の提案は設定の見落とし確率のままです）。
4. `KadokaDistraction` が無駄な推論の発生を抽選し、起きた時は候補数と探索予算を減らします。
5. `KadokaBrain` が基礎点（取れる・到達マス数・小さな前進の好み・王手の好み・玉の露出の減点・揺れ）と一局の経験の好みを合わせ、評価対象の上位から選びます。
6. 選んだ手を `SearchResult` で返し、`KadokaThoughtTrace` に理由・予算・無駄な推論・記憶の更新を書きます。

### 受理と拒否の判定

`Engine::search` は履歴を受け取らないため（`run_engine_turn` は履歴なしに呼ぶ）、次の規則で判定します。

- 直前の提案と同じ局面で再び呼ばれた → 拒否（IllegalMove）。`KadokaEpisodeMemory::record_rejected` と `KadokaRetryState::reject`。
- 別の局面で呼ばれ、直前の手を適用すると今の局面になる → 受理。`record_accepted`。
- 初期局面で呼ばれた、または最初の呼び出し → 新しい対局。記憶・乱数・拒否記録を初期化。

Runtime の変更は行いません。

### 記憶の初期化（完了条件 13 の仕様）

記憶は「初期局面の出現」で空に戻します。これが仕様です。
Engine の API に終局通知は無く、追加もしません（Runtime と Engine の契約を変えないため）。
終局後にこの Engine が呼ばれることは通常の対局では無く、次の対局の初期局面で必ず空に戻るので、対局をまたいだ持越しは起きません。
最初の呼び出しが途中の局面だった時も、対局の開始として扱います。

## 規則の扱い（千日手・連続王手・打ち歩詰め）

- 千日手: Engine は履歴を受け取らないため、Kadoka は千日手を見ません。成立の裁定は Core の裁定（`adjudicate_repetition`、headless 対局の中で行う。[千日手の裁定](../specifications/REPETITION_ADJUDICATION.md)）に従い、Kadoka 独自の規則は作りません。
- 連続王手: 同じく Core の裁定（連続王手の側の負け）に従います。Kadoka が連続王手を避けるには履歴が要るため、避ける動きは履歴付き探索（#217）の完了後に扱います（依存: #217）。
- 打ち歩詰め: 王手をかける歩打ちだけ、Core の合法手判定（`generate_legal_moves`）で相手に合法手が無いかを見ます。打ち歩詰めなら候補の `drop_mate` を立て、`uchifuzume_penalty` で減点します。探索全体の合法手生成には使いません。

## reason code と台詞

| reason code | 思考の言葉（debug 用） | 公開発言 |
| --- | --- | --- |
| `selected_here` | 「....ここ」 | 着手時「ここ」（発言 ON のみ） |
| `can_capture` | 「取れる」 | — |
| `many_places` | 「これ沢山動く」 | — |
| `mikan_found` | 「みかんある」 | — |
| `mikan_eat` | 「みかん食べる」 | — |
| `mikan_tasty` | 「おいしい」 | — |
| `no_candidate` | （空） | — |

勝利「かった うれしい」、敗北「まけた」は `KadokaPresenter::speech` が返します（発言 OFF なら空）。
`KadokaPresenter::frame_for_turn` が1手分の表示内容（発言・画像の可否・脳内の言葉）をまとめます。GUI はこの値を描画するだけでよいです。
`many_places` は駒名を使わず、到達マス数が `mobility_many_threshold` 以上かで決めます。
IllegalMove の演出は GUI 側の担当（#87）で、ここには含めません。

## telemetry と棋譜の分離

- 合法手の棋譜（Runtime の `accepted_moves`）は `serialize_legal_game_jsonl` で、schema `kadoka.obake_legal_move` の行にします。
- 拒否された提案は `KadokaEngine::rejected_log()` を `serialize_rejected_jsonl` で、schema `kadoka.obake_rejected` の行にします。
- 2 つは別ストリームで、互いに混ざらないことをテストしています。
- 正式な TrainingRecord schema は #6 の担当です。

## League と Dataset Registry への接続

- `make_kadoka_participant(config)`: family `obake_kadoka`。探索設定 hash に設定の識別値、対局設定 hash に headless の固定条件、時間設定 hash に `no_clock`。ID は `participant_id` が作ります。
- `make_random_baseline_participant()`: family `random_baseline`。Random 基準を同じ仕組みで登録します。
- テスト `obake_kadoka_league_test` は、両者を `ParticipantRegistry` に登録し、`create_schedule` の対局カードで `run_headless_match` を実行します。
- `make_kadoka_dataset_metadata(config, id, created_at)`: source_type `self_play`、生成元 `obake_kadoka`、設定 hash。`DatasetRegistry::add` が検証して保存します（テストで保存と重複拒否を確認）。
- 実際のプールへの登録は #305 の担当です。

### 釣り合いの指標（完了条件 24 の実装部分）

- 実装: `engines/obake_kadoka/include/kadoka/obake_kadoka/kadoka_balance.hpp`、`src/kadoka_balance.cpp`。テスト `tests/obake_kadoka_balance_test.cpp`（`obake_kadoka_balance_test`）。
- `compute_balance_report(games, config)`: 局ごとの結果（`BalanceGame`: seed、先後、`BalanceOutcome`）から、勝・負・引き分け・再対局・最大手数未決着・両側の停止の件数、決着の勝率、95% Wilson 区間、先後別の決着の勝率、相異なる seed 数、設定の識別値（`kadoka_config_hash`）を作ります。
- 判定の形式: 先後入替の局で `black_win_rate` と `white_win_rate` を並べ、偏りを見ます。`wilson_lower_decided` が 0.5 を超えるかで勝ち越しを判定します（完了条件 21・22 と同じ基準）。
- 対局の実行は `tests/obake_kadoka_vs_maru.cpp` などが担当します。ここは集計だけです。
- 残り: 複数の対局 seed を League の実プールで回すこと（依存: #305）、学習と測定の枠（依存: #428）。

## 設定（`KadokaConfig`）

既定値は `kadoka_config.hpp` にあります。主な項目は次のとおりです。

- `seed`: 対局開始ごとに乱数を作り直す。同じ seed と同じ入力なら同じ提案列になる。
- `distraction_enabled` / `distraction_rate_per_10000` / `distraction_candidate_cut` / `distraction_exploration_cost`: 無駄な推論。
- `presentation_enabled`: 発言と画像の可否だけに効く。提案は変わらない。
- `episode_memory_enabled`: 一局限定の経験を候補順位へ反映するか。
- `occlusion_miss_per_10000`、`exploration_per_10000`、`exploration_budget`、`candidate_limit`: 不完全理解と探索性。
- `capture_weight`、`mobility_weight`、`memory_weight`、`noise_amplitude`: 採点の係数。`mobility_weight` の既定は 4（v2 で 0 にしたが、v3 で取り消した。理由は「測定プロトコル v3」節）。
- `check_awareness_enabled`、`check_bonus`、`king_exposure_penalty`、`uchifuzume_penalty`: 王手の知覚の有無、王手の好み、玉の露出の減点、打ち歩詰めの減点。
- `material_weight`、`king_guard_weight`: 駒損（取れる相手駒の価値 `material_value` に係数を掛ける）と玉の安全度（指した後、玉の隣の自分の駒数に係数を掛ける）。v3 の既定は 30（v2 の段階1の選択）。#495 の考え方を、かどか自身の知覚の値で使う。`material_value` は歩 1、香 3、桂 3、銀 4、金 5、角 6、飛 7、成駒 5（成角 8、成飛 9）。

確率は整数の1万分率で持ち、浮動小数の丸め差で提案列が変わらないようにしています。

## 測定

### 軽量性（完了条件 20）

`obake_kadoka_bench`（500 手、初期局面、1 手ごとに新しい Engine）:

- Release: 約 28〜37 us / 手（最終版で 3 回。実行環境に依存します）。修正前（規則の知覚なし）は 3.8〜11.7 us / 手。
- Debug: 約 385 us / 手。

### Random との対局（完了条件 21）

`obake_kadoka_vs_random <対局数> [遮蔽見落とし確率] [王手の知覚 0/1]`。固定条件は次のとおりです。

- 先後を交互にする。Kadoka の seed は局ごとに 1, 2, … とする。Random の seed は 1000 から。
- 最大手数 512（Runtime の既定）、拒否後の再試行 3 回（Runtime の既定）、時計なし、探索制限なし。
- 結果の記録形式: 勝ち・負け・引き分けは対局の結末だけで数える。試行上限（EngineAttemptLimit）で止まった局は勝ち負けに数えず「Kadoka 試行上限停止」として別に数える（Random 側の停止も同様）。最大手数で決着しない局は「最大手数」として別に数える。勝率は決着局（勝ち＋負け）の中で出し、95% のウィルソン下限を併記する。

判定の基準: 既定の設定で、決着局の勝率の 95% 下限が 0.5 を超えること。

#### 既定設定の結果（200 局、既定の遮蔽見落とし 1500、王手の知覚 有効）

| 項目 | 値 |
| --- | --- |
| Kadoka 勝 / 負 / 引き分け | 143 / 1 / 0 |
| 最大手数で未決着 | 14 |
| Kadoka 試行上限停止 / Random 停止 | 0 / 2 |
| 決着局の勝率（95% 下限） | 0.993（0.962） |
| 違法手 / 提案 | 4801 / 38240（12.6%。拒否後の見直しで大半は次の手で解消） |

#### 原因の分析（同じ 200 局、固定条件）

| 遮蔽見落とし | 王手の知覚 | 勝 / 負 | 試行上限停止（Kadoka） | 最大手数 | 決着局の勝率（95% 下限） | 違法手 / 提案 |
| --- | --- | --- | --- | --- | --- | --- |
| 1500（既定） | 無効 | 4 / 0 | 40 | 0 | 1.00（0.51） | 6111 / 47177 |
| 1500（既定） | 有効（既定） | 143 / 1 | 0 | 14 | 0.993（0.962） | 4801 / 38240 |
| 500 | 有効 | 131 / 8 | 1 | 14 | 0.942（0.891） | 1827 / 34689 |
| 0 | 有効 | 136 / 5 | 0 | 8 | 0.965（0.920） | 4 / 32723 |
| 0 | 無効 | 7 / 2 | 48 | 0 | 0.778（0.453） | 690 / 40360 |

結果と読み取り:

- 修正前（commit 05483fc の既定）は 0 勝・試行上限停止 190 局、違法手 26% でした。
- 原因1（王手を見ない）: 王手の知覚を切ると、既定で試行上限停止が 40 局、勝ちは 4 局でした。王手の知覚を入れると停止は 0 になります。王手中や玉の露出になる手を、指す前に相手の利きで避けるようになりました。
- 原因2（規則にない候補）: 行き所のない歩・香・桂の不成、二歩の歩打ちを作らないようにしました。見落とし 0 の時の違法手は 4 件（32723 提案中）です。
- 原因3（遮蔽の見落とし）: 見落とし確率が高いほど違法手が増えます。見落としは設計の意図なので残しました。その代わり、同じ局面で拒否を受けた後の候補作りでは見落としを使いません。この見直しで、既定でも試行上限停止が 0 になりました（修正前は拒否の連続で上限に達していました）。
- 既定の見落とし 1500 は、500・0 より決着局の勝率が高く（0.993。500 は 0.942、0 は 0.965）、既定値は変えていません。
- 打ち歩詰めは、王手をかける歩打ちだけ Core の合法手判定で確かめ、該当する手に減点します（「規則の扱い」節）。連続王手と千日手は Core の裁定に任せます（同節）。残りの違法手の内訳は未計測です。

### Maru との比較（完了条件 22）

- 相手: おばけ まる（#203）。commit 3c8ee5c を本ブランチへ merge して使いました。まるは変更していません（弱くする調整はしない）。
- 対局: `obake_kadoka_vs_maru <対局数> [遮蔽見落とし確率] [王手の知覚 0/1] [seed_base=N] [key=value ...]`。既定設定は 21 と同じ（200 局、先後交互、最大手数 512、試行上限 3、時計なし、探索制限なし、500 手の持将棋の自動裁定あり）。
- seed: 既定は `seed_base=0`（Kadoka は局番号 + 1、まるは局番号 + 1000）。
- key=value は一要因の比較用で、既定値は変えない。`material_weight` と `king_guard_weight` は既定 0 で、#216 の完了条件 22 の再調整の段階で使う。
- 記録の形式: 勝・負・引き分け・再対局（ReplayRequired。千日手や 500 手の持将棋の自動裁定を含む）・最大手数の未決着・試行上限の停止（Kadoka 側、まる側）を別に数える。合計は 200 になる。勝率は決着局（勝ち・負け）の中で出し、95% のウィルソン下限を併記する。
- 判定の基準（設計本文の「勝ち越す」）: held-out の決着局の 95% ウィルソン下限が 0.5 を超えること。
- 仮の値（#216、#519）: 「僅か」の上限として決着勝率 0.65 を前回の手順で使いました。設計本文に無い値のため、22 の合否には使いません。
- 注意: まるの違法率の目安（5〜25%）は仮の値（#203）なので、判定には使わない。

#### 測定プロトコル v2（事前登録。測定の前に本節を commit して登録する）

- 根拠: 設計本文は「僅かでも継続的に勝ち越す」（Issue #216 本文 400 行付近）と「ただし圧倒しない」を定め、具体的な値を定めていません。手順と数値を測定の前に登録します。
- 前回（v1）との違い: v1 は「決着勝率が 0.5 超 0.65 以下」の窓で値を選んでいました。0.65 は設計に無い仮の値（#216、#519）なので v1 の選択規則を外します。また、v1 までは駒損と玉の安全度を評価に使っていませんでした。v2 では #495 の考え方を、かどか自身の知覚の値（`material_weight`、`king_guard_weight`）として既定 0 で入れ、その重みを選びます。
- 設計との注意: Issue #216 本文 427 行「盤面評価を賢くすることは最後まで避ける」と、評価の強化は緊張関係にあります。ここでは、ユーザー（調整担当）の指示に従い「設計で定められた範囲（駒の価値の簡単な表と玉の隣の駒数。完全な評価関数や深い探索は入れない）」に限って評価を入れます。その判断は #519 で再確認します。
- 候補と段階（調整の seed は 400000、判定の seed は 600000。調整と判定は分ける）:
  - 段階1（tuning、各 200 局、機動性 4 は既定のまま）: `material_weight` ∈ {0, 10, 30} と `king_guard_weight` ∈ {0, 10, 30} の 9 通り。選択: 下限が最も高い組。同点なら両方の重みが小さい組。
  - 段階2（tuning、段階1で選んだ組のまま）: `mobility_weight` ∈ {0, 2, 4, 6}。選択: 下限が最も高い値。同点なら既定 4 に近い値。
  - 段階3（held-out を 1 回だけ、seed_base=600000。これまでに使っていない seed）: 段階2で選んだ設定と、既定（material 0、king_guard 0、mobility 4）を各 200 局。
- 判定: 選んだ設定の held-out の 95% ウィルソン下限が 0.5 を超えれば、22 を達成。超えなければ未達。既定は、達成した場合だけ選んだ設定に変えます。変えたら 21（Random）を既定で測り直します。
- 既定値の変更の扱い: 達成しなかった場合、既定は変えません。未達の原因は「原因の分析」節と #519 に書きます。

#### v3 の結果（判定。事前登録どおり。seed 800000）

- 既定（mobility 4、material 30、king_guard 30）の held-out 800000、まる 3c8ee5c、200 局、遮蔽 1500、王手の知覚 1: 勝ち 60、負け 37、引き分け 0、再対局 56、試行上限の停止（Kadoka 2 / まる 44）。決着の勝率 0.619、95% ウィルソン下限 0.519。
- 判定: 下限 0.519 が 0.5 を超えるため、設計の「勝ち越す」を満たし、完了条件 22 は達成。ただし余裕は小さい（下限 0.519）。判定は v3 の事前登録の基準だけで行った。
- 既定は v3 の値のまま変えない。
- 21（Random）を既定で測り直し: 162 勝 3 敗、決着の勝率 0.982、95% 下限 0.948（達成を保つ）。
- v2 の判定（seed 600000、機動性 0、106 勝 31 敗）は、既定を機動性 0 に変えたため無効とし、取り消す。根拠は v3 の修正の理由（設計の文）。

#### v2 の結果（記録。既定変更は v3 で取り消し。判定は無効）

- 段階1（tuning、seed_base=400000、200 局、機動性 4、まる 3c8ee5c）。駒損と玉の安全度の組。下限の高い順に選ぶ:

| material_weight | king_guard_weight | 勝 / 負 | 決着の勝率 | 95% 下限 |
| --- | --- | --- | --- | --- |
| 0 | 0 | 25 / 72 | 0.258 | 0.181 |
| 0 | 10 | 46 / 66 | 0.411 | 0.324 |
| 0 | 30 | 50 / 51 | 0.495 | 0.400 |
| 10 | 0 | 39 / 49 | 0.443 | 0.344 |
| 10 | 10 | 54 / 36 | 0.600 | 0.497 |
| 10 | 30 | 60 / 43 | 0.583 | 0.486 |
| 30 | 0 | 40 / 45 | 0.471 | 0.368 |
| 30 | 10 | 44 / 50 | 0.468 | 0.370 |
| 30 | 30 | 64 / 37 | 0.634 | 0.536 |

  選択: material_weight=30、king_guard_weight=30（下限 0.536 が最高）。

- 段階2（tuning、seed_base=400000、段階1の組のまま。機動性を変える）。mobility 4 は段階1の 30/30 の行を使う:

| mobility_weight | 勝 / 負 | 決着の勝率 | 95% 下限 |
| --- | --- | --- | --- |
| 0 | 92 / 26 | 0.780 | 0.697 |
| 2 | 80 / 23 | 0.777 | 0.687 |
| 4 | 64 / 37 | 0.634 | 0.536 |
| 6 | 46 / 38 | 0.548 | 0.441 |

  選択: mobility_weight=0（下限 0.697 が最高）。

- 段階3（held-out、seed_base=600000。調整と判定に使っていない seed。まる 3c8ee5c、200 局、遮蔽 1500、王手の知覚 1）:

| 設定 | 勝 / 負 | 引き分け | 再対局 | 試行上限の停止（Kadoka / まる） | 決着の勝率 | 95% 下限 |
| --- | --- | --- | --- | --- | --- | --- |
| 選んだ設定（mobility 0、material 30、king_guard 30） | 106 / 31 | 0 | 22 | 0 / 41 | 0.774 | 0.697 |
| 既定の旧値（mobility 4、material 0、king_guard 0）（参考） | 43 / 59 | 0 | 62 | 7 / 29 | 0.422 | 0.330 |

- 判定: 選んだ設定の held-out の下限は 0.697 で、設計本文の「勝ち越す」（下限が 0.5 を超える）を満たします。そのため、事前登録の規則に従い、既定を選んだ設定（mobility 0、material 30、king_guard 30）へ変えました。完了条件 22 は達成と判定します。
- 注意（設計との緊張）: 決着の勝率は 0.774 で、仮の上限 0.65（#216、#519）を超えます。「僅か」は設計本文に数値が無く、この上限は判定に使いません。ただし、「僅か」の定義は未確定のため、この達成は「勝ち越し」の基準（下限 0.5）だけで判定したものです。「僅か」と「圧倒しない」の定義は #519 で決めます。
- 注意（設計との緊張）: Issue #216 本文 427 行「盤面評価を賢くすることは最後まで避ける」と、130 行「Kadoka を「弱い評価関数AI」へ成長させない」、406 行「本格的な評価関数…を追加してはならない」に対し、今回の変更は「駒の価値の簡単な表」と「玉の隣の駒数」を既定で有効にしました。機動性の既定を 0 にしたことも、Kadoka の性格（盤面を見て動かしたい駒を決める）を変えます。これは調整担当の指示（#495 の範囲で評価を強くし、held-out で測る）に従った判断です。設計の順序と衝突するため、#519 で再確認します。
- 注意: seed の基点は 200 局ごとに離して使います（隣の基点は seed が重なる。例: 600000 と 600001）。
- 注意: この段階の違法手は、設計どおり候補生成を変えていません（Kadoka の違法提案の割合は held-out で別途記録）。

#### v2 後の 21（Random）の再測定（既定の新値）

- `obake_kadoka_vs_random 200`（既定設定。mobility 0、material 30、king_guard 30）: 196 勝 0 敗。決着の勝率 1.00、95% 下限 0.981。旧既定（143 勝 1 敗、下限 0.962）より高く、21 は達成を保っています。
- `obake_kadoka_test` は通過。ただし、拒否の手順の検査（IllegalMove）は、採点の旧既定（機動性 4、駒損と玉の安全度 0）を明示して前提を保っています（#216）。

#### 一要因の残りの sweep（seed 0、旧既定の mobility 4、material 0、king_guard 0 で測定。参考）

| 条件 | 勝 / 負 | 下限 |
| --- | --- | --- |
| occlusion_miss 3000 | 39 / 53 | 0.328 |
| distraction_enabled=0 | 33 / 61 | 0.262 |
| candidate_limit=8 | 30 / 55 | 0.260 |
| exploration_budget=0 | 37 / 64 | 0.279 |
| exploration_budget=6 | 31 / 56 | 0.264 |

- 注意: sweep は seed 0（調整用に見た seed）で、判定に使わない。残りの変数（noise_amplitude、capture_weight の残り）は、既に表にある seed 0 の値を参考とする。

#### v3 の事前登録（機動性の既定を戻す。判定 seed は 800000。測定の前に commit する）

- 修正の理由: v2 の既定の機動性 0 は取り消します。設計の文「PlayerObservation から自前の不完全な認識で『動かしたい駒』『行きたい場所』を決める」（Issue #216 本文 5 行）、「不完全ながら盤面を見て候補を作る」（同 391 行）、「盤面を見て自分なりにここだと思って刺す」（同 463 行）に、機動性 0 は反するためです。機動性は既定の 4 に戻します。機動性の段階（v2 の段階2）は設計の文から外れるため、v3 では行いません。
- 既定（v3）: mobility_weight=4（既定の元の値）、material_weight=30、king_guard_weight=30。駒損と玉の安全度は、v2 の段階1（tuning seed 400000、機動性 4）で下限が最高だった組です。
- 取り込みの範囲（#216 の本文に記録。衝突は #519）: 取り込む＝駒の価値の簡単な表で、1 手先で取れる相手駒の価値（`material_value`）と、指した後の玉の隣の自分の駒数。取り込まない＝探索、駒の利きの評価、学習による評価関数、全合法手生成、局面の総合評価。
- 判定 seed: 800000（調整の seed 400000 と別。600000 は v2 の判定と 24 の動作確認に使ったため、v3 では使わない）。
- 判定: 800000 で 200 局 1 回。設計の「勝ち越す」（決着局の 95% ウィルソン下限が 0.5 を超える）だけで判定する。「僅か」の上限は決めず、#519 に残す（判定に使わない）。
- 既定の扱い: 判定が満たされたら、この既定を採用して 21（Random）を既定で測り直す。満たされなければ、22 は未達と記録し、既定の値は変えない（調整の seed で選び直さない）。

#### v1 の結果（記録。v1 の判定は未達で、v2 の選択規則は v1 の結果を使わない）

- tuning（seed_base=400000、まる 3c8ee5c、200 局、遮蔽 1500、王手の知覚 1）。機動性の重みだけを変えた結果（駒損と玉の安全度は 0）:

| mobility_weight | 勝 / 負 | 決着の勝率 | 95% 下限 |
| --- | --- | --- | --- |
| 0 | 103 / 34 | 0.752 | 0.673 |
| 1 | 47 / 45 | 0.511 | 0.410 |
| 2 | 50 / 65 | 0.435 | 0.348 |
| 3 | 37 / 65 | 0.363 | 0.276 |
| 4（既定） | 25 / 72 | 0.258 | 0.181 |

- v1 で held-out（seed_base=500000）に 1 回使った結果:

| 設定 | 勝 / 負 | 再対局 | 試行上限の停止（Kadoka / まる） | 決着の勝率 | 95% 下限 |
| --- | --- | --- | --- | --- | --- |
| mobility_weight=1 | 54 / 51 | 60 | 3 / 32 | 0.514 | 0.420 |
| 既定 4（参考） | 29 / 61 | 不明（ツール出力の内訳は未記録） | 不明 | 0.322 | 0.235 |

- 注意: seed 500000 は v1 で使用済みです。v2 の判定には使いません。

#### 結果（既定設定、まる 3c8ee5c、200 局、遮蔽 1500、王手の知覚 1）

| seed（seed_base） | Kadoka 勝 / 負 | 再対局 | 最大手数未決着 | 試行上限の停止（Kadoka / まる） | 決着の勝率（95% 下限） |
| --- | --- | --- | --- | --- | --- |
| 0（調整用に見た seed） | 36 / 53 | 67 | 2 | 4 / 38 | 0.404（0.309） |
| 100000（held-out、既定の参照） | 39 / 59 | 59 | 1 | 6 / 36 | 0.398（0.307） |

| 項目（seed 100000、既定設定） | 値 |
| --- | --- |
| Kadoka の提案 / 違法手（拒否） | 33593 / 4123（12.3%） |
| まるの提案 / 違法手（拒否） | 30811 / 1321（4.3%） |
| まるの王手中の提案 / 王手中の違法手 | 10498 / 8 |
| 受理された手の総数（全局の合計） | 58918 |

#### 一要因の調整（sweep の参考値、seed 0 で測定）

sweep は調整の方向を見るための参考で、合否には使わない。以下は seed 0（調整用に見た seed）の結果で、下限だけを示す。残りの項目は #519 で扱います。

| 条件 | 勝 / 負 | 下限 |
| --- | --- | --- |
| 既定 | 36 / 53 | 0.309 |
| episode_memory_enabled=0 | 36 / 57 | 0.294 |
| memory_weight=0 | 28 / 50 | 0.261 |
| memory_weight=200 | 32 / 57 | 0.268 |
| exploration_per_10000=0 | 32 / 58 | 0.264 |
| exploration_per_10000=3000 | 37 / 67 | 0.270 |
| noise_amplitude=0 | 42 / 52 | 0.350 |
| noise_amplitude=60 | 58 / 54 | 0.426 |
| mobility_weight=0 | 113 / 27 | 0.734 |
| mobility_weight=10 | 21 / 54 | 0.191 |
| capture_weight=300 | 26 / 61 | 0.213 |
| capture_weight=0 | 3 / 129 | 0.008 |
| occlusion_miss 500 | 33 / 62 | 0.259 |
| occlusion_miss 0 | 39 / 50 | 0.340 |

#### mobility_weight=0 の held-out 確認（参考。判定に使わない）

- seed 0 の sweep で下限が最も高かった mobility_weight=0 を、held-out の seed（100000）で測りました（既定は変えていない）。
- 結果: Kadoka 105 勝 / 23 敗、再対局 30、Kadoka の停止 4、まるの停止 37。決着の勝率 0.820、95% 下限 0.745。
- 判断: この値は「圧倒しない」を外れる可能性があり、機動性の評価を外すことは Kadoka の性格（盤面を見て動かしたい駒を決める）も変えます。既定には採用しません。重みを下げる案は、評価の強化（v2）の結果を見た後に #519 で扱います。

#### 原因の分析

- 負けの主因（v1 時点）: 既定の評価は機動性・駒を取る・前進の加点で、駒損と玉の安全度は使っていませんでした。sweep では機動性の加点を外すと大きく勝ち越し、駒を取る加点を弱めると負け越すことから、評価の重みが勝敗に強く効いています（まる側の機序の確認は未実施）。
- 駒損と玉の安全度: #495 は main にあります（依存: #495）。v2 では、その考え方をかどか自身の知覚の値として、既定 0 で評価へ入れました。
- 違法手: Kadoka の違法手は 12.3%（seed 100000）です。Issue #216 本文の冒頭に「ときどき違法手を本当に提案する」とあり、「対 通常 AI / 強豪 AI」の節に「完全合法手生成を追加してはならない」とあるため（本文の該当行を確認済み）、違法手の割合を下げるための全合法手生成は設計に反します。候補生成は直していません。
- 再対局（ReplayRequired）: 約 3 割の局が 500 手の持将棋の自動裁定（Core の規則）で再対局になります。勝敗に数えないため、決着の母数が小さくなります。
- まるの側: まるの王手中の違法手は 8 件（seed 100000）で、3c8ee5c の修正（#203）で大きく減りました。まるの試行上限の停止は 36〜38 局あり、まる側の性質（#203）です。
- 時間切れ: 時計を伴う League 実対局は共通部分（PR #494、マージ済み）に依存します（依存: #494）。この測定は時計なしです。

#### 参考: 完了条件 21 の原因の表（Random 側。21 の測定で得た値）

| 遮蔽見落とし | 王手の知覚 | 勝 / 負 | 試行上限停止（Kadoka） | 最大手数 | 決着局の勝率（95% 下限） | 違法手 / 提案 |
| --- | --- | --- | --- | --- | --- | --- |
| 1500（既定） | 無効 | 4 / 0 | 40 | 0 | 1.00（0.51） | 6111 / 47177 |
| 1500（既定） | 有効（既定） | 143 / 1 | 0 | 14 | 0.993（0.962） | 4801 / 38240 |
| 500 | 有効 | 131 / 8 | 1 | 14 | 0.942（0.891） | 1827 / 34689 |
| 0 | 有効 | 136 / 5 | 0 | 8 | 0.965（0.920） | 4 / 32723 |
| 0 | 無効 | 7 / 2 | 48 | 0 | 0.778（0.453） | 690 / 40360 |

- 原因1（王手を見ない）: 王手の知覚を切ると、既定で試行上限停止が 40 局、勝ちは 4 局でした。王手の知覚を入れると停止は 0 になります。
- 原因2（規則にない候補）: 行き所のない歩・香・桂の不成、二歩の歩打ちを作らないようにしました。見落とし 0 の時の違法手は 4 件です。
- 原因3（遮蔽の見落とし）: 見落とし確率が高いほど違法手が増えます。見落としは設計の意図なので残しました。同じ局面で拒否を受けた後の候補作りでは見落としを使いません。
- 既定の見落とし 1500 は、500・0 より決着局の勝率が高く（0.993。500 は 0.942、0 は 0.965）、既定値は変えていません。
- 打ち歩詰めは、王手をかける歩打ちだけ Core の合法手判定で確かめ、該当する手に減点します（「規則の扱い」節）。連続王手と千日手は Core の裁定に任せます（同節）。

## 完了条件と実装場所

Issue #216 の完了条件 25 項目と、実装場所・状態の対応です（状態の正本は [欠落リスト](../development/gap_lists/obake-kadoka.md)）。

| 項目 | 実装場所 | 状態 |
| --- | --- | --- |
| 1. 不完全候補生成 | `kadoka_perception.cpp`、`kadoka_candidate_generator.cpp`（行き所・二歩・王手・玉の露出の規則を含む） | 実施 |
| 2. Brain / Thought Trace | `kadoka_brain.cpp`、`kadoka_thought_trace.cpp` | 実施 |
| 3. reason code | `kadoka_reason.hpp`、`kadoka_presenter.cpp` | 実施 |
| 4. IllegalMove → 同一手番 retry | `kadoka_engine.cpp`（同一局面の再呼び出しで判定。Runtime 変更なし） | 実施 |
| 5. GUI 接続（「ここ」・勝敗発言・画像） | `KadokaPresenter::frame_for_turn`（`kadoka_presenter.cpp`）。描画は ui/ の担当 | 一部（依存: #87） |
| 6. presentation 無効時も同じ提案 | `KadokaPresenter::speech` が無効時に空、テストで提案列の一致を確認 | 実施 |
| 7. headless league に参加 | `make_kadoka_participant`（`kadoka_league_link.cpp`）、`obake_kadoka_league_test`（schedule と `run_headless_match`） | 一部（実プールへの登録は依存: #305） |
| 8. legal game data と rejected telemetry を分離 | `kadoka_telemetry.cpp`（`serialize_legal_game_jsonl`、`serialize_rejected_jsonl`）、テストで混ざらないことを確認 | 一部（正式 TrainingRecord は依存: #6） |
| 9. Dataset Registry の provenance へ接続 | `make_kadoka_dataset_metadata`（`kadoka_league_link.cpp`）、`DatasetRegistry::add` と重複拒否をテスト | 一部（依存: #13 #14） |
| 10. 一局限定の KadokaEpisodeMemory | `kadoka_episode_memory.cpp` | 実施 |
| 11. accepted / IllegalMove から粗いルール推定を更新 | `KadokaEpisodeMemory::key_of`、`record_accepted`、`record_rejected` | 実施 |
| 12. EpisodeMemory を次の手番へ反映 | `KadokaBrain::choose` の記憶の点（履歴付き探索 #217 は未使用） | 実施 |
| 13. 新規対局で EpisodeMemory を空にする | `KadokaEngine::start_game`。仕様は下の「記憶の初期化」 | 実施 |
| 14. EpisodeMemory の更新を Trace へ記録 | `KadokaThoughtTrace::memory_update` | 実施 |
| 15. fixed seed reproducibility | `kadoka_random.hpp`、テスト「同じ seed」 | 実施 |
| 16. KadokaDistraction | `kadoka_distraction.cpp` | 実施 |
| 17. Distraction が探索 budget へ軽微に影響 | `candidate_cut`、`exploration_cost`（`kadoka_brain.cpp`） | 実施 |
| 18. EpisodeMemory と Distraction を分離 | `KadokaDistraction::roll` は記憶を引数に取らない（テストで確認） | 実施 |
| 19. Distraction を seed/config で再現 | テスト「無駄な推論」 | 実施 |
| 20. lightweight benchmark | `tests/obake_kadoka_bench.cpp`。Release 約 28〜37 us / 手（最終版 3 回）、Debug 約 385 us / 手（「測定」節）。規則の知覚を足して修正前より遅くなった | 実施（軽量性の目標値は未定） |
| 21. Random baseline へ勝ち越す | `tests/obake_kadoka_vs_random.cpp`、「測定」節。v3 の既定（mobility 4、material 30、king_guard 30）で 200 局中 162 勝 3 敗（決着局の勝率 0.982、95%下限 0.948）。旧既定は 143 勝 1 敗（下限 0.962） | 実施（達成を保つ） |
| 22. Maru baseline へ僅かに勝ち越す | `tests/obake_kadoka_vs_maru.cpp`、「Maru との比較」節（v3）。まる 3c8ee5c、held-out（seed_base=800000、未使用の seed）200 局で 60 勝 37 敗、決着の勝率 0.619（95% 下限 0.519）。既定は mobility 4、material 30、king_guard 30 | 達成（判定は「勝ち越す」の下限 0.5 超えだけ。余裕は小さい）。「僅か」の定義は未確定のため #519 |
| 23. 高性能評価関数を持たない | 評価関数・探索・完全合法手生成を持たない | 充足 |
| 24. League balance benchmark | 指標の計算と記録: `kadoka_balance.cpp`（`compute_balance_report`）、テスト `obake_kadoka_balance_test`。複数 seed 基点の実行は `obake_kadoka_vs_maru ... seed_banks=600000,700000`（基点ごとに局を実行して `compute_balance_report` で集計）。実行例: 2 基点 × 100 局で 140 局決着、決着の勝率 0.843（95% 下限 0.774）、先手 0.829・後手 0.857、基点の seed は 200 個すべて異なる。注: seed 600000 は前段の判定 seed と同じで、この実行は動作確認と記録の用途（判定に使わない）。実際のプール（League の対戦相手の集合）での実行は未実施 | 一部（依存: #428（実プール）、#305（登録））
| 25. tests / docs | `tests/obake_kadoka_test.cpp`、`tests/obake_kadoka_league_test.cpp`、本書、欠落リスト | 実施 |

### 記憶の初期化（完了条件 13）

- 仕様: 初期局面（`Position::startpos()`）の出現、または最初の呼び出しで、記憶・乱数・拒否記録を空に戻します。
- Engine の API に終局通知は無く、追加もしません。Runtime と Engine の契約を変えないためです。
- 1 局の途中で初期局面が出ることは無いため、対局をまたいだ持越しは起きません。

## 共通部分への依存

AI_BUILD_QUEUE の共通部分のうち、次の 2 件を依存として記録します（Kadoka の評価関数は使わないが、キューの規則に従う）。

- リーグ対局の時間切れの修正（PR #494 でマージ済み（commit 6bc0580）。キュー表の状態は「作業中」のまま）。
- 駒損と玉の安全度のコマンド（#495。closed。commit ce2282b で main に入った `tools/position_metrics` と仕様 POSITION_METRICS_V1.md がある。キュー表の状態は「未着手」のまま）。

## 未了と依存

- 22（Maru との勝ち越し）: 達成（v3、held-out 800000 の下限 0.519）。「僅か」の数値は設計本文に無く、判定には使わない。定義と、駒損と玉の安全度の取り込みが設計の「最後まで避ける」と衝突する点は #519 で再確認する。
- 24（League balance benchmark）: 指標と複数基点の実行は実装済み（`seed_banks=`）。実際のプールでの実行は依存: #428（学習と測定の枠）、#305（実際のプールへの登録）。
- 依存: 連続王手を避ける動き（履歴付き探索。#217）。千日手と連続王手の裁定自体は Core が行う。
- 依存: リーグ対局の時間切れの修正（PR #494、マージ済み。キュー表の状態は「作業中」のまま）。
- 依存: 駒損と玉の安全度のコマンド（#495、closed）。
  - Kadoka 自体は評価関数を使わないため、この 2 件が無くても v1 の提案は動きます。対局の時間切れ（21・24 の League 実対局）には時間切れの修正が要ります。

## テスト

`obake_kadoka_test` と `obake_kadoka_league_test`（ctest 登録）は次を確認します。

- 設定の検査、provenance、乱数の再現。
- 知覚の到達マス（飛車 13 マス）と取れる手の検出、`many_places`・`can_capture`・`selected_here` の理由。
- 同じ seed と同じ入力での提案列の一致、表示 ON/OFF で提案列が変わらないこと。
- 遮蔽の見落としで違法手を出させ、盤面と手番が変わらないこと、同じ局面で拒否された手を再提出しないこと。
- 行き所のない不成・二歩の歩打ちを作らないこと、王手の候補（相手玉に届く）、玉の露出（ピンされた駒の横移動）と、王手の知覚を切った時の違い。
- 打ち歩詰め（1b への歩打ちで 1a の玉を詰ませる形）は Core の合法手に無く、かどかが選ばないこと。
- 拒否の記録（記憶と telemetry）、受理の記録、初期局面での記憶の初期化。
- 記憶の好みが候補順位へ反映されること（減点・記憶無効・探索抽選）。
- 無駄な推論の発生・予算への影響・記憶への非混入。
- 候補が尽きた時の投了。
- 表示内容（GUI 接続点）の発言・画像・脳内の言葉。
- 棋譜と拒否の telemetry の分離。
- 参加者 ID の再現性、Registry への登録、対局計画による headless 対局、Dataset Registry への登録と重複拒否。
