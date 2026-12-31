# エゴギターマシーン 根探索 v1（Gumbel根探索の純粋ロジック）

- 状態: v1 実装（部分）。Issue #312 の一部のみ
- 最終確認日: 2026-12-31
- 関連: [Issue #312 エゴギターマシーン](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/312)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)

## 要約

`search_root()` は、根の合法手ごとのpolicy対数確率に固定seedのGumbel noiseを足し、逐次半減（Sequential Halving）で少量の評価予算を有望な手へ配分して、着手を1つ返します。局面・合法手の生成、NN推論、終局判定は含みません。評価値は呼び出し側が関数で渡します。

## 目的

少ないsimulationでも、評価予算を候補の絞り込みに集中させます。Gumbel方式を使うこと自体は目的にしません。同じ時間・予算でPUCTに劣る場合は採用しない方針です（#312 の採用基準）。

## 入力と出力

| 項目 | 内容 |
| --- | --- |
| `logits` | 合法手ごとのpolicy対数確率（有限値。空なら着手なし） |
| `RootSearchConfig.seed` | Gumbel noiseのseed。同じ入力とseedなら同じ結果 |
| `RootSearchConfig.budget` | 評価回数の上限（1以上） |
| `RootSearchConfig.initial_candidates` | 初期候補数m（1以上）。予算と合法手数より多い時は小さい方へ縮小 |
| `RootSearchConfig.value_scale` | 評価値に掛ける係数（0以上の有限値）。提案値 1.0 |
| `RootValueFn` | 合法手の添字から、その手の後の手番視点の評価値を返す（有限値） |
| `RootCancelFn` | 取消判定（省略可） |
| 結果 `RootSearchResult` | 選んだ手、使った評価回数、完了したround数、取消の有無 |

## 処理

1. 合法手ごとに固定順でGumbel noise `g = -log(-log(u))` を作り、`g + logit` を事前スコアとする。
2. 事前スコア上位 `min(m, 合法手数, 予算)` 件を残す。
3. 残候補が2件以上ある間、round ごとに残予算を残候補へ同じ回数ずつ配分して評価する。評価済みの平均値で `g + logit + value_scale * 平均` の順に並べ、上位の半分を残す。
4. 残予算が残候補数に足りない時は、評価済みの候補をスコア順に予算の数だけ残す。
5. 残候補の中で評価済みの最良を返す。取消された時は、評価済みの候補から選び、評価が無ければ事前スコアの最良を返す。

同点は合法手の添字が小さい方を選びます。初期候補は全て、予算が候補数以上なら第1roundで必ず1回評価されます。

## 固定契約

- 評価回数は予算を超えません。
- 同じ入力とseedなら同じ着手・評価回数・round数になります。
- 取消は次の評価の前に判定します。取消後は評価を行いません。

## 未実装（Issue #312 の完了条件のうち、本ページの範囲外）

- 公式AI manifest、Engine/Registry 接続、固定条件の対局、PUCTとの同時間比較
- 10/16/32/64/128/256 simulation と wall-clock の strength curve
- tactical safety / candidate rescue、adaptive batching、adaptive budget allocation
- low-budget search-aware training、同時間 League A/B、GTX1080 Standard benchmark
- checkpoint/versioning、賢者メリースライムExpert I/F、deadline-aware fallback の時間制御

## 仕様不足（実装していない部分）

- 完成Q（評価を得ていない手の補完）の方式は、原典照合後に固定すると本文にあるため未決定です。本実装は、残候補を全て評価してから比べる構成にして補完を不要にしています。
- Q正規化（min-max など）と `value_scale` の初期値は本文に無いため、提案値のままです。#312 で実測して決めます。
- 戦術手の救済（candidate rescue）と候補数の policy entropy 依存は、本文の A/B 対象であり、本ページでは扱いません。
