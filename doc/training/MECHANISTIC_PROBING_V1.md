# Mechanistic Probing / Representation Diagnostics（v1）

- 目的: モデルの内部表現から mobility・risk・king safety・holes 等が線形プローブで復元できるかを測り、世代比較・negative transfer・feature collapse の診断に使う仕様を定めます。Issue #289 の対象です。
- 状態: 一部実装（線形プローブ・保留評価・世代比較・negative transfer・feature collapse の計算を、合成データで試験済み）。学習済み内部表現からの抽出と、概念ラベルの定義は未実装で、「完了条件の状態」の表に残します。
- 最終確認日: 2026-12-25
- 関連: [学習器の共通インターフェースと reference trainer（v1）](REFERENCE_TRAINER_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

内部表現 X（行 = 局面、列 = 次元）と概念の値 y から、リッジ回帰で y を X から線形に予測します。保留データでの決定係数（R^2）が高ければ、その概念は表現から線形に読み取れると見なします。

解釈結果は診断に使うだけで、局面の正しさの判定には使いません。すべての結果は `used_for_correctness: false` を持ちます。

## 範囲

- 対象（実装済み）:
  - 線形プローブ: 中心化したリッジ回帰（`fit_ridge`）と予測（`predict`）。
  - 保留評価: 決定的な並べ替え（`seeded_permutation`）で末尾 `n_test` 件を保留し、R^2 と MSE を返す（`evaluate_probe`）。
  - 概念ごとの報告: 概念名の昇順に並べた報告（`probe_report`）。
  - 世代比較: 2 つの世代の R^2 の差（`generation_delta`）。
  - negative transfer の候補: 後の世代で R^2 が許容値を超えて下がった概念（`negative_transfer`）。
  - feature collapse: 死んだ次元の割合と、生きた次元の平均絶対相関（`feature_collapse`）。
- 対象外（後続）:
  - Raw/Integrated の内部表現の抽出（学習済みモデルの順伝播）。学習基盤待ち（#289）。
  - mobility・risk・king safety・holes の教師値の定義と生成。仕様不足（#289）。定義が決まるまで、概念の値は呼び出し側が与えます。
  - 非線形プローブ、因果的な介入（activation patching 等）、学習の途中での自動診断。

## 構成

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| `fit_ridge` / `predict` | `tools/mechanistic_probe/mechanistic_probe.py` | 中心化したリッジ回帰の学習と予測（標準ライブラリのみ） |
| `evaluate_probe` / `probe_report` | 同上 | 保留評価と概念ごとの報告 |
| `generation_delta` / `negative_transfer` | 同上 | 世代比較と negative transfer の候補 |
| `feature_collapse` | 同上 | 次元の潰れの測定 |
| 単体試験 | `tests/mechanistic_probe_test.py` | 合成データでの unittest（既知の線形関係、決定性、不正入力） |

## 仕様

### 線形プローブ

- 正規方程式 `(Xc^T Xc + alpha I) w = Xc^T yc` を解きます。`Xc` と `yc` は学習データの平均で中心化した値です。
- `alpha` は 0 より大きいことを要求します。特徴が相関していても解けるようにするためです。
- 切片は `mean(y) - w · mean(X)` です。

### 保留評価と決定性

- 並べ替えは線形合同法（定数は `LCG_A`、`LCG_C`、`LCG_M`）と Fisher–Yates 法で作ります。標準ライブラリの乱数の版差に依存しないためです。
- 末尾 `n_test` 件を保留にします。`n_test` は 1 以上で、学習件数が 2 以上になる値に限ります。
- 同じ入力・同じ `seed` なら、結果は一致します。

### R^2 の扱い

- 正解が全て同じ値（全平方和が 0）の場合、R^2 は `None` です。0 とは区別します。
- 世代比較で片方が `None` の場合、変化量も `None` です。

### negative transfer

- 同じ概念の R^2 が `前 - 後 > tolerance` の場合を候補として返します。
- 候補は原因の断定ではありません。学習データの偏りや評価の分割の影響も確かめてから解釈します。

### feature collapse

- 分散が `variance_eps` 以下の次元を死んだ次元とします。
- 生きた次元の対の相関の絶対値の平均を冗長さとします。2 次元未満なら `None` です。
- 死んだ次元の割合が `dead_ratio` 以上、または冗長さが `redundancy` 以上の場合に `collapsed` とします。

## 仮の値（#289）

次の既定値は仮の値です。学習済み表現で調整するまで、結論の根拠にしません。

| 名前 | 既定値 | 役割 |
| --- | --- | --- |
| `DEFAULT_ALPHA` | 1.0 | リッジの正則化の強さ（#289） |
| `DEFAULT_NEGATIVE_TRANSFER_TOLERANCE` | 0.05 | R^2 の許容下がり幅（#289） |
| `DEFAULT_COLLAPSE_VARIANCE_EPS` | 1e-12 | 死んだ次元とみなす分散の上限（#289） |
| `DEFAULT_COLLAPSE_DEAD_RATIO` | 0.5 | 死んだ次元の割合の閾値（#289） |
| `DEFAULT_COLLAPSE_REDUNDANCY` | 0.95 | 生きた次元の平均絶対相関の閾値（#289） |

## 完了条件の状態

| 完了条件（#289 本文） | 状態 | 根拠・残件 |
| --- | --- | --- |
| Raw/Integrated 内部表現から mobility・risk・king safety・holes 等を linear probe で復元できるかを測定する | 部分 | プローブと保留評価は実装済み（合成データ試験）。内部表現の抽出は学習基盤待ち（#289）、概念の教師値の定義は仕様不足（#289） |
| 解釈結果を正しさと同一視せず、世代比較・negative transfer・feature collapse の診断に使う | 部分 | 3 つの診断と `used_for_correctness: false` は実装済み。実際の世代での測定は学習済みモデルが必要で、学習基盤待ち（#289） |
| テスト観点: probe の結果が正しさの判定に使われないこと | 部分 | 出力のフラグと本文の規則で示す。判定側から呼ばれないことを検査する仕組みは未実装（#289） |
| テスト観点: 世代間の比較が出力されること | 済 | `generation_delta` を合成データで試験済み |

## 試験

- `tests/mechanistic_probe_test.py` は標準ライブラリの unittest で、合成データだけを使います。
- 実行: `python3 -I tests/mechanistic_probe_test.py`（作業場の外の一時ディレクトリで実行する）。
- 学習済みモデル・GPU・長い学習は使いません。
