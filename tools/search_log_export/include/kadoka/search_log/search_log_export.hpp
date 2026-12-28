#pragma once

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::search_log {

// 出力の schema 名（1行目の "schema" に書く版付き識別子）
inline constexpr std::string_view kSearchLogTeacherSchema = "kadoka.search_log_teacher.v1";

/*
{
  "責務": "SearchResult: 探索ノードの結果（先手・後手の視点ではなく、ノードの手番側の視点）を表す",
  "値": {
    "win": "手番側の勝ち",
    "loss": "手番側の負け",
    "draw": "引き分け",
    "unknown": "結果が未確定（探索途中・打ち切り）"
  }
}
*/
enum class SearchResult : std::uint8_t {
    win,
    loss,
    draw,
    unknown,
};

/*
{
  "責務": "SearchLogPosition: 教師候補の局面を表す",
  "フィールド": {
    "position_identity": "局面の識別子（不透明な文字列。空は不可）",
    "sfen": "局面のSFEN表記（空は不可）"
  }
}
*/
struct SearchLogPosition {
    std::string position_identity{};
    std::string sfen{};
};

/*
{
  "責務": "SearchLogCandidate: 探索後の候補手1つ分の統計を表す",
  "フィールド": {
    "move_usi": "USI形式の着手（通常・成り・駒打ちのみ受け付ける）",
    "visits": "この手の訪問回数",
    "prior": "事前確率（有限で0以上1以下。探索が持たない場合は未設定とし、出力は null）",
    "post_search_value": "探索後の評価値（有限で-1以上1以下。手番側の視点）"
  }
}
*/
struct SearchLogCandidate {
    std::string move_usi{};
    std::uint64_t visits{0};
    std::optional<double> prior{};
    double post_search_value{0.0};
};

/*
{
  "責務": "SearchLogAlgorithm: 探索を行った方式の名前と版を表す",
  "フィールド": {
    "name": "方式の名前（空は不可）",
    "version": "方式の版（空は不可）"
  }
}
*/
struct SearchLogAlgorithm {
    std::string name{};
    std::string version{};
};

/*
{
  "責務": "SearchLogProvenance: 教師候補の由来を表す",
  "フィールド": {
    "source": "統計の出所（self・league・external・human・imported_model のいずれか）",
    "run_id": "探索を行った実行の識別子（空は不可）"
  },
  "補足": ["由来が無い記録は出力しない（出所消失の防止）"]
}
*/
struct SearchLogProvenance {
    std::string source{};
    std::string run_id{};
};

/*
{
  "責務": "SearchLogRecord: 探索の1ノード分を教師候補の入力として表す",
  "フィールド": {
    "position": "局面",
    "depth": "探索木での深さ（根は0）",
    "result": "ノードの結果",
    "post_search_value": "探索後のノードの評価値（有限で-1以上1以下）",
    "candidates": "候補手の一覧（1件以上。同じ着手は1回だけ）",
    "algorithm": "探索方式の名前と版",
    "provenance": "由来"
  }
}
*/
struct SearchLogRecord {
    SearchLogPosition position{};
    std::uint32_t depth{0};
    SearchResult result{SearchResult::unknown};
    double post_search_value{0.0};
    std::vector<SearchLogCandidate> candidates{};
    SearchLogAlgorithm algorithm{};
    SearchLogProvenance provenance{};
};

/*
{
  "責務": "search_result_name: 結果を出力用の名前へ変換する",
  "処理": ["結果に対応する名前（win・loss・draw・unknown）を返す"],
  "引数": { "result": "変換する結果" },
  "戻り値": { "name": "出力用の名前" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "定義されていない値が渡された場合" }
}
*/
[[nodiscard]] std::string_view search_result_name(SearchResult result);

/*
{
  "責務": "validate_search_log_record: 記録が教師候補の規則を満たすか検査する",
  "処理": [
    "結果が定義された値（win・loss・draw・unknown）のいずれかであることを確認する",
    "局面・方式・由来の文字列が空でなく、UTF-8の正しい文字列で制御文字を含まないことを確認する",
    "由来の出所が定められた名前のいずれかであることを確認する",
    "評価値が有限かつ-1以上1以下であることを確認する",
    "候補が1件以上あり、着手がUSI形式で重複しないことを確認し、事前確率がある場合は有限かつ0以上1以下であることを確認する"
  ],
  "引数": { "record": "検査する記録" },
  "戻り値": { "なし": "問題が無ければ何も返さない" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上記のいずれかの規則に違反する場合（違反の内容を文言に含む）" }
}
*/
void validate_search_log_record(const SearchLogRecord& record);

/*
{
  "責務": "to_teacher_json_line: 検査済みの記録を教師候補の1行JSONへ変換する",
  "処理": [
    "validate_search_log_record で検査する",
    "候補を訪問回数の多い順、同数なら着手の文字列順に並べる",
    "固定の順序のキーで1行のJSON文字列を組み立てる（末尾の改行は付けない）"
  ],
  "引数": { "record": "変換する記録" },
  "戻り値": { "line": "1行のJSON文字列" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "記録が検査に通らない場合" },
  "補足": ["数値は小数点を . にしたロケール非依存の形式で、往復に十分な桁数で書く"]
}
*/
[[nodiscard]] std::string to_teacher_json_line(const SearchLogRecord& record);

/*
{
  "責務": "write_teacher_jsonl: 記録の一覧を JSON Lines として出力ストリームへ書く",
  "処理": [
    "全記録を先に1行ずつ変換し、どれか1件でも検査に通らなければ何も書かない",
    "変換した行を入力の順に、1行ずつ改行付きで書く",
    "最後にフラッシュし、ストリームの状態で書き込みの成否を確認する"
  ],
  "引数": { "output": "書き込み先", "records": "出力する記録の一覧（空でもよい）" },
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "output へ行を書き込む",
  "エラー": {
    "std::invalid_argument": "いずれかの記録が検査に通らない場合（この時は書き込まない）",
    "std::runtime_error": "書き込みに失敗した場合（途中まで書かれていることがある）"
  }
}
*/
void write_teacher_jsonl(std::ostream& output, const std::vector<SearchLogRecord>& records);

} // namespace kadoka::shogi::search_log
