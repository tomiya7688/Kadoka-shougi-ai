# 寄せ専用評価器と着手選択 I/F（v1）

- 目的: 詰みを目指す候補手を、証明状態と寄せ特徴量から比べて1手を選ぶ純粋な I/F と選択関数の仕様を定めます。
- 状態: 一部実装（I/F・選択関数・テストは実装済み。局面からの特徴量抽出と探索統合は未実装）
- 最終確認日: 2026-12-23
- 対象 Issue: [#193](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/193)
- 親ページ: [着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)（防御側の既存部品。寄せ専用の選択は本書で定める）

> **この文書は日本語正本（canonical document）です。**

## 要約

寄せ専用の評価は、候補手ごとに次の2つを入力として受け取り、1手を選びます。

- 証明状態 `ProofState`: 勝ちが証明済み（`ProvenWin`）、未証明（`Unknown`）、不詰が証明済み（`Disproved`）のどれか。
- 寄せ特徴量 `FinishFeatures`: 相手玉の逃走先、有効な受け、独立した脅威、攻め駒の到達、推定寄せ距離。すべて非負の整数です。

選択は次の順です。まず `Disproved` を除きます。次に `ProvenWin` を `Unknown` より優先します。同じ証明状態の中では、重み付きの点数（`finish_score`）が大きい手を選びます。同点は並び順で先の手を選びます。

探索（詰み証明、必至・詰めろ判定）と、局面から特徴量を作る部分は、この文書の範囲外です。依存先は [#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)（詰み証明）と [#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)（必至・詰めろ）です。

## 範囲

- 対象: 候補手の証明状態と寄せ特徴量の型、点数の式、候補からの選択、重みの型、テスト、CTest 登録。
- 対象外: 局面からの特徴量抽出、詰み証明探索、必至・詰めろ探索、対局への組み込み、重みの比較実験（[#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195) の対局ベンチマークに依存）。

## 採否理由

- **既存の `MoveSelector` を再利用しない**: `MoveSelector` は候補ごとに 1 つの実数スコアを受け取ります。証明済み勝ちを未証明より必ず優先するには、大きな定数を点数に足すしかありません。そうすると点数の大小が証明の意味を失います。また `MoveSelector` は非有限値を候補から外す規則を持ちます。寄せ特徴量は整数なので、この規則は不要です。このため、証明状態を型として持つ新しい I/F を作ります。
- **王手の回数・駒得・駒捨てを入力に含めない**: Issue の目的は、単純な王手回数や駒得を目的にしないことです。特徴量は、玉の逃げ道、受けの数、脅威の独立性、攻め駒の到達、寄せ距離だけにします。駒捨てと駒得は入力に無いため、点数に影響しません。`test_sacrifice_is_not_scored` でこれを確かめます。
- **序中盤の攻撃準備**: 詰みの証明が無い候補（`Unknown`）も、寄せ特徴量の点数で比べます。詰みの証明が無い局面でも、攻めの準備を比べられるようにするためです。この扱いが有効かどうかは、[#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195) の比較実験で確かめます。
- **整数の特徴量**: 型を `std::uint16_t` にして、負の値を型で防ぎ、重み付き和の溢れも防ぎます。点数は `std::int64_t` で求めます。

## インターフェース

| 名前 | 種類 | 役割 |
| --- | --- | --- |
| `ProofState` | 列挙型 | `ProvenWin`・`Unknown`・`Disproved` のいずれかです。 |
| `FinishFeatures` | 構造体 | `king_escape_count`・`valid_defense_count`・`independent_threat_count`・`attacker_reach_count`（すべて `uint16_t`）と `estimated_distance`（`optional<uint16_t>`）です。 |
| `FinishCandidate` | 構造体 | 手 `move`、証明状態 `proof`、特徴量 `features` の組です。 |
| `FinishWeights` | 構造体 | 5 つの重みと、距離が不明なときの代用値 `unknown_distance_cap` です。 |
| `finish_score(features, weights)` | 関数 | 同じ証明状態の中で比べる点数を返します。 |
| `select_finish_move(candidates, weights)` | 関数 | 候補から1手を選びます。対象が無ければ `nullopt` を返します。 |

## 規則

- 点数の式は次のとおりです。逃走先・有効な受け・推定寄せ距離は減点し、独立した脅威・攻め駒の到達は加点します。

  `点数 = 脅威数 × w_threat + 到達数 × w_reach − 逃走先数 × w_escape − 受け数 × w_defense − 距離 × w_distance`

- 推定寄せ距離が `nullopt` のときは、`unknown_distance_cap` を距離として使います。不明な手が、既知の距離より有利に扱われないようにするためです。
- 選択の順は、`ProvenWin` → `Unknown` の優先度、次に点数です。`ProvenWin` の手は、点数が低くても `Unknown` の手より先に選ばれます。
- `Disproved` の手は、点数や並び順に関係なく選ばれません。
- 同じ候補・同じ重みなら、結果は一致します。乱数は使いません。
- 例外は出しません。対象が無いときは `nullopt` を返します。

## 重み

- 既定値は、逃走先・受け・脅威・到達・距離の重みを 1 にします。距離不明の代用値は 32 にします。
- 既定値の根拠: 比較実験の結果はまだありません。どの特徴量を重くするかの根拠は、現時点では持ちません。そのため、どの項も同じ重みにして、点数の式を単純に保ちます。
- 重みの決定は未実施です（依存: [#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195) の対局ベンチマーク）。重みの変更は、比較実験の結果を本書に記録してから行います。
- 攻撃評価の二重計上（脅威と到達が同じ根拠を数えること）は、ablation で確かめる対象です。この確認は未実施です（依存: #195）。

## 未実装（依存先）

- 局面からの特徴量抽出（逃走先・受け・脅威・到達・距離を盤面から求める処理）: 未実装（依存: [#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)、[#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)）。
- `ProofState` の値を探索結果から作る処理: 未実装（依存: #191）。
- 探索本体との統合と、通常対局への接続: 未実装（依存: #191、#192、#196）。
- 重みの比較実験と、二重計上の ablation: 未実施（依存: #195）。
- 既存 `tools/move_selector` との接続: 採用しないため、接続は無し（上記の採否理由を参照）。

## 検査

`kadoka_finish_evaluator_test`（CTest に登録済み）で次を確かめます。

- 証明済み勝ちが、未証明の高得点より優先されること。
- 王手を重ねて玉が逃げる手より、逃走先の少ない手が選ばれること。
- 王手の無い寄せ（脅威は少なく、逃走先は無い）が選ばれること。
- 駒捨てと駒得が点数に入らず、同じ特徴量なら並び順で選ばれること。
- 初期局面（全特徴量が 0）と同点で、並び順の先頭が選ばれること。
- 全候補が未証明のとき、点数の最も高い手が選ばれること。
- 不詰の手が選ばれないこと、対象が無いときに `nullopt` になること。
- 距離不明の手が、既知の距離より有利にならないこと。
- 点数の計算値（既定の重みで −6 など）と、重みを変えると選択が変わること。

再現手順:

```
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --target kadoka_finish_evaluator_test
ctest --test-dir build -R kadoka_finish_evaluator_test --output-on-failure
```

## Issue #193 の完了条件との対応

- 日本語正本に設計と採否理由を記録: 本書。
- 証明済み勝ちの優先、王手連発、駒捨て、非王手、初期局面、同点、全 unknown をテスト: 上記「検査」。
- 重みを比較実験で決定: 未実施（依存: #195）。
- 対象テストを CTest に登録し、再現手順を記録: 上記「検査」。
