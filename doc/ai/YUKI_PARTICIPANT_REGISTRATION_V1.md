# ユキムラ AI Pool / League 登録 v1

- 状態: v1（登録の受け口と検証。実重み・League 実対局は未接続）
- 最終確認日: 2026-12-28
- 関連: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[Kadoka Best構成manifest v1](KADOKA_BEST_MANIFEST_V1.md)、Issue #517（親 #305）、[公式 AI とプリセット](../../official/README.md)

## 目的

雪の村の死神ユキムラ（#305）を、共通の競技個体 Registry へ登録するための受け口を定めます。登録記録（重みの sha256 と各設定 hash）から競技個体を作り、Registry に登録し、保存して復元できることを確かめます。

## 要約

- `YukiPoolEntry` は、公式ユキムラの重みの sha256 と、探索・orchestrator・時間制御の各設定 hash を持ちます。
- `make_yuki_participant()` は登録記録を検証し、`kind=experimental`、`family=yuki`、`layer=full`、`model_id=official.yuki` の個体を作ります。`model_version` は重みの sha256 から決まるため、登録記録から重みの版を再現できます。
- `register_yuki_participant()` は個体を `ParticipantRegistry` に登録します。同じ ID の重複は拒否します。
- 実重み、`yuki_pool.py`、League 用の yuki CLI は main に無いため、この v1 では接続していません（後述）。

## 範囲と対象外

範囲は、登録記録の形式・検証・個体化・Registry 登録と、その保存復元のテストです。

対象外は次のとおりです。

- 学習済み重みの作成と、教師データの準備。
- 重みファイルの sha256 の計算は `tools/yuki_pool/yuki_pool.py` が行います（登録記録を標準出力へ書く CLI。`official/yuki/pool_registry.json` への書込みは仕様不足のため未実装）。
- `official/yuki/pool_registry.json` への実エントリの登録。
- League の USI 対局の実行と、レーティングの記録。
- 同一 compute の A/B 判定。

## 登録記録の形式

| フィールド                      | 内容                           | 検証                                    |
| -------------------------- | ---------------------------- | ------------------------------------- |
| `weight_sha256`            | 重みファイルの `sha256:<64桁小文字hex>` | 接頭辞と hex 形式                           |
| `search_config_hash`       | 探索設定の config hash            | `sha256:` + 小文字 hex 64桁（Registry の規則） |
| `orchestrator_config_hash` | orchestrator 設定の config hash | 同上                                    |
| `time_control_config_hash` | 時間制御設定の config hash          | 同上                                    |

`model_version` は `weight_sha256` の接頭辞 `sha256:` を `sha256-` に置き換えた値です。Registry の ASCII token は `:` を許さないため、この変換を使います。

## 接続の仮定（依存先の未接続部分）

依存先が main に無い部分は、次の仮定で接続します。依存先が入った時に、この仮定と一致するかを確かめます。

1. `tools/yuki_pool/yuki_pool.py` は、重みファイルの sha256 を計算し、この登録記録の形式で JSON を作ります。`official/yuki/pool_registry.json` への書込みは、ファイル構造の仕様が決まった後に行います。
1. 学習済み重みは、#305 の完了条件（強さ・教師方針）を満たした後に作られます。その時点の重みの sha256 が `weight_sha256` に入ります。
1. League の USI 対局（`kadoka_yuki_cli usi`、未実装）は、登録された個体の `ID` で対局を識別し、League の個体として保存・復元します。
1. 登録の受け口は `ParticipantRegistry` のみに依存し、League の対局予定・Rating には依存しません（Registry の責務に従います）。

## 項目ごとの状態（Issue #517）

| 項目                                                           | 状態            | 理由                                                                                                                                                                          |
| ------------------------------------------------------------ | ------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 公式として登録できる強さの学習済み重みを作る                                       | 未実装           | 学習と教師データが必要で、GPU の学習を伴うため、この作業の範囲外です。                                                                                                                                       |
| `yuki_pool.py` で `pool_registry.json` へ実エントリを登録する            | 一部実装          | `tools/yuki_pool/yuki_pool.py` は登録記録（sha256 と 3 つの config hash、model_version）を JSON で作れます。実重みが無いため実エントリは作らず、`pool_registry.json` の構造は案 B（配列）に決めました（後述）。実エントリが無いため書込みは未実装です。 |
| `make_yuki_participant` の個体を ParticipantRegistry へ登録し保存・復元する | 実装済み（受け口とテスト） | 本 v1 の `make_yuki_participant`、`register_yuki_participant`、テスト `kadoka_yuki_participant_test` で確認します。                                                                       |
| `kadoka_yuki_cli usi` を使った League の USI 対局                   | 未実装           | CLI が main に無く、重みも無いため、対局を実行できません。                                                                                                                                          |
| 同一 compute の判定で登録版が直前の採用版より強いこと                              | 未実装           | 対局結果が無いため判定できません。                                                                                                                                                           |

## 仕様不足（#517）

次の値と形式は、main にも #305・#517 の本文にも定義が無いため、この v1 では決めません。根拠の無い値は置かず、決まった時点で設計書と実装を同じ作業で更新します。

| 未定義の項目                                                                       | 必要になる作業                   | 決める場所                         |
| ---------------------------------------------------------------------------- | ------------------------- | ----------------------------- |
| `official/yuki/pool_registry.json` のファイル構造（トップレベルのキー、エントリの並び、版の扱い、追記と上書きの規則） | `yuki_pool.py` の書込み、登録の再現 | 本設計書の登録記録の節                   |
| 公式として登録できる強さの基準（対局相手、勝率や棋力の下限、教師データの量と出典）                                    | 学習済み重みの採用判定               | #305 の教師方針                    |
| `kadoka_yuki_cli usi` のコマンド引数、USI の起動手順、出力形式                                 | League の USI 対局の実行        | 本設計書の「接続の仮定（依存先の未接続部分）」       |
| 同一 compute の判定基準（局数、持ち時間、判定の統計的な基準、直前の採用版の指定方法）                              | 登録版が直前の採用版より強いことの判定       | #517 の完了条件と、同一 compute 判定の設計書 |

これらが決まるまで、`pool_registry.json` の実エントリ、League の対局記録、同一 compute の判定は作りません。

## 仕様の決定（#517）

### pool_registry.json のファイル構造

比べた案は次のとおりです。

| 案   | 内容                                                            | 利点                                          | 欠点                          |
| --- | ------------------------------------------------------------- | ------------------------------------------- | --------------------------- |
| A   | トップレベルを `model_version` をキーにした辞書にする                           | 版の検索が直接できる                                  | 登録の順序が残らず、重複の拒否を辞書の検査に頼る    |
| B   | `{"schema_version": 1, "entries": [...]}` の配列にし、登録ごとに 1 件追記する | 登録の順序が残り、追記だけで済む。重複は `model_version` で拒否できる | 版の検索は走査になる（件数は少ないため問題にならない） |
| C   | 版ごとに別ファイルにする                                                  | 差分が小さい                                      | 一覧の整合（重複・欠落）を別に検査する必要がある    |

採用は案 B です。根拠は、Registry が同じ ID の重複を拒否する方針（本設計書の検証の節）と揃い、追記専用で登録の履歴を失わないためです。各エントリは `yuki_pool.py` の登録記録（`weight_sha256`・3 つの config hash・`model_version`）と同じ 4 つのフィールドを持ちます。これにより、登録記録から `make_yuki_participant` の個体 ID と `model_version` を再現できます。

- 追記時に同じ `model_version` が既にあれば拒否します。上書きはしません。
- 件数の上限や時刻の記録は持ちません（再現性のため、入力だけで決まる内容にします）。

この決定に従う書込みは、実重みを登録する作業（依存先は下記）で実装します。実重みが無い現時点では、エントリを作らず、構造だけを決めます。

### League の USI 対局と同一 compute 判定

`kadoka_yuki_cli` の引数と同一 compute の判定基準（局数、持ち時間、統計的な閾値）は、実重みと対局データが無いと測れないため、ここでは決めません。根拠の無い値は置かず、次の Issue に依存させます。

- 依存先: #305（ユキムラ本体の学習可能な評価と強さの基準）、#244（NNUE 系の軽量評価の基盤）、#317（AI Pool / League への常設投入）、#323（League の表示と選択）、#428（League 対局からの採用判定）。

## 検証

Python の試験 `tools/yuki_pool/test_yuki_pool.py`（`python3 -I` で実行）は、sha256 の既知値、設定 hash の形式検査、model_version の作り方、登録記録の作成と CLI の終了コードを確かめます。

テスト `kadoka_yuki_participant_test`（`tests/kadoka_yuki_participant_test.cpp`）は次を確かめます。

- 有効な登録記録から、系統・層・model_id・model_version が設計どおりの個体ができること。
- 同じ登録記録から同じ ID が生成され、重みや設定を変えると別の ID になること。
- 大文字・接頭辞違いの重み hash と、不正な設定 hash が拒否されること。
- 登録と重複拒否、保存と復元（バイト列が一致すること）。

テストの重みと設定の値は合成値です。実重みの値は、`yuki_pool.py` が入った後に登録記録へ書きます。
