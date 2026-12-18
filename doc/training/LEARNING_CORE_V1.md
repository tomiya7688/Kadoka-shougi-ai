# 共通学習基盤 v1

- 目的: 各 AI の学習が共通で使う、学習ループ・データ読み込み・資源分割・段階学習の基盤を定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-18
- 関連: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[ユーザー指示の記録](../development/USER_DIRECTIVES.md)

## 要約

`tools/learning_core/` は、PyTorch を既定バックエンドとする学習基盤です。GPU（CUDA）があれば `torch.cuda` で、無ければ CPU で動きます。資源（スレッド数・メモリ・作業ディレクトリ）は担当ごとに分けて渡せます。データは npz のシャードを塊で読み、全量をメモリに載せません。学習は「軽量リーグ由来を先に、公式リーグ由来を後で重ねる」段階学習で、エポックごとにチェックポイントを保存し、止めた所から再開すると一括実行と同じ結果になります。導入は `install_backend.sh` が GPU の有無で版を選んで自動化します。この版は、モデルを PyTorch で組み、数値計算を自前で代用していません。

## 目的と範囲

- 解決する問題: Issue #428 と指示 D-50〜D-53 のとおり、既製モデルが無いことを理由に学習を省かず、GPU/CPU 両対応・資源分割・段階学習で学習できる土台を作ります。
- 対象: デバイス選択、資源上限、データの塊読み、モデル（resnet・transformer・residual_mlp）、学習ループ、チェックポイント、段階学習、導入スクリプト。
- 対象外: NNUE（疎な特徴量の入力が要るため未実装、Issue #428）、各 AI 固有の特徴量変換、強化学習の自己対局生成、対局との接続。

## 構成

| ファイル | 役割 |
| --- | --- |
| `install_backend.sh` | PyTorch の自動導入。`nvidia-smi` で GPU の有無と CUDA 版を調べ、wheel の版を選ぶ |
| `device.py` | デバイス選択（auto・cpu・gpu） |
| `budget.py` | 資源上限の型・適用・担当ごとの分割 |
| `dataset_stream.py` | npz シャードの塊読み。出所の属性を持つ |
| `models.py` | 方策・価値モデル（resnet・transformer・residual_mlp） |
| `trainer.py` | 学習ループ・チェックポイント・結果 JSON・CLI |
| `curriculum.py` | 段階学習の計画と混ぜ方 |

## デバイス選択の規則

- 指定は引数、無ければ環境変数 `KADOKA_DEVICE`、それも無ければ `auto` です。値は `auto`・`cpu`・`gpu` だけです。
- `cpu` は常に CPU です。
- `auto` と `gpu` は `torch.cuda.is_available()` が真なら GPU、偽なら CPU に落とし、理由を `fallback_reason` に残します。`gpu` を明示しても CPU へ落ちます。落ちた事実は結果 JSON で確認できます。
- GPU では bf16 の自動混合精度を使います（`amp` で切替）。損失は float32 で計算します。
- torch が無い場合は、自前計算へ黙って落とさず、`install_backend.sh` を案内して失敗します。

## 資源分割

| 担当 | スレッド | メモリ | 作業ディレクトリ |
| --- | --- | --- | --- |
| 学習 | 引数 `threads`（例: 1 コア）、既定 1 | 引数 `memory_limit_mb`（既定 2048、Issue #428） | `work_root/train` |
| 対戦 | 同上（担当ごとに指定） | 同上 | `work_root/match` |
| 開発 | 同上 | 同上 | `work_root/dev` |

- 上限は `ResourceBudget` で表し、`apply_budget` が `OMP_NUM_THREADS` など 5 つのスレッド環境変数、`KADOKA_MEMORY_LIMIT_MB`、`KADOKA_WORK_DIR` に書きます。torch が読み込み済みなら `set_num_threads` も揃えます。
- 設定は環境変数 `KADOKA_LEARN_THREADS`・`KADOKA_MEMORY_LIMIT_MB`・`KADOKA_WORK_DIR` からも渡せます。
- `split_budget` は全体のスレッド数とメモリを担当ごとの割合で分け、合計が全体を超えると失敗します。
- メモリ上限の目安は、読み込み 1 塊の行数に反映します（上限の 25 %、Issue #428 で実測して見直す）。`enforce_memory` を真にすると OS の上限（`RLIMIT_AS`）も掛けます。GPU 利用時は使いません。
- 環境変数のうち BLAS 系は、numpy・torch を読み込む前に適用するか、子プロセスの環境として渡すと確実です。

## データ形式と読み込み

- 1 ファイル = 1 シャード（npz）。配列は `x`（行数, C×H×W）、`pi`（行数, 方策次元、行の総和 1）、`v`（行数、-1 から 1）です。
- `ShardSet` は同じ出所（`light_league` か `official_league`）のシャード群で、`iter_chunks` が 1 シャードずつ開き、最大 `chunk_rows` 行の塊で返します。塊はシャードをまたぎません。
- `seed` を渡すと、シャード順と行順が seed から決まり、再現します。`keep_ratio` は各塊から残す行の割合です。

## 段階学習の規則

1. 段階 1（`light`）: 軽量リーグ由来だけを `light_epochs` エポック学習します。
2. 段階 2（`official`）: 公式リーグ由来を全行、軽量由来を各塊から `light_replay_ratio` の割合だけ混ぜて `official_epochs` エポック学習します。軽量で覚えた内容を忘れすぎないための混ぜ込みです。
3. 片方のデータが空、またはエポック数が 0 の段階は飛ばします。両方空なら失敗します。
4. 2 つのデータ群は塊を交互に取り出します。
5. 比率とエポック数に既定値は置かず、AI ごとに Issue の指示に従って引数で渡します。

## 学習ループと再開

- 損失は、方策の交差エントロピー（ソフトラベル）と価値の二乗誤差（重み `value_weight`）の和です。最適化は AdamW、勾配は `grad_clip` でノルムを切ります。
- チェックポイントはエポックの終わりに、モデル・最適化器・進捗（履歴・完了エポック数・設定と計画の指紋）を原子的に書きます。
- 再開時は指紋を照合し、一致しなければ失敗します。途中のエポックは最初からやり直し、同じ設定・同じスレッド数の CPU 実行では、一括実行と最終重みの SHA-256 が一致します（テストで確認）。
- 結果は JSON で、設定・デバイス・資源・エポック履歴（出所別の行数と平均損失）・最終重みの SHA-256・完了の有無を含みます。

## 仮の値

| 項目 | 値 | 理由 |
| --- | --- | --- |
| 学習率 `lr` | 1e-3（Issue #428） | 実データでの調整前の初期値 |
| バッチ `batch_size` | 256（Issue #428） | 同上 |
| 塊の行数 `chunk_rows` | 4096（Issue #428） | 同上 |
| 重み減衰・勾配クリップ | 1e-4・1.0（Issue #428） | 同上 |
| モデルの幅 `width`・層数 `depth`・ヘッド数 `heads` | 64・4・4（Issue #428） | 同上 |
| 既定のメモリ上限 | 2048 MiB（Issue #428） | 15 GB の機械で複数担当に分ける前提の目安 |

## 自前実装の方針

- 既定のバックエンドは PyTorch です。この版には自前の数値計算部分はありません。
- 将来、自前で実装する部分（例: NNUE の疎な入力の更新、Transformer の最適化）を足す場合は、次の 3 条件を満たすことを要件とします。(1) 同じ設定で PyTorch と精度が同等であること、(2) 速度が実用の範囲であること、(3) CPU と GPU の両方で動くこと。同等性は、同じ重み・同じ入力での出力と勾配の一致を数値で示すテストを同じ変更に付けます。
- 自前にした部分と理由は、この節に追記します。現在は該当なしです。

## 導入

- `tools/learning_core/install_backend.sh [--venv DIR] [--cpu] [--dry-run]` が venv（既定 `.venv-learning`）へ numpy と torch を入れます。
- `nvidia-smi` で GPU を検出すると、CUDA のバージョンから `cu118`・`cu121`・`cu124`・`cu126` を選び、無ければ `cpu` の索引を使います。
- 版別の索引へ届かない環境では、PyPI の torch にフォールバックします（Linux では CUDA 同梱で大きい）。それも失敗した場合は、理由を標準エラーに出して終了コード 1 で終わります。
- この文書の作成環境では `download.pytorch.org` へ届かず PyPI 版（`torch 2.16.0+cu132`、GPU なし）が入りました。

## GPU の検証の範囲

GPU の無い環境で検証できる範囲と、できない範囲を分けて記録します。検査は `tests/learning_core/gpu_path_test.py` です。

検証できた範囲（GPU なし）:

- デバイスの配置: `torch.device("meta")` で `trainer.train` を実際に流し、全モデル（resnet・transformer・residual_mlp）の順伝播・逆伝播・最適化の全演算が meta 上で行われることを、演算の記録で確かめます。形と型の検査であり、計算はしません。cpu 側に現れるのは、入力の複製と最適化器の 0 次元カウンタだけです。
- CUDA 判定の差し替え: `torch.cuda.is_available` と `device_count` を差し替え、`auto` と `gpu` が GPU 名・理由なしで選ばれる経路、GPU 名の問い合わせ、CPU へ落ちる時の `fallback_reason`、bf16 が「GPU 名かつ `amp` 真」の時だけ有効になることを確かめます。実際の CUDA は呼びません。
- 混合精度の分岐: 同じ式を CPU の bf16 autocast で実行し、損失と全勾配が有限であること、float32 との差（損失は絶対差 0.1 未満、勾配は相対誤差 0.15 未満）が許容内であることを確かめます。

検証できない範囲:

- 実 CUDA カーネル上の数値と cuDNN の結果。CPU の bf16 と GPU の bf16 は丸めと集約の順序が異なり得ます。
- GPU のメモリ量・速度・オフロードの挙動。
- これらは `CudaUnverifiedTest`（名前に「未検証」の意味の `unverified` を含む）にまとめ、`torch.cuda.is_available()` が真の時だけ走ります。無い時は理由つき（Issue #428）で skip され、結果に出ます。GPU のある環境での実行は Issue #428 で追います。

## 検証

- `python3 -m unittest discover -s tests/learning_core -p "*_test.py"`。torch 未導入の環境では、torch を使う検査だけが飛ばされます（導入後に実行すること）。
- 検査対象: デバイス選択（cuda の有無を差し替え）、資源上限の適用と分割、塊読みと再現性、勾配の有限差分、全モデルの出力形、再開で結果が一致、段階の順序、損失の低下、CLI。

## 未対応

- NNUE と GNN のモデル（Issue #428）。
- 複数 GPU・分散学習。
- 実データでの精度の確認と、仮の値の調整（Issue #428）。
