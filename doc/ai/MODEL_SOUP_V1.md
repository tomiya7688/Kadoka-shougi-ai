# モデル統合（Model Soup）v1

- 目的: 複数 checkpoint の重みを平均して統合し、統合後が単独より悪くならないかを検査する純粋部分の設計を定めます。
- 状態: v1 実装中（純粋な平均と採用判定まで。checkpoint の読み書きと学習基盤への接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [Issue #251](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/251)（親 #205、関連 #211）、[公式モデル昇格ゲート](../specifications/CHAMPION_GATE.md)

## 要約

Model Soup は、同じ pretrained model から fine-tune した複数の checkpoint の重みを平均し、推論コストを増やさずに性能が改善する場合を狙う手法です（Wortsman et al., ICML 2022, arXiv:2203.05482）。Kadoka では、seed・data mix・opponent mix が異なる checkpoint を一様平均（uniform soup）で統合する案を採ります。

この v1 では、重みの平均（形状の検査つき）と、統合候補を単独 checkpoint と比べて採用するかを決める判定を、標準ライブラリだけの純粋関数として実装します。統合候補は、全ての単独 checkpoint に対して検証値が許容幅以内の差で下回らない時だけ採用します。平均で個性を消す危険への安全側の判定です。

## 範囲と対象外

- 対象: 重み配列の平均（件数・重み名・形状・値の有限性の検査つき）、統合候補の採用判定（検証件数の下限と、全単独に対する最小の差）。
- 対象外（未実装。依存: 学習基盤、Issue #251）:
  - checkpoint の読み込みと保存、学習基盤（trainer・checkpoint store）への接続。
  - 校正（policy/value calibration）、リーグ強さ、戦略の多様性（diversity loss）の検査。これらは統合候補の検証値とは別の指標で、学習基盤の評価値が揃った後に追加します。
  - Hall of Fame 個体の別保存。統合候補が HoF 個体を置き換えない運用は、保存処理の接続と同時に定めます。
  - greedy soup（候補を1件ずつ追加して改善する選択）。v1 は uniform soup だけです。

## 構成

| ファイル                                                  | 役割                                          | 依存                        |
| ----------------------------------------------------- | ------------------------------------------- | ------------------------- |
| `tools/model_soup/include/kadoka/soup/model_soup.hpp` | 重み・採用条件・判定結果の型と、平均・採用判定の公開宣言                | 標準ライブラリ                   |
| `tools/model_soup/src/model_soup.cpp`                 | 上の宣言の実装                                     | 標準ライブラリ                   |
| `tests/model_soup_test.cpp`                           | 平均・採用判定・不正入力の拒否の検査（CTest `model_soup_test`） | `kadoka_shogi_model_soup` |

## 公開 API

- `average_weights(checkpoints)`: 2件以上の checkpoint を、重み名ごとに要素の一様平均にする。名前・形状・値の個数・有限性が一致しなければ `std::invalid_argument` を投げる。入力は変更しない。加算順を固定するため結果は決定的である。
- `decide_soup_adoption(input)`: 統合候補の検証値 `soup_score` と単独の検証値 `ingredient_scores`（2件以上）から、採用の可否を決める。最小の差 `worst_gap` は「統合候補 - 単独」の最小値である。採用条件は、検証件数が `min_validation_samples` 以上であり、かつ `worst_gap >= -max_drop` が成り立つことである。

## 決めた値と根拠

| 項目                       | 値    | 根拠                                                                                                                                            |
| ------------------------ | ---- | --------------------------------------------------------------------------------------------------------------------------------------------- |
| `min_validation_samples` | 50   | 既存の公式モデル昇格ゲートの対局数下限（`min_games_champion` / `min_games_candidate` の検査値 50）と同じ桁にそろえました。検証件数の単位（局面数か対局数か）は学習基盤の接続時に決めるため、値の確定は Issue #251 に従います。 |
| `max_drop`               | 0.0  | 既定は「単独の1つでも下回ったら不採用」の安全側の値です。許容する低下幅を広げる場合は、検証値のばらつきを測ったうえで別の Issue で決めます（Issue #251）。                                                        |
| 統合の件数                    | 2件以上 | 1件では統合の意味がないため、件数の下限を2件にしました。                                                                                                                 |

## 判定の手順

1. 入力の有限性、単独の件数（2件以上）、`min_validation_samples`（1以上）、`max_drop`（0以上）を検査する。不正なら `std::invalid_argument` を投げる。
2. 統合候補と各単独の差（統合候補 - 単独）を求め、最小の差 `worst_gap` を得る。
3. 件数が下限以上で、`worst_gap >= -max_drop` なら採用する。理由は件数不足、低下幅超過、採用の順に説明文を選ぶ。

## 検証

- `ctest -R model_soup_test` で、一様平均・件数と形状の拒否・許容幅の内外・件数不足・不正な入力の拒否を検査する。
- 同じ入力に対して同じ決定を返すことを検査する。
