#include "kadoka/json/json_document.hpp"
#include "kadoka/search_log/search_log_export.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::shogi::json::Kind;
using kadoka::shogi::json::Node;
using kadoka::shogi::search_log::SearchLogCandidate;
using kadoka::shogi::search_log::SearchLogRecord;
using kadoka::shogi::search_log::SearchResult;

/*
{
  "責務": "check: 条件がfalseならテストを失敗させる",
  "処理": ["条件を確認し、falseなら失敗理由を例外で通知する"],
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "条件がfalseの場合" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "expect_invalid: 処理が std::invalid_argument を送出することを確認する",
  "処理": ["処理を実行し、invalid_argument が出なければ失敗させる"],
  "引数": { "action": "実行する処理", "message": "失敗理由" },
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "例外が送出されなかった、または別の例外だった場合" }
}
*/
template <typename Action> void expect_invalid(Action&& action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, message);
}

/*
{
  "責務": "make_record: 全項目が妥当な検査用の記録を作る",
  "処理": ["局面・方式・由来と、2手の候補を設定する"],
  "引数": {},
  "戻り値": { "record": "検査用の記録" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
SearchLogRecord make_record() {
    SearchLogRecord record{};
    record.position.position_identity = "pos-1";
    record.position.sfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
    record.depth = 2;
    record.result = SearchResult::win;
    record.post_search_value = 0.25;
    record.candidates = {
        SearchLogCandidate{"7g7f", 10, 0.5, 0.125},
        SearchLogCandidate{"2g2f", 30, 0.25, -0.5},
    };
    record.algorithm.name = "uct";
    record.algorithm.version = "1";
    record.provenance.source = "self";
    record.provenance.run_id = "run-47";
    return record;
}

/*
{
  "責務": "parse_line: 1行のJSONを解析し、ルートのオブジェクトを返す",
  "処理": ["解析器で解析し、ルートがオブジェクトであることを確認する"],
  "引数": { "line": "1行のJSON文字列" },
  "戻り値": { "root": "解析したルートのノード" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "解析できない、またはルートがオブジェクトでない場合" }
}
*/
Node parse_line(const std::string& line) {
    Node root = kadoka::shogi::json::parse(line);
    check(root.kind == Kind::Object, "出力のルートはオブジェクトである必要があります");
    return root;
}

/*
{
  "責務": "test_schema_keys: 出力のキーが固定の順序で並ぶことを確認する",
  "処理": ["ルートのキー順を比べる", "候補の要素のキーを確認する"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "キーの並びが仕様と違う場合" }
}
*/
void test_schema_keys() {
    const Node root = parse_line(kadoka::shogi::search_log::to_teacher_json_line(make_record()));
    const std::vector<std::string> expected{"schema",     "position",  "depth",     "result", "post_search_value",
                                            "candidates", "algorithm", "provenance"};
    check(root.keys == expected, "ルートのキー順が仕様と違います");
    check(root.find("schema")->text == std::string(kadoka::shogi::search_log::kSearchLogTeacherSchema),
          "schema の値が違います");
    const Node* candidate = &root.find("candidates")->values.front();
    const std::vector<std::string> candidate_keys{"move_usi", "visits", "prior", "post_search_value"};
    check(candidate->keys == candidate_keys, "候補のキー順が仕様と違います");
    check(root.find("provenance")->find("source")->text == "self", "provenance.source が残っていません");
    check(root.find("provenance")->find("run_id")->text == "run-47", "provenance.run_id が残っていません");
}

/*
{
  "責務": "test_candidate_order: 候補を訪問回数の多い順、同数なら着手の文字列順に並べる",
  "処理": ["同数の候補を含む入力を変換し、並びを確認する"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "並びが仕様と違う場合" }
}
*/
void test_candidate_order() {
    SearchLogRecord record = make_record();
    record.candidates = {
        SearchLogCandidate{"8h2b+", 5, 0.1, 0.0},
        SearchLogCandidate{"P*5e", 9, 0.1, 0.0},
        SearchLogCandidate{"2g2f", 5, 0.1, 0.0},
    };
    const Node root = parse_line(kadoka::shogi::search_log::to_teacher_json_line(record));
    const auto& candidates = root.find("candidates")->values;
    check(candidates.size() == 3, "候補の件数が違います");
    check(candidates[0].find("move_usi")->text == "P*5e", "訪問回数の多い候補が先頭ではありません");
    check(candidates[1].find("move_usi")->text == "2g2f", "同数の候補は文字列順である必要があります");
    check(candidates[2].find("move_usi")->text == "8h2b+", "成りの候補の並びが違います");
}

/*
{
  "責務": "test_round_trip_values: 数値と文字列が解析後に元の値へ戻ることを確認する",
  "処理": ["制御文字・引用符・バックスラッシュを含む文字列と、桁の多い小数を変換して戻す"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "値が戻らない場合" }
}
*/
void test_round_trip_values() {
    SearchLogRecord record = make_record();
    record.position.sfen = "a\"b\\c";
    record.post_search_value = 0.1;
    record.candidates[0].prior = 1.0 / 3.0;
    const Node root = parse_line(kadoka::shogi::search_log::to_teacher_json_line(record));
    check(root.find("position")->find("sfen")->text == "a\"b\\c", "引用符とバックスラッシュが戻りません");
    check(std::stod(root.find("post_search_value")->text) == 0.1, "評価値が往復しません");
    bool found = false;
    for (const Node& candidate : root.find("candidates")->values) {
        if (candidate.find("move_usi")->text == "7g7f") {
            found = true;
            check(std::stod(candidate.find("prior")->text) == 1.0 / 3.0, "事前確率が往復しません");
            check(candidate.find("visits")->text == "10", "訪問回数が違います");
        }
    }
    check(found, "変換した候補が見つかりません");
}

/*
{
  "責務": "test_accepts_boundaries: 境界値と駒打ち・成りの着手を受け付けることを確認する",
  "処理": ["評価値の±1、事前確率の0と1、駒打ち・成りの形を変換する"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "境界値が拒否された場合" }
}
*/
void test_accepts_boundaries() {
    SearchLogRecord record = make_record();
    record.post_search_value = -1.0;
    record.candidates = {
        SearchLogCandidate{"P*5e", 1, 0.0, 1.0},
        SearchLogCandidate{"1a1b+", 2, 1.0, -1.0},
    };
    kadoka::shogi::search_log::validate_search_log_record(record);
    const std::string line = kadoka::shogi::search_log::to_teacher_json_line(record);
    check(parse_line(line).find("result")->text == "win", "結果の名前が違います");
}

/*
{
  "責務": "test_accepts_all_sources: 定められた5つの出所をすべて受け付け、provenance の値を出力に残すことを確認する",
  "処理": ["self・league・external・human・imported_model のそれぞれで検査と変換を行い、出力の source を比べる"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "いずれかの出所が拒否された、または出力の値が違う場合" }
}
*/
void test_accepts_all_sources() {
    for (const char* source : {"self", "league", "external", "human", "imported_model"}) {
        SearchLogRecord record = make_record();
        record.provenance.source = source;
        kadoka::shogi::search_log::validate_search_log_record(record);
        const Node root = parse_line(kadoka::shogi::search_log::to_teacher_json_line(record));
        check(root.find("provenance")->find("source")->text == source, "出所の値が出力に残っていません");
    }
}

/*
{
  "責務": "test_multibyte_round_trip: 日本語の局面識別子が UTF-8 のまま出力され、解析後に元の文字列へ戻ることを確認する",
  "処理": ["多バイト文字を含む局面識別子と実行の識別子を変換し、解析結果を比べる"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "文字列が戻らない場合" }
}
*/
void test_multibyte_round_trip() {
    SearchLogRecord record = make_record();
    record.position.position_identity = "局面-歩交換";
    record.provenance.run_id = "実行-47";
    const Node root = parse_line(kadoka::shogi::search_log::to_teacher_json_line(record));
    check(root.find("position")->find("position_identity")->text == "局面-歩交換", "局面識別子が戻りません");
    check(root.find("provenance")->find("run_id")->text == "実行-47", "実行の識別子が戻りません");
}

/*
{
  "責務": "test_rejects_invalid_records: 規則に違反する記録を invalid_argument で拒否することを確認する",
  "処理": ["空の項目・不正な着手・重複・範囲外の値・不正な由来を1件ずつ変換する"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "違反が受け付けられた場合" }
}
*/
void test_rejects_invalid_records() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    SearchLogRecord record = make_record();
    record.provenance.run_id.clear();
    expect_invalid([&] { static_cast<void>(kadoka::shogi::search_log::to_teacher_json_line(record)); },
                   "由来の run_id が空でも通りました");

    record = make_record();
    record.provenance.source = "unknown";
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "未知の出所を通しました");

    record = make_record();
    record.provenance.source.clear();
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "空の出所を通しました");

    record = make_record();
    record.result = static_cast<SearchResult>(7);
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); },
                   "定義外の探索結果を通しました");

    record = make_record();
    record.position.sfen.clear();
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "空の sfen を通しました");

    record = make_record();
    record.algorithm.version.clear();
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "空の版を通しました");

    record = make_record();
    record.position.sfen = std::string("a\tb");
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "制御文字を通しました");

    record = make_record();
    record.position.sfen = std::string("\xff", 1);
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "不正な UTF-8 を通しました");

    record = make_record();
    record.candidates.clear();
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "候補0件を通しました");

    for (const char* bad_move : {"7g7", "0g7f", "7g7f++", "X*5e", "p*5e", "5e"}) {
        record = make_record();
        record.candidates[0].move_usi = bad_move;
        expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); },
                       "不正な USI 着手を通しました");
    }

    record = make_record();
    record.candidates[1].move_usi = "7g7f";
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "重複した着手を通しました");

    record = make_record();
    record.candidates[0].prior = 1.5;
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "事前確率1超えを通しました");

    record = make_record();
    record.candidates[0].prior = nan;
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); }, "NaNの事前確率を通しました");

    record = make_record();
    record.candidates[0].post_search_value = 1.01;
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); },
                   "候補の評価値の範囲外を通しました");

    record = make_record();
    record.post_search_value = inf;
    expect_invalid([&] { kadoka::shogi::search_log::validate_search_log_record(record); },
                   "無限大の評価値を通しました");
}

/*
{
  "責務": "test_jsonl_all_or_nothing: 複数件の出力は、途中の1件が不正なら何も書かないことを確認する",
  "処理": ["正しい2件を書けることを確かめ、3件目が不正な場合は出力が空のままであることを確認する"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "出力の件数や空の判定が仕様と違う場合" }
}
*/
void test_jsonl_all_or_nothing() {
    std::ostringstream good;
    kadoka::shogi::search_log::write_teacher_jsonl(good, {make_record(), make_record()});
    const std::string text = good.str();
    check(std::count(text.begin(), text.end(), '\n') == 2, "JSON Lines の行数が違います");
    check(text.back() == '\n', "行末に改行がありません");

    SearchLogRecord bad = make_record();
    bad.provenance.run_id.clear();
    std::ostringstream partial;
    expect_invalid([&] { kadoka::shogi::search_log::write_teacher_jsonl(partial, {make_record(), bad}); },
                   "不正な記録を含む出力が拒否されません");
    check(partial.str().empty(), "拒否された出力に途中の行が残りました");

    std::ostringstream empty;
    kadoka::shogi::search_log::write_teacher_jsonl(empty, {});
    check(empty.str().empty(), "空の一覧で出力が発生しました");
}

/*
{
  "責務": "test_missing_prior_is_null: 事前確率が無い候補は null と出力し、0 の候補と区別することを確認する",
  "処理": ["未設定の候補と0の候補を変換し、値の種類を比べる"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "未設定と0が区別されない場合" }
}
*/
void test_missing_prior_is_null() {
    SearchLogRecord record = make_record();
    record.candidates = {
        SearchLogCandidate{"7g7f", 2, std::nullopt, 0.0},
        SearchLogCandidate{"2g2f", 1, 0.0, 0.0},
    };
    const Node root = parse_line(kadoka::shogi::search_log::to_teacher_json_line(record));
    const auto& candidates = root.find("candidates")->values;
    check(candidates[0].find("prior")->kind == Kind::Null, "未設定の事前確率が null ではありません");
    check(candidates[1].find("prior")->kind == Kind::Number, "0の事前確率が数値ではありません");
}

/*
{
  "責務": "test_write_failure: 書き込めないストリームへの出力が例外になることを確認する",
  "処理": ["失敗状態のストリームへ1件書き、runtime_error を確認する"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "失敗が通知されない場合" }
}
*/
void test_write_failure() {
    std::ostringstream broken;
    broken.setstate(std::ios::badbit);
    bool rejected = false;
    try {
        kadoka::shogi::search_log::write_teacher_jsonl(broken, {make_record()});
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "書き込み失敗が通知されません");
}

/*
{
  "責務": "test_result_names: 探索結果の名前が仕様どおりであることを確認する",
  "処理": ["4つの結果の名前を比べる"],
  "引数": {},
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "名前が違う場合" }
}
*/
void test_result_names() {
    using kadoka::shogi::search_log::search_result_name;
    check(search_result_name(SearchResult::win) == "win", "win の名前が違います");
    check(search_result_name(SearchResult::loss) == "loss", "loss の名前が違います");
    check(search_result_name(SearchResult::draw) == "draw", "draw の名前が違います");
    check(search_result_name(SearchResult::unknown) == "unknown", "unknown の名前が違います");
    expect_invalid([&] { static_cast<void>(search_result_name(static_cast<SearchResult>(7))); },
                   "定義外の探索結果の名前を返しました");
}

} // namespace

int main() {
    try {
        test_schema_keys();
        test_candidate_order();
        test_round_trip_values();
        test_accepts_boundaries();
        test_accepts_all_sources();
        test_multibyte_round_trip();
        test_rejects_invalid_records();
        test_jsonl_all_or_nothing();
        test_result_names();
        test_missing_prior_is_null();
        test_write_failure();
    } catch (const std::exception& error) {
        std::cerr << "search_log_export_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
