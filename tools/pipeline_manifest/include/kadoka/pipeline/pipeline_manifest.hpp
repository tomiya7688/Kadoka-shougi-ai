#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::pipeline {

// {
//   責務: [canonical_step_names: パイプラインの固定順（Parser→Preprocess→Split→Trainer→Selector）を返す],
//   処理: [1: 工程名を固定順で並べた一覧を返す],
//   引数: [],
//   戻り値: [names: 工程名の配列（parser, preprocess, split, trainer, selectorの順）],
//   副作用: [なし],
//   補足: [各工程の具体的な実装は未実装（依存: #11 #41 #42 #43 #44）。本モジュールは工程名だけを固定する]
// }
const std::vector<std::string>& canonical_step_names();

// {
//   責務: [ComponentRef: 工程で使う部品（実装）の参照と設定ハッシュを表す],
//   フィールド: [step: 工程名] [component_id: 部品の識別子] [version: 部品の版] [config_hash: 設定の識別ハッシュ]
// }
struct ComponentRef {
    std::string step;
    std::string component_id;
    std::string version;
    std::string config_hash;
};

// {
//   責務: [DatasetRef: 入力データセットをリビジョン付きで参照する],
//   フィールド: [dataset_id: データセットの識別子] [dataset_revision: 固定されたリビジョン（内容ダイジェストなど）]
// }
struct DatasetRef {
    std::string dataset_id;
    std::string dataset_revision;
};

// {
//   責務: [PipelineManifest: パイプラインの部品・設定・データ・seedを保存し再実行の入力にする],
//   フィールド: [schema_version: 形式の版（現在は1）] [seed: 乱数の初期値] [steps: 工程順の部品参照]
//              [dataset_refs: 入力データセットの参照]
// }
struct PipelineManifest {
    std::uint64_t schema_version = 1;
    std::uint64_t seed = 0;
    std::vector<ComponentRef> steps;
    std::vector<DatasetRef> dataset_refs;
};

// {
//   責務: [config_hash_of: 正規化された設定テキストから設定ハッシュを作る],
//   処理: [1: テキストのFNV-1a 64 bitを計算する] [2: "fnv1a64:"の接頭辞と16桁の小文字16進を連結する],
//   引数: [canonical_text: 正規化済みの設定テキスト],
//   戻り値: [hash: "fnv1a64:"に続く16桁の小文字16進の文字列],
//   副作用: [なし],
//   補足: [仮の値（#67）。SHA-256への置換は後続で行う。現在は偶発的な変更の検出にのみ使う]
// }
std::string config_hash_of(std::string_view canonical_text);

// {
//   責務: [validate_manifest: 再実行に使えるマニフェストの整合性を検査する],
//   処理: [1: schema_versionが1であることを確認する] [2: 工程が固定順で過不足なく並ぶか確認する]
//        [3: 各config_hashの形式を確認する] [4: dataset_refsが空でなく各リビジョンが空でないか確認する],
//   引数: [manifest: 検査するマニフェスト],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不整合があればinvalid_argument]
// }
void validate_manifest(const PipelineManifest& manifest);

// {
//   責務: [to_json: マニフェストを決定的なJSON文字列にする],
//   処理: [1: 検査したうえでキーの順序を固定して書く] [2: 文字列を安全にエスケープする],
//   引数: [manifest: 直列化するマニフェスト],
//   戻り値: [json: 改行と余分な空白を含まないJSON文字列],
//   副作用: [なし],
//   エラー: [検査に失敗すればinvalid_argument]
// }
std::string to_json(const PipelineManifest& manifest);

// {
//   責務: [parse_manifest: JSON文字列からマニフェストを読み取り検査する],
//   処理: [1: JSONとして解析する] [2: 必須フィールドと型を確認する] [3: validate_manifestで検査する],
//   引数: [text: マニフェストのJSON文字列],
//   戻り値: [manifest: 読み取ったマニフェスト],
//   副作用: [なし],
//   エラー: [構文・型・整合性の誤りはinvalid_argument]
// }
PipelineManifest parse_manifest(std::string_view text);

// {
//   責務: [save_manifest: マニフェストをファイルへ保存する],
//   処理: [1: to_jsonで文字列にする] [2: 指定パスへ書き出す],
//   引数: [path: 保存先のパス] [manifest: 保存するマニフェスト],
//   戻り値: [],
//   副作用: [指定パスのファイルを上書きする],
//   エラー: [書き込みに失敗すればruntime_error]
// }
void save_manifest(const std::string& path, const PipelineManifest& manifest);

// {
//   責務: [load_manifest: ファイルからマニフェストを読み込む],
//   処理: [1: ファイル全体を読む] [2: parse_manifestで解析・検査する],
//   引数: [path: 読み込むファイルのパス],
//   戻り値: [manifest: 読み込んだマニフェスト],
//   副作用: [ファイルを読む],
//   エラー: [読み込みに失敗すればruntime_error、内容の誤りはinvalid_argument]
// }
PipelineManifest load_manifest(const std::string& path);

// {
//   責務: [StepContext: 工程ハンドラへ渡す実行時の入力を表す],
//   フィールド: [step: 工程名] [component_id: 部品の識別子] [config_hash: 設定ハッシュ]
//              [seed: マニフェストのseed] [input_digest: 直前の工程の出力ダイジェスト]
// }
struct StepContext {
    std::string step;
    std::string component_id;
    std::string config_hash;
    std::uint64_t seed = 0;
    std::string input_digest;
};

// {
//   責務: [StepResult: 工程ハンドラが返す出力を表す],
//   フィールド: [output_digest: 出力の内容ダイジェスト（空であってはならない）]
// }
struct StepResult {
    std::string output_digest;
};

// {
//   責務: [StepHandler: 工程の実装を差し込む関数の型],
//   引数: [context: 工程の実行時入力],
//   戻り値: [result: 工程の出力],
//   副作用: [実装に依存する]
// }
using StepHandler = std::function<StepResult(const StepContext&)>;

// {
//   責務: [StepRecord: 1工程の実行記録を表す],
//   フィールド: [step: 工程名] [component_id: 部品] [config_hash: 設定ハッシュ]
//              [input_digest: 入力ダイジェスト] [output_digest: 出力ダイジェスト]
// }
struct StepRecord {
    std::string step;
    std::string component_id;
    std::string config_hash;
    std::string input_digest;
    std::string output_digest;
};

// {
//   責務: [RunRecord: パイプライン全体の実行記録を表し、再現性の比較に使う],
//   フィールド: [manifest_digest: マニフェストJSONのダイジェスト] [steps: 工程順の実行記録]
//              [final_digest: 最後の工程の出力ダイジェスト]
// }
struct RunRecord {
    std::string manifest_digest;
    std::vector<StepRecord> steps;
    std::string final_digest;
};

// {
//   責務: [run_sequential: マニフェストの工程を固定順に1つずつ実行する],
//   処理: [1: マニフェストを検査しダイジェストを計算する] [2: 工程順に対応するハンドラを呼ぶ]
//        [3: 直前の出力を次の入力として連鎖させる] [4: 実行記録を返す],
//   引数: [manifest: 実行するマニフェスト] [handlers: 工程名からハンドラへの対応],
//   戻り値: [record: 工程ごとの実行記録と最終ダイジェスト],
//   副作用: [ハンドラの副作用に従う],
//   エラー: [検査失敗・ハンドラ未登録・空の出力ダイジェストはinvalid_argumentまたはruntime_error]
// }
RunRecord run_sequential(const PipelineManifest& manifest, const std::map<std::string, StepHandler>& handlers);

// {
//   責務: [run_record_to_json: 実行記録を決定的なJSON文字列にする],
//   処理: [1: キーの順序を固定して書く] [2: 工程の記録を順に並べる],
//   引数: [record: 実行記録],
//   戻り値: [json: 改行を含まないJSON文字列],
//   副作用: [なし]
// }
std::string run_record_to_json(const RunRecord& record);

} // namespace kadoka::pipeline
