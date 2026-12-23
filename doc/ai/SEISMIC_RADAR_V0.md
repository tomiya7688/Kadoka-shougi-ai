# 震度レーダー v0

- 目的: 盤面の構造ノードに小さな仮想摂動を加え、どの地点から依存構造が連鎖的に崩れるかを、有界な伝播で測る純粋層の仕様を定めます。
- 状態: v0 実装中（純粋層の第1単位。Core 接続・候補手の利得・GUI は後続単位）
- 最終確認日: 2026-12-23
- 承認: 未承認（主担当の判断待ち）
- 関連: [Issue #390](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/390)（親 #382・#378・#317・#323）、[ROM v0](ROM_DISENGAGEMENT_V0.md)（同じく純粋層を先に作る方式）

## 要約

震度レーダーは、局面の脆い地点を探す「地質調査」の公式AIです。良い手を直接当てるのではなく、構造ノードに仮想の摂動を加えて、崩れが何段先まで伝わるかを測ります。

この単位では、盤面に依存しない純粋層 `tools/seismic`（標準ライブラリのみ）を作ります。入力は呼び出し側が作る構造グラフ（ノードと依存辺）で、出力は重要地点の震度（SeismicMap）、断層線（FaultLine）、震源（Epicenter）です。Core の局面は変更せず、仮想摂動はノードの脆さに対する仮想の変化としてだけ扱います。

## 範囲と対象外

- 対象: 構造ノード・依存辺の検査、固定の probe 集合（6種の固定順）、probe の局所損傷と有界な伝播、重要地点の震度の平均、断層線の抽出、震源、安定予備力。
- 対象外（後続単位。#390 の完了条件の残り）:
  - 盤面と合法手からの構造グラフ作成（Core adapter）。`kadoka_shogi_core` に依存する層で行う。
  - 候補手ごとの AttackSeismicGain・ReinforcementGain、SeismicScore の強度下限（strength floor）。
  - TurnContext のキャッシュ、Specialty Objective 化、Registry 登録（#378・#317）。
  - telemetry の JSON Lines 保存、GUI（#323）、dataset recipe、学習による校正（FragilityPredictor など）。
  - 物理エンジン（#384）の実験。v0 の source of truth にはしない。
- 運命の案内人（#387）・大工（#377）・迷宮（#326）との違いは、目的指向ではなく脆弱性の探索である点です。この単位は他 AI の処理を含みません。

## 構成

| ファイル                                                     | 役割                                           | 依存                     |
| -------------------------------------------------------- | -------------------------------------------- | ---------------------- |
| `tools/seismic/include/kadoka/seismic/seismic_radar.hpp` | 構造ノード・辺・probe・結果・SeismicMap の公開宣言と検査、震度計算の入口 | 標準ライブラリ                |
| `tools/seismic/src/seismic_radar.cpp`                    | 上の宣言の実装（有界な伝播、重要地点の選択、断層線、震源）                | 標準ライブラリ                |
| `tests/seismic_radar_test.cpp`                           | 範囲検査、固定 probe、伝播の手計算、決定性、断層線、震源の検査           | `kadoka_shogi_seismic` |

CMake は `kadoka_shogi_seismic`（ライブラリ）と `kadoka_seismic_radar_test`（テスト）を `CMakeLists.txt` の末尾に追加しました。

## 構造グラフ

- `StructuralNode`: id、種類（構造特徴の9種）、地点（0〜80）、安定度（[0,1]）を持ちます。
- `StructuralEdge`: 支えるノード（support）、依存するノード（dependent）、結合（coupling, [0,1]）を持ちます。
- `validate_structural_graph` は、id の重複、未知の id を参照する辺、自己ループ、範囲外の値を `std::invalid_argument` で拒否します。
- 脆さ（fragility）は `1 - 安定度` です。

## 固定 probe と局所損傷

v0 の probe は次の6種で、この順が固定です（`fixed_probe_set` は先頭から最大4個を返します）。

| 順   | probe                 | 作用する構造特徴             |
| --- | --------------------- | -------------------- |
| 0   | control pressure      | 利きの支配（SquareControl） |
| 1   | defender removal      | 守り駒（Defender）        |
| 2   | attacker addition     | 攻め駒（Attacker）        |
| 3   | line open/close       | 開いた筋（OpenLine）       |
| 4   | key square occupation | 王域の被覆（KingZoneCover） |
| 5   | mobility reduction    | 駒の利き数（PieceMobility） |

地点 s の probe p の局所損傷は、s にあり p の種類に対応するノードの `magnitude × 脆さ` の合計です。probe の大きさ（既定 0.25）は仮の値で、#390 を付けます。

## 有界な伝播

- 損傷を持つノードから、依存辺を通って次の層へ `結合 × 依存先の脆さ` を伝えます。1ノードの損傷は 1 を超えません。
- 層の数は `propagation_depth`（既定 3、上限 3）で止めます。循環があっても無限には伝播しません。
- 結果は `SeismicResult` に、局所損傷・伝播損傷・増幅率 `(局所+伝播)/局所`（局所が0なら0）・伝播の深さ・広がり（損傷を受けた異なるノード数）を持ちます。

## SeismicMap

1. 地点ごとの脆さの合計を求め、多い順（同点は地点の小さい順）に重要地点を最大16個選びます（#390）。
1. 重要地点ごとに固定 probe（既定4個、#390）を適用し、震度 `SeismicIntensity = E_p[局所損傷+伝播損傷]` を probe の平均で作ります。増幅率と損傷は平均、深さと広がりは最大を取ります。
1. 安定予備力は `max(0, 1 - 震度)` とします（仮の式、#390）。
1. 断層線は、脆さが閾値（既定 0.5、#390）以上で、脆い支えを持たないノードを起点に、依存辺を深さの上限まで辿って作ります。2ノード以上の経路だけを記録し、件数は 32 までです（#390）。強度は経路上の脆さの平均です。
1. 震源は震度が最大の地点です（同点は地点の小さい順）。震度が0の時は空です。

すべての走査は入力の順序に従うため、同じ入力からは同じ結果が出ます（決定性）。

## 検査

- `tests/seismic_radar_test.cpp` で、範囲外の入力の拒否、固定 probe の順、伝播の手計算（局所 0.4、伝播 0.27、深さ 3、広がり 3）、深さ1での打ち切り、循環での上限、同じ入力の同じ地図、重要地点の上限、断層線 `0→1→2`、震源、震度0の時の空を確かめます。

## 仮の値（#390）

| 項目           | 既定値            | 理由                                          |
| ------------ | -------------- | ------------------------------------------- |
| 重要地点の数       | 16             | Issue 本文の default 案（important_squares ≤ 16） |
| probe 数 / 地点 | 4              | Issue 本文の default 案                         |
| 伝播の深さ        | 3              | Issue 本文の default 案（depth ≤ 3）              |
| probe の大きさ   | 0.25           | 仮の値。実測後に定める                                 |
| 断層の閾値        | 0.5            | 仮の値。実測後に定める                                 |
| 断層線の件数上限     | 32             | 組合せの爆発を防ぐ仮の値                                |
| 安定予備力の式      | `max(0, 1-震度)` | 仮の式。Issue に式がない                             |
| 数値の許容差       | 1e-12          | 損傷の有無を判定する数値の許容差                            |

## 未解決事項

- 盤面からの構造グラフ作成（Core adapter）と、候補手の AttackSeismicGain・ReinforcementGain・SeismicScore は未実装です。Issue の v0 アルゴリズムのうち、盤面の特徴抽出と候補手ごとの評価にあたる段です。
- probe の符号（control pressure の +1/-1）は未実装です。大きさだけを使います。
- 採用条件（崩壊予測精度など）は、実測の後に定めます。非学習型のため、この単位では学習を要求しません。
