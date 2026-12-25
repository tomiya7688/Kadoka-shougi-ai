#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace kadoka::dataset {

// {
//   責務: [SplitName: レコードを割り当てる学習・検証・テスト分割の名前を表す],
//   フィールド: [training: 学習用] [validation: 検証用] [test: テスト用]
// }
enum class SplitName : std::uint8_t { training = 0, validation = 1, test = 2 };

// {
//   責務: [SplitRatios: 各分割へ割り当てるゲームの比率を保持する],
//   フィールド: [training: 学習の比率] [validation: 検証の比率] [test: テストの比率]
// }
struct SplitRatios {
    double training = 0.8;
    double validation = 0.1;
    double test = 0.1;
};

// {
//   責務: [SplitRecord: 分割対象の1レコードと所属するゲームを表す],
//   フィールド: [record_id: レコードの一意な識別子] [game_id: 同じ対局をまとめる識別子]
// }
struct SplitRecord {
    std::string record_id;
    std::string game_id;
};

// {
//   責務: [SplitAssignment: レコードに割り当てた分割を表す],
//   フィールド: [record_id: レコードの識別子] [game_id: 所属するゲーム] [split: 割り当てた分割]
// }
struct SplitAssignment {
    std::string record_id;
    std::string game_id;
    SplitName split = SplitName::training;
};

// {
//   責務: [SplitResult: 分割結果と再現に必要な設定・件数を保持する],
//   フィールド: [seed: 抽選に使った乱数初期値] [ratios: 指定された比率] [assignments: record_id順の割り当て]
//              [game_counts: 分割ごとのゲーム数] [record_counts: 分割ごとのレコード数]
// }
struct SplitResult {
    std::uint64_t seed = 0;
    SplitRatios ratios{};
    std::vector<SplitAssignment> assignments;
    std::array<std::size_t, 3> game_counts{};
    std::array<std::size_t, 3> record_counts{};
};

// {
//   責務: [split_by_game: ゲーム単位でレコードを再現可能に分割する],
//   処理: [1: 比率とレコードを検証する] [2: ゲームIDをバイト順に整列する] [3: seedで並べ替えて累積比率で区切る]
//        [4: 各レコードへ所属ゲームの分割を割り当てる],
//   引数: [records: 分割対象のレコード] [seed: 抽選の乱数初期値] [ratios: 分割比率],
//   戻り値: [result: 割り当てと件数],
//   エラー: [比率の合計が1でない、負・非有限、空のID、重複するrecord_idならinvalid_argument]
// }
SplitResult split_by_game(std::span<const SplitRecord> records, std::uint64_t seed, const SplitRatios& ratios);

// {
//   責務: [validate_split_result: 分割結果にリークや件数の不整合がないか検査する],
//   処理: [1: record_idの重複を検査する] [2: 同じゲームが複数の分割に入っていないか検査する]
//        [3: 件数の合計が割り当て数と一致するか検査する],
//   引数: [result: 検査する分割結果],
//   戻り値: [],
//   エラー: [不整合があればruntime_error]
// }
void validate_split_result(const SplitResult& result);

// {
//   責務: [validate_split_coverage: 分割結果が入力レコードを過不足なく1回ずつ割り当てているか検査する（#42）],
//   処理: [1: 結果の件数と入力の件数を比べる] [2: 入力のrecord_idの重複を検査する]
//        [3: 入力の各レコードが結果に1回ずつ現れ、所属ゲームIDが一致するか検査する],
//   引数: [records: 分割前の入力レコード] [result: 検査する分割結果],
//   戻り値: [],
//   エラー: [欠落・余分・重複・ゲームIDの不一致があればruntime_error]
// }
void validate_split_coverage(std::span<const SplitRecord> records, const SplitResult& result);

// {
//   責務: [split_name_to_string: 分割名を保存形式の文字列へ変換する],
//   処理: [1: 列挙値に対応する文字列を返す],
//   引数: [name: 分割名],
//   戻り値: [text: "training"、"validation"、"test"のいずれか]
// }
std::string split_name_to_string(SplitName name);

// {
//   責務: [to_manifest_json: 分割結果を再現用のJSON文字列にする],
//   処理: [1: seedと比率と件数を書く] [2: 分割ごとのゲームID一覧を整列順に書く] [3: 文字列をJSONとして安全にエスケープする],
//   引数: [result: 分割結果],
//   戻り値: [json: 改行を含まないJSON文字列],
//   副作用: [なし]
// }
std::string to_manifest_json(const SplitResult& result);

// {
//   責務: [write_manifest: 分割結果のマニフェストを出力ストリームへ1行のJSONとして書く（#42）],
//   処理: [1: to_manifest_jsonで文字列を作る] [2: 末尾に改行を付けて出力へ書く] [3: 保存先とファイル名は決めない],
//   引数: [out: 書き込み先のストリーム] [result: 分割結果],
//   戻り値: [],
//   副作用: [outへの書き込み],
//   エラー: [書き込みに失敗してもストリームの状態でのみ報告し、例外は送出しない],
//   補足: [ファイルへの保存はストリームを渡す呼び出し側が行う]
// }
void write_manifest(std::ostream& out, const SplitResult& result);

} // namespace kadoka::dataset
