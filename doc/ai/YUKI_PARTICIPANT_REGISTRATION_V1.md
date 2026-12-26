# ユキムラ AI Pool / League 登録 v1

- 状態: v1（登録の受け口と検証。実重み・League 実対局は未接続）
- 最終確認日: 2026-12-26
- 関連: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)、[公式 AI とプリセット](../../official/README.md)、Issue #517（親 #305）

## 要約

- `YukiPoolEntry` は、公式ユキムラの重みの sha256 と、探索・orchestrator・時間制御の各設定 hash を持ちます。
- `make_yuki_participant()` は登録記録を検証し、`kind=experimental`、`family=yuki`、`layer=full`、`model_id=official.yuki` の個体を作ります。`model_version` は重みの sha256 から決まるため、登録記録から重みの版を再現できます。
- `register_yuki_participant()` は個体を `ParticipantRegistry` に登録します。同じ ID の重複は拒否します。
- `tools/yuki_pool/yuki_pool.py` は登録記録を JSON で作り、`--verify` で既存の記録が重みファイルと一致するかを検査します。
- `tools/yuki_pool/yuki_same_compute.py` は、新版と旧版の登録記録が同一 compute かを確かめ、勝敗の集計を #305 の規則（勝率の Wilson 95% 信頼区間、最低 400 局）で判定する CLI です。判定の入力は呼び出し側が渡す件数で、League 対局の実行や結果の取り込みは行いません。
- 実重み、登録簿 `official/yuki/pool_registry.json`、League 用の yuki CLI は main に無いため未接続です（後述）。

## 範囲と対象外

範囲は、登録記録の形式・検証・個体化・Registry 登録と、その保存復元、および登録記録の作成と照合の CLI です。

対象外は次のとおりです。

- 学習済み重みの作成と教師データの準備（未実装。依存: #305 の強さ・教師方針）。
- `official/yuki/pool_registry.json` への実エントリの登録と、登録簿全体の検査（未実装。依存: 登録簿の構造の仕様、学習済み重み）。
- League の USI 対局の実行と、レーティングの記録（未実装。依存: League 用 yuki CLI、学習済み重み）。
- 同一 compute の A/B 判定の実行（未実装。依存: League 対局結果、学習済み重み）。判定の CLI `yuki_same_compute.py` は実装済みです。

## 登録記録の形式

| フィールド | 内容 | 検証 |
| --- | --- | --- |
| `weight_sha256` | 重みファイルの `sha256:<64桁小文字hex>` | 接頭辞と hex 形式 |
| `search_config_hash` | 探索設定の config hash | `sha256:` + 小文字 hex 64 桁（Registry の規則） |
| `orchestrator_config_hash` | orchestrator 設定の config hash | 同上 |
| `time_control_config_hash` | 時間制御設定の config hash | 同上 |
| `model_version` | `weight_sha256` の接頭辞 `sha256:` を `sha256-` に置き換えた値 | 重みから再計算して一致すること（`--verify`） |

`:` は Registry の ASCII token に使えないため、`model_version` では `-` に置き換えます。

## 公開 API（C++）

`tools/kadoka_best/include/kadoka/best/yuki_participant.hpp` に定義します。

- `yuki_model_version(weight_sha256)`: 重み hash から `model_version` を作ります。形式が不正なら `std::invalid_argument` です。
- `validate_yuki_pool_entry(entry)`: 登録記録の問題の一覧を返します。空なら登録可能です。
- `make_yuki_participant(entry)`: 登録記録から ID 付きの個体を作ります。不正なら `std::invalid_argument` です。
- `register_yuki_participant(registry, entry)`: 個体を `ParticipantRegistry` に登録し、ID を返します。重複は `std::invalid_argument` です。

## 登録記録の CLI

`tools/yuki_pool/yuki_pool.py` の使い方は次のとおりです。

- 作成: `yuki_pool.py <重みファイル> --search-config-hash <hash> --orchestrator-config-hash <hash> --time-control-config-hash <hash>` で、登録記録の JSON を標準出力へ書きます。3 つの設定 hash のどれかが無いと終了コード 1 です。
- 照合: `yuki_pool.py <重みファイル> --verify <記録 JSON>` で、一致なら終了コード 0、不一致・形式不正・読込失敗なら 1 です。

CLI は `pool_registry.json` へ書き込みません（登録簿の構造が仕様未定のため）。

`tools/yuki_pool/yuki_same_compute.py` の使い方は次のとおりです。

- 判定: `yuki_same_compute.py --new-record <新版の記録 JSON> --old-record <旧版の記録 JSON> --wins <勝ち> --draws <引分け> --losses <負け>` で、判定結果の JSON（`games`・`win_rate`・`ci_low`・`ci_high`・`verdict`・`min_comparison_games`）を標準出力へ書きます。
- 同一 compute の条件: 両方の記録で `time_control_config_hash` と `search_config_hash` が一致し、重みの `weight_sha256` が異なること。満たさないと終了コード 1 で判定を出しません。`orchestrator_config_hash` は比べません（判断の部品で、版ごとに変わりうるため。自己判断）。
- 判定の規則: 勝率は勝ち＋0.5×引分け÷対局数です。Wilson の 95% 信頼区間の下限が 0.5 を超えれば `new_better`、上限が 0.5 未満なら `new_worse`、それ以外は `undecided` です。対局数が `MIN_COMPARISON_GAMES`（400 局。仮の値（#517）。#305 の規則と同じ値）未満なら `insufficient_games` で、採否の根拠にしません。
- 終了コード: 判定を出せたら 0（局数不足も 0）。件数が負、記録の読込失敗、同一 compute でない場合は 1 です。

## 項目ごとの状態（Issue #517）

| 項目 | 状態 | 理由・依存 |
| --- | --- | --- |
| 公式として登録できる強さの学習済み重みを作る | 未実装（依存: #305） | 学習と教師データが必要で、GPU の学習を伴うため、この作業の範囲外です。 |
| `yuki_pool.py` で `pool_registry.json` へ実エントリを登録する | 一部実装 | 登録記録の作成と `--verify` は実装済みです。実重みが無いため実エントリは作らず、登録簿の構造が仕様未定のため書込みは未実装です（依存: 登録簿の仕様、学習済み重み）。 |
| `make_yuki_participant` の個体を ParticipantRegistry へ登録し、保存・復元する | 実装済み（受け口とテスト） | テスト `kadoka_yuki_participant_test` で、登録・重複拒否・保存復元を確かめます。 |
| `kadoka_yuki_cli usi` を使った League の USI 対局 | 未実装（依存: 学習済み重み、League 用 yuki CLI） | 対局を実行できません。 |
| 同一 compute の判定で登録版が直前の採用版より強いこと | 一部実装 | 判定の CLI `yuki_same_compute.py` は実装済みです。実際の判定は未実装（依存: League 対局結果、学習済み重み）で、対局件数が無いため判定は出せません。 |

## 検証

- C++: テスト `kadoka_yuki_participant_test`（`tests/kadoka_yuki_participant_test.cpp`）は、系統・model_version の導出、ID の再現と変更分離、不正な重み hash と設定 hash の拒否、Registry への登録と重複拒否、保存復元のバイト一致を確かめます。
- Python: `python3 -I -m unittest discover -s tools/yuki_pool -p 'test_*.py'` は、sha256、hash 形式、model_version、登録記録の作成と照合、CLI の終了コード（`test_yuki_pool.py`）と、Wilson 区間・判定規則・同一 compute の条件・CLI の終了コード（`test_yuki_same_compute.py`）を確かめます。

テストの重みと設定の値は合成値です（仮の値（#517））。実重みの値は、重みを作った後に登録記録へ書きます。
