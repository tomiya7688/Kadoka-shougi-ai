# ユキムラ AI Pool / League 登録 v1

- 状態: v1（登録・League 記録・同一 compute 判定の道具は実装済み。実重みと実対局は未実施で、#305 の Expert 登録の口は未接続）
- 最終確認日: 2026-12-28
- 関連: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[Kadoka Best構成manifest v1](KADOKA_BEST_MANIFEST_V1.md)、Issue #517（親 #305）、[公式 AI とプリセット](../../official/README.md)

## 目的

雪の村の死神ユキムラ（#305）を、共通の競技個体 Registry へ登録するための受け口を定めます。登録記録（重みの sha256 と各設定 hash）から競技個体を作り、Registry に登録し、保存して復元できることを確かめます。

## 要約

- `YukiPoolEntry` は、公式ユキムラの重みの sha256 と、探索・orchestrator・時間制御の各設定 hash を持ちます。
- `make_yuki_participant()` は登録記録を検証し、`kind=experimental`、`family=yuki`、`layer=full`、`model_id=official.yuki` の個体を作ります。`model_version` は重みの sha256 から決まるため、登録記録から重みの版を再現できます。
- `register_yuki_participant()` は個体を `ParticipantRegistry` に登録します。同じ ID の重複は拒否します。
- `yuki_pool.py` は登録記録を `official/yuki/pool_registry.json` へ追記できます。
- `kadoka_yuki_league_record` は USI 対局の結果を League の参加者と rating へ記録します。
- `yuki_same_compute.py` は同一 compute の対局記録から、候補版の採否を判定します。
- 実重みと `kadoka_yuki_cli usi`（#305 の接続部分）は無いため、実エントリと実対局の記録はまだありません。

## 範囲と対象外

範囲は、登録記録の形式・検証・個体化・Registry 登録、`pool_registry.json` への追記と読込み、League の USI 対局結果の記録、同一 compute の判定です。

対象外は次のとおりです。

- 学習済み重みの作成と、教師データの準備（#305）。
- ユキムラの USI 実行ファイル `kadoka_yuki_cli usi`（#305 の Expert 登録の口）。
- 実重みの登録と実対局の実行。

## 登録記録の形式

| フィールド                      | 内容                           | 検証                                    |
| -------------------------- | ---------------------------- | ------------------------------------- |
| `weight_sha256`            | 重みファイルの `sha256:<64桁小文字hex>` | 接頭辞と hex 形式                           |
| `search_config_hash`       | 探索設定の config hash            | `sha256:` + 小文字 hex 64桁（Registry の規則） |
| `orchestrator_config_hash` | orchestrator 設定の config hash | 同上                                    |
| `time_control_config_hash` | 時間制御設定の config hash          | 同上                                    |

`model_version` は `weight_sha256` の接頭辞 `sha256:` を `sha256-` に置き換えた値です。Registry の ASCII token は `:` を許さないため、この変換を使います。

## `pool_registry.json`

ファイル構造は次の案を比べて決めました。

| 案   | 内容                                                 | 利点              | 欠点                |
| --- | -------------------------------------------------- | --------------- | ----------------- |
| A   | `model_version` をキーにした辞書にする                        | 版の検索が直接できる      | 登録の順序が残らない        |
| B   | `{"schema_version": 1, "entries": [...]}` の配列に追記する | 登録順（直前の採用版）が分かる | 版の検索は走査になる        |
| C   | 版ごとに別ファイルにする                                       | 差分が小さい          | 一覧の整合を別に検査する必要がある |

採用は案 B です。末尾のエントリを「直前の採用版」と定められ、追記だけで履歴を失わないためです。

- 各エントリは `weight_sha256`、3 つの config hash、`model_version`、`manifest_sha256` を持ちます。manifest はファイルの sha256 だけを記録し、中身の形式は #305 の公式 AI manifest に従います。
- 同じ `model_version` の追記は拒否し、上書きはしません。
- 2 件目以降は、`--verdict` に同一 compute の採用判定が必要です。判定の候補の重みが今回の重みで、基準の重みが直前のエントリの重みであることを確かめます。別の手作業で確かめる案は、確認漏れを防げないため退けました。
- 初回は比較する採用版が無いため、判定は不要です。
- `--registry` には `--manifest` が必須です。

```text
python3 tools/yuki_pool/yuki_pool.py <重み> --manifest <manifest> \
  --search-config-hash <hash> --orchestrator-config-hash <hash> --time-control-config-hash <hash> \
  --registry official/yuki/pool_registry.json [--verdict <判定.json>]
```

実重みが無いため、`official/yuki/pool_registry.json` はまだ作っていません。

## League の対局記録

対局は [USI 対局ランナー](../specifications/USI_MATCH_RUNNER.md) で実行し、その `games.jsonl` を `kadoka_yuki_league_record` で記録します。

```text
kadoka_yuki_league_record --pool official/yuki/pool_registry.json --candidate <model_version> \
  --opponent <model_version または個体 ID> --games <games.jsonl> --state <League の状態フォルダ>
```

記録の方法は、Python で Glicko を再実装する案と、C++ の `RatingStore` を使う取込み CLI の案を比べ、計算の正本を 1 つに保てる後者を採用しました。

- `--candidate` が対局設定のエンジン `a`、`--opponent` がエンジン `b` です。
- 状態フォルダには `participants.txt`（Registry v1）、`rating.txt`（rating store v1）、`imports.txt`（反映済みの対局記録の hash と総局数）を置きます。
- 同じ `games.jsonl` の二重反映は拒否します。
- `timeout` と `crash` は、USI 対局ランナーの規則どおり、そのエンジンの負けとして記録します。
- 同じ状態フォルダへの同時実行には対応しません。

## 同一 compute の判定

`tools/yuki_pool/yuki_same_compute.py` は、候補版をエンジン `a`、直前の採用版をエンジン `b` にした対局を判定します。

```text
python3 tools/yuki_pool/yuki_same_compute.py --config <対局設定> --games <games.jsonl> \
  --candidate-weight <hash> --baseline-weight <hash> > <判定.json>
```

- 同一 compute は、固定ノード数（`go nodes`）で、双方の `Threads` が 1、`USI_Hash` が同じことと定めます。時間指定は実行環境の負荷で計算量が変わるため、認めません。
- 最低局数は 400 局（仮値 #305。#305 の統計判定の規則）で、先後は同数にします。
- 候補の得点の 95% Wilson 区間の下限が 0.5 を超える時だけ採用します。点推定の勝ち越しだけで採用する案は、局数の偶然を除けないため退けました。
- 終了コードは、0 が採用、3 が不採用、1 が入力の不備です。
- 対局設定の例は `tools/usi_match/configs/yuki_same_compute.example.json` です。ノード数 20000 は仮値 #517 です。`<KADOKA_YUKI_CLI>` と重みの指定方法は #305 の接続部分です。
- 各エンジンの `args` には `--weights <絶対パス>` をちょうど 1 つ指定します。判定はそのファイルの sha256 を求め、`a` は候補版、`b` は直前の採用版の hash と一致する時だけ進みます。

重みの照合は次の案を比べて決めました。

| 案   | 内容                                | 利点                       | 欠点                            |
| --- | --------------------------------- | ------------------------ | ----------------------------- |
| A   | 引数の申告値だけを使う                       | 重みの指定方法に依存しない            | 別の重みで行った対局でも採用判定を作れる          |
| B   | 対局設定の `--weights` のファイルと申告値を照合する  | ランナーとエンジンを変えずに取り違えを拒否できる | 照合は判定の時点で行うため、対局後の差し替えは検出できない |
| C   | エンジンが読み込んだ重みの hash を USI の出力で申告する | 対局時の重みを記録できる             | エンジンとランナーの両方の変更が必要になる         |

採用は案 B です。指定の形は、#305 の未マージの枝 `claude/ai-yuki-work`（`be199a0`）の `kadoka_yuki_cli` が使う `--weights <重み>` に合わせます。この CLI が main に無いため、`usi --weights` での実対局は未接続です（#517）。絶対パスに限るのは、対局時と判定時の作業フォルダの違いで別のファイルを読まないためです。

## 残件

| 項目                                       | 依存                  |
| ---------------------------------------- | ------------------- |
| 公式として登録できる強さの学習済み重み                      | #305（学習と教師方針）       |
| `pool_registry.json` の実エントリ              | 上の重みと公式 AI manifest |
| `kadoka_yuki_cli usi` による実対局と rating の記録 | #305（Expert 登録の口）   |
| 実対局での同一 compute 判定                       | 上の 2 項目             |

## 検証

CTest の次の試験で確かめます。重み、設定 hash、対局エンジンは合成値と偽 USI エンジンで、実力の測定ではありません。

| 試験                             | 内容                                          |
| ------------------------------ | ------------------------------------------- |
| `kadoka_yuki_participant_test` | 個体の生成、ID の再現、不正値と重複の拒否、Registry の保存復元       |
| `yuki_pool_test`               | sha256 の既知値、hash の形式、登録記録と CLI の終了コード       |
| `kadoka_yuki_league_test`      | 登録簿の読込み、対局計画、rating の保存復元、USI 結果の反映と不正入力の拒否 |
| `yuki_league_e2e_test`         | 追記と判定の条件、偽エンジンの対局、League 記録、二重反映の拒否         |
