# 共通JSONコア

- 目的: 各モジュールに重複していたJSON構文解析を、1つの共通コアへまとめた仕様を定めます。
- 状態: 実装済み（移行は runtime、dataset_registry、kadoka_best、model_registry、training_recipe、ai_package に適用済み）
- 最終確認日: 2026-12-06

## 要約

共通コアは `common/json/include/kadoka/json/json_document.hpp` のヘッダだけで提供します。構文の読み取りは共通コアだけが行い、各モジュールは共通コアの `Node` を自分の値の型へ変換します。値の型と、エラーの形式は各モジュールに残します。

## 解析の規則

- 入力全体の UTF-8 を先に検査します。不正なバイト列は `ParseErrorKind::InvalidUtf8` で拒否します。
- 重複キー、先頭0の整数、制御文字、末尾の余分な文字、不正なサロゲートは、どのモジュールでも拒否します。
- `ParseOptions` で、次の項目を版ごとに指定します。
  - `max_depth`: 入れ子のコンテナの上限（既定64）。トップレベルのコンテナを1とします。
  - `max_input_bytes`: 入力の上限（既定は無制限）。
  - `ascii_unicode_escapes_only`: `\uXXXX` のうち ASCII 以外を拒否するか（既定は偽）。
  - `require_valid_utf8`: 入力の UTF-8 を検査するか（既定は真）。

## 構文エラーの種類

`ParseError::kind()` で、誤りの種類を取り出せます。

| 種類               | 意味                         |
| ---------------- | -------------------------- |
| `Syntax`         | 構文の誤り（既定）                  |
| `DuplicateKey`   | オブジェクト内のキーの重複              |
| `InputTooLarge`  | 入力が `max_input_bytes` を超えた |
| `NestingTooDeep` | 入れ子が `max_depth` を超えた      |
| `InvalidUtf8`    | 入力に不正な UTF-8 がある           |

各モジュールは、これらの種類を自分のエラーコードへ対応づけます。例えば trust store は `DuplicateKey` を `duplicate_field`、`InputTooLarge` を `too_large` にします。

## 値の型と位置

- `Node` は、種類（`kind`）、真偽値、原文の数値または復号後の文字列（`text`）、オブジェクトのキーと値（`keys` と `values` を同じ添字で対応）、配列の要素（`values`）を持ちます。
- `begin` と `end` は、その値が入力のどの範囲にあるかを示します（`begin` は直前の空白を含み、`end` は含みません）。学習レシピの正規形チェックに使います。

## 移行にともなう挙動の違い

| モジュール                             | 旧パーサとの違い                                                         |
| --------------------------------- | ---------------------------------------------------------------- |
| runtime（game_history、player_api）  | 入れ子の上限64を新たに設けた（旧パーサは無制限）。空白は JSON の4種類だけを許す（旧パーサは改行以外の空白も許していた） |
| dataset_registry（recipe_resolver） | 入れ子の上限は32段。旧パーサは空の33段目を許していた                                     |
| dataset_registry（transformer）     | 上限は16段。整数だけを受け付け、null は拒否                                        |
| kadoka_best（manifest）             | 入力の UTF-8 を解析時に検査するようになった（旧パーサは文字列の中だけを検査）                       |
| model_registry（trust store）       | 入力上限と重複キーを、従来のエラーコードへ対応づけた                                       |
| training_template_registry        | サロゲートの `\u` は、正しい対なら受理する（旧パーサは範囲ごと拒否していた）                        |

## 実装の配置

| ファイル                                                         | 役割                       |
| ------------------------------------------------------------ | ------------------------ |
| `common/json/include/kadoka/json/json_document.hpp`          | 共通コア（構文の読み取り、種類、位置）      |
| `runtime/src/runtime_json_value.hpp`                         | runtime 内部の値の型とアダプタ      |
| `tools/*/src/*.cpp`（各 `to_json_value`、`parse_json_document`） | 各モジュールの値の型への変換と、エラーの対応づけ |
