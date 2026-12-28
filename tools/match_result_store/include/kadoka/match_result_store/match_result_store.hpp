#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::match_result_store {

// {
//   責務: [TimeConfig: 対局の持ち時間と、秒読みまたは一手時間の設定を表す]
//   フィールド: [main_ms: 持ち時間（ミリ秒）] [byoyomi_ms: 秒読み（ミリ秒）] [per_move_ms: 一手時間（ミリ秒）]
//   補足: [byoyomi_ms と per_move_ms はどちらか一方だけが値を持つ]
// }
struct TimeConfig {
    std::uint64_t main_ms = 0;
    std::optional<std::uint64_t> byoyomi_ms;
    std::optional<std::uint64_t> per_move_ms;
};

// {
//   責務: [MatchResult: 対局結果を表す。保存形式では文字列で書く]
//   値: [win_sente: 先手勝ち] [win_gote: 後手勝ち] [draw: 引き分け] [incomplete: 未完了]
// }
enum class MatchResult { win_sente, win_gote, draw, incomplete };

// {
//   責務: [MatchRecord: 1局の対局結果と、GameRecordへの参照を表す]
//   フィールド: [match_id: 対局の一意なID] [sente: 先手の参加者ID] [gote: 後手の参加者ID]
//   [time_config: 持ち時間の設定] [result: 対局結果] [record_reference: GameRecordのgame_id（26文字のcanonical ULID）]
//   補足: [record_referenceはis_valid_ulidを満たす必要がある]
//   [match_rulesとmatch_rules_hashは対局規則の実効値と識別子。両方空（旧形式）か、両方が整合する値]
// }
struct MatchRecord {
    std::string match_id;
    std::string sente;
    std::string gote;
    TimeConfig time_config;
    MatchResult result = MatchResult::incomplete;
    std::string record_reference;
    std::string match_rules{};
    std::string match_rules_hash{};
};

// {
//   責務: [validate_match_record: 対局レコードの必須項目と整合性を検査する]
//   処理: [1: 必須項目の空を検査する] [2: 先手と後手が異なることを検査する] [3: 持ち時間の種類が一つだけであることを検査する] [4: record_referenceがGameRecordのgame_id（canonical ULID）であることを検査する]
//   引数: [record: 検査する対局レコード]
//   戻り値: [なし: 違反がなければ何もしない]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 違反があるとき]
// }
void validate_match_record(const MatchRecord& record);

// {
//   責務: [serialize_match_record: 対局レコードを1行のJSONへ変換する]
//   処理: [1: validate_match_recordで検査する] [2: キー順を固定してJSONを組み立てる] [3: 文字列をエスケープする]
//   引数: [record: 変換する対局レコード]
//   戻り値: [改行を含まない1行のJSON文字列]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 検査に失敗したとき]
// }
std::string serialize_match_record(const MatchRecord& record);

// {
//   責務: [parse_match_record: 1行のJSONを対局レコードへ変換する]
//   処理: [1: JSONとして解析する] [2: キーと型を検査する] [3: 結果文字列を変換する] [4: validate_match_recordで検査する]
//   引数: [line: 1行のJSON文字列]
//   戻り値: [復元した対局レコード]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 形式不正、未知のキーや結果文字列、検査違反のとき]
// }
MatchRecord parse_match_record(const std::string& line);

// {
//   責務: [MatchResultStore: JSON Linesの保存先に対局結果を追記し、読み戻す]
//   フィールド: [path_: 保存先ファイルのパス]
//   補足: [1行に1対局。match_idは保存先の中で一意]
// }
class MatchResultStore {
  public:
    // {
    //   責務: [MatchResultStore: 保存先のパスを記録する]
    //   引数: [path: JSON Linesの保存先ファイル（無くても良い。append時に作る）]
    //   副作用: [なし。ファイルは開かない]
    // }
    explicit MatchResultStore(std::filesystem::path path);

    // {
    //   責務: [append: 対局レコードを検証して1行追記する]
    //   処理: [1: validate_match_recordで検査する] [2: 既存のmatch_idと重複しないか確かめる] [3: 1行のJSONとして追記する]
    //   引数: [record: 追記する対局レコード]
    //   戻り値: [なし]
    //   副作用: [保存先ファイルへ1行追記し、無ければ作る]
    //   エラー: [std::invalid_argument: 検査違反、match_id重複、既存内容の形式不正のとき] [std::runtime_error: ファイルを開けないとき]
    // }
    void append(const MatchRecord& record);

    // {
    //   責務: [load: 保存先の全対局レコードを読み込む]
    //   処理: [1: ファイルが無ければ空を返す] [2: 行ごとにparse_match_recordする] [3: match_idの重複を検査する]
    //   引数: なし
    //   戻り値: [保存順の対局レコード一覧]
    //   副作用: [なし]
    //   エラー: [std::invalid_argument: 形式不正、または重複match_idがあるとき] [std::runtime_error: ファイルを開けないとき]
    // }
    [[nodiscard]] std::vector<MatchRecord> load() const;

  private:
    std::filesystem::path path_;
};

} // namespace kadoka::match_result_store
