# MAP-Elites 型 archive の保存形式 v1

- 目的: Issue #236 の MAP-Elites 型 archive を、版付きの text 形式へ書き出し、そこから復元する規則を定めます。
- 状態: v1 仕様（実装済み）
- 最終確認日: 2026-12-24
- 関連: [MAP-Elites 型 archive v1](../specifications/MAP_ELITES_ARCHIVE_V1.md)（親の仕様）、[Issue #236](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/236)（親 #205）

## 要約

`kadoka::league::MapElitesArchive` の軸構成と elite を、1つの text へ書き出し、そこから archive を復元する形式を定めます。
公開 API は `kadoka/league/map_elites_snapshot.hpp` の `encode_map_elites_snapshot` と `decode_map_elites_snapshot` で、どちらもファイル I/O を行いません。
保存先（ファイル名や置き場所）と、Hall of Fame への登録は別の判断なので、本書の対象外です。

## 形式 v1

```text
kadoka-map-elites-archive v1
axis <名前> <分割数>          （軸の数だけ、構成の順）
elite <個体ID> <rating> <descriptor の値> ...   （elite の数だけ、セル番号の順）
end
```

- 文字コードは UTF-8、行区切りは LF です。各行は必ず LF で終えます。
- 区切りは半角空白1つです。軸名と個体IDは空でなく、空白と制御文字（0x20 以下と 0x7F）を含めません。
- rating と descriptor の値は 17 桁で書き、読込時に同じ倍精度の値へ戻します。ロケールに依りません。
- セル番号は書きません。読込時に descriptor から求めるため、セル番号と descriptor が食い違う入力を作れません。
- 最後は `end` 行です。途中で切れた入力は `end` が無いため拒否します。

## 読込の規則

1. 1行目は `kadoka-map-elites-archive v1` と完全に一致すること。別の版は拒否する。
2. `axis` 行から軸構成を作り、`MapElitesArchive` の検査（名前・分割数・総セル数）を通す。
3. `elite` 行は項目数が `3 + 軸の数` と一致すること。値は厳密な数値として読み、余りを許さない。
4. 同じ個体IDが2行以上あれば拒否する。`insert` は同じ個体の再投入を「移動」として扱うため、この検査を読込側で行う。
5. 各 elite を `insert` し、結果が `added` でなければ拒否する（同じセルに2つある入力を防ぐ）。
6. `end` 行の後に行が無いこと。`end` が無ければ拒否する。

失敗時は例外（`std::invalid_argument`）だけを返し、部分的な archive は呼び出し側へ渡りません。

## 既定値と判断

| 項目 | 既定値 | 理由 | 退けた案 |
| --- | --- | --- | --- |
| 形式 | 行単位の text | 人が差分を確認でき、既存の text 形式（TSV 等）と同じ扱いにできるため | JSON: 既存の JSON 読込器への依存が増え、本 v1 の範囲を超える。バイナリ: 差分が読めず、版の検証が難しい |
| 版の表記 | 1行目に `v1` | 版が違う入力を先頭で拒否できるため | 版を末尾に置く: 途中切れを見分けにくい |
| 数値の桁 | 17 桁 | 倍精度を読み戻して完全一致させるため | 6 桁程度の固定小数: 再読込で rating が変わり、同点判定が崩れる |
| セル番号の保存 | 保存しない | 食い違いの入力を作れないため | 保存する: descriptor と矛盾しても検査が必要になる |
| 終端 | `end` 行 | 途中切れを検出するため | 行数の先頭宣言: 行数の食い違いを別に検査する必要がある |
| 個体の重複 | 読込で拒否 | `insert` の移動規則に任せると、重複行の一方が黙って消えるため | `insert` の結果だけで判定: 移動と重複を区別できない |
| 保存先と I/O | 本書の対象外 | 保存先は Hall of Fame や実行基盤の決定に依存するため（依存: 保存先の決定） | 本書でファイルへ書く: 保存先の判断が先に必要になる |

## 未実装（依存）

- ファイルへの保存と読込、版の移行（依存: 保存先と実行基盤の決定）
- Hall of Fame への登録（依存: Hall of Fame の保存先と形式の決定）

## 検証

`tests/kadoka_map_elites_snapshot_test.cpp` で次を確認します。

- 往復で elite・セル番号・rating（完全一致）・descriptor が戻り、再書き出しの text が同じになること
- 空の archive の text と往復
- 空白を含む個体IDの書き出しの拒否
- 版違い、`end` の無い入力、`end` の後の行、分割数 0 と負の値、項目数の違い、数値の不正、範囲外・NaN の値、同じセルの重複、同じ個体の重複、未知の行の拒否
