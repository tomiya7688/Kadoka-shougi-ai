# ユキムラ AI Pool / League 登録 v1

- 状態: v1（登録の受け口と検証。実重み・League 実対局は未接続）
- 最終確認日: 2027-01-01
- 関連: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[Kadoka Best構成manifest v1](KADOKA_BEST_MANIFEST_V1.md)、Issue #517（親 #305）、[公式 AI とプリセット](../../official/README.md)

## 目的

雪の村の死神ユキムラ（#305）を、共通の競技個体 Registry へ登録するための受け口を定めます。登録記録（重みの sha256 と各設定 hash）から競技個体を作り、Registry に登録し、保存して復元できることを確かめます。

## 要約

- `YukiPoolEntry` は、公式ユキムラの重みの sha256 と、探索・orchestrator・時間制御の各設定 hash を持ちます。
- `make_yuki_participant()` は登録記録を検証し、`kind=experimental`、`family=yuki`、`layer=full`、`model_id=official.yuki` の個体を作ります。`model_version` は重みの sha256 から決まるため、登録記録から重みの版を再現できます。
- `register_yuki_participant()` は個体を `ParticipantRegistry` に登録します。同じ ID の重複は拒否します。
- `yuki_pool.py --verify` は、登録記録が重みファイルと一致し、`model_version` を重みの sha256 から再現できるかを検査します（Issue #517）。
- 実重みと League 用の yuki CLI は未接続です。登録簿の形式と更新手順は以下に定めます。

## 範囲と対象外

範囲は、登録記録の形式・検証・個体化・Registry 登録と、その保存復元のテストです。

対象外は次のとおりです。

- 学習済み重みの作成と、教師データの準備。
- 学習済み重みと manifest の実データは、この変更では作成しません。
- 実重みを使った `official/yuki/pool_registry.json` への登録は、学習済み重みの用意後に行います。
- 登録簿の検査のうち、1 件の登録記録と重みの照合は `--verify` で対応済み。
- League の USI 対局の実行と、レーティングの記録。
- 実際の League 対局結果を使った同一 compute の A/B 判定。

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

1. `tools/yuki_pool/yuki_pool.py` は重みの SHA-256 を計算し、`--register-registry` と `--manifest` の指定時に登録簿を更新します。
2. 学習済み重みは、#305 の完了条件（強さ・教師方針）を満たした後に作られます。その時点の重みの sha256 が `weight_sha256` に入ります。
3. League の USI 対局（`kadoka_yuki_cli usi`、未実装）は、登録された個体の `ID` で対局を識別し、League の個体として保存・復元します。
4. 登録の受け口は `ParticipantRegistry` のみに依存し、League の対局予定・Rating には依存しません（Registry の責務に従います）。

## 項目ごとの状態（Issue #517）

| 項目                                                           | 状態            | 理由                                                                                                    |
| ------------------------------------------------------------ | ------------- | ----------------------------------------------------------------------------------------------------- |
| 公式として登録できる強さの学習済み重みを作る                                       | 未実装           | 学習と教師データが必要で、GPU の学習を伴うため、この作業の範囲外です。                                                                 |
| `yuki_pool.py` で `pool_registry.json` へ実エントリを登録する            | 一部実装          | 登録簿の更新と検査を実装しました。実重みと manifest を使う登録は未実施です。                                                           |
| `make_yuki_participant` の個体を ParticipantRegistry へ登録し保存・復元する | 実装済み（受け口とテスト） | 本 v1 の `make_yuki_participant`、`register_yuki_participant`、テスト `kadoka_yuki_participant_test` で確認します。 |
| `kadoka_yuki_cli usi` を使った League の USI 対局                   | 未実装           | 依存: League 用 yuki CLI（main に無い）と学習済み重み。対局を実行できません。                                                    |
| 同一 compute の判定で登録版が直前の採用版より強いこと                              | 一部実装          | 固定ノード予算の USI 比較ツールを実装しました。実エンジンでの対局と予算遵守は未確認です。                                                       |

## 検証

Python の試験 `tools/yuki_pool/test_yuki_pool.py`（`python3 -I` で実行）は、sha256 の既知値、設定 hash の形式検査、model_version の作り方、登録記録の作成と CLI の終了コードを確かめます。

テスト `kadoka_yuki_participant_test`（`tests/kadoka_yuki_participant_test.cpp`）は次を確かめます。

- 有効な登録記録から、系統・層・model_id・model_version が設計どおりの個体ができること。
- 同じ登録記録から同じ ID が生成され、重みや設定を変えると別の ID になること。
- 大文字・接頭辞違いの重み hash と、不正な設定 hash が拒否されること。
- 登録と重複拒否、保存と復元（バイト列が一致すること）。

`--verify` の試験は、一致の受理、重みの変更による不一致、model_version の再現失敗、欠落・形式不正の報告、CLI の終了コード（一致 0、不一致と壊れた JSON は 1、設定 hash 省略の記録作成は 1）を確かめます。

テストの重みと設定の値は合成値です。実重みの値は、学習済み重みが用意された後に登録記録へ書きます。

## 確認記録（Issue #517、2027-01-01）

- `kadoka_yuki_participant_test` をビルドし、ctest が終了コード 0 で通ることを確認しました（保存・復元と重複拒否を含む）。
- `python3 -I tools/yuki_pool/test_yuki_pool.py` が終了コード 0 で通ることを確認しました。
- 未達の理由: 学習済み重みと教師データ、League 用の `kadoka_yuki_cli`（main に無い）、実エンジンでの League 対局が無いため、実登録・実対局・レーティング記録・同一 compute 判定は未実施です。
- #305 の AVX2 推論（枝 `c305-b8-1798777381`）は推論の高速化で、#517 の未達項目（重み・登録・CLI・対局）を直接満たさないため、この作業では取り込みません。

## 登録簿 v1

登録簿は `schema_version: 1` と `entries` の JSON オブジェクトです。各エントリは既存の登録記録 `record` と、manifest ファイルのバイト列の `manifest_sha256` を持ちます。記録の重みと3設定ハッシュを識別に使い、同一記録と manifest の再登録は変更しません。異なる manifest での再登録と不正な既存登録簿は拒否します。

`--register-registry <path> --manifest <path>` を通常の記録作成引数に追加します。登録先を明示した場合だけ更新します。manifest は `kadoka.best_manifest.v1` の full 層を要求します。model ID が `official.yuki` で、checkpoint の version が登録記録の `model_version` と一致することを確認し、ファイルの SHA-256 を記録します。構成内容の検証は既存の manifest 検証手順で別途行います。

更新時は同じディレクトリの `.lock` を排他的に作成し、一時ファイルから置換します。競合時は失敗します。異常終了でロックが残った場合は、書込み中のプロセスがないことを確認してからロックを削除します。実重みと実 manifest を用いた登録は未実施です。

## 固定ノード予算の比較

`python3 -I tools/yuki_same_compute/yuki_same_compute.py --config <設定JSON> --out <未作成ディレクトリ>` は既存 USI ランナーで候補 a と採用版 b を先後交換して比較します。設定は [USI の例](../../tools/usi_match/configs/league_aobannue_vs_petite.example.json) を基に、両者の Threads と USI_Hash を同じ正の整数にし、match.go に正の nodes を指定します。合格閾値は 0.5 より大きく指定します。

設定、対局ログ、集計と comparison.json を保存します。全局と先後交換を確認し、既存ランナーの Wilson 95% 区間で判定します。異常終局や欠落した対局は判定できません。終了コードは合格 0、不合格・保留 1、入力・実行失敗 2 です。

固定ノード予算は計算量の代理指標です。エンジンが go nodes を実際に守ったこと、ノードの定義や実時間が等しいことは、このツールでは保証できません。実対局の前に共通の gpu-training 予約手順を確認し、重い推論は共通キュー経由で実行してください。
