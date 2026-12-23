#include "kadoka/technique_manifest/technique_manifest.hpp"

#include <cstddef>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::technique::Classification;
using kadoka::technique::Cost;
using kadoka::technique::deserialize_manifest;
using kadoka::technique::ExperimentEvidence;
using kadoka::technique::ReviewStatus;
using kadoka::technique::serialize_manifest;
using kadoka::technique::TechniqueManifest;
using kadoka::technique::validate_manifest;

/*
{
  "責務": { "require": "回帰条件を評価し、偽なら失敗理由を送出する" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "expect_throws": "処理が指定した例外を送出することを確認する" },
  "処理": ["処理を実行する", "指定した型の例外なら成功とする", "例外が出ない、または別の型なら失敗とする"],
  "引数": { "action": "検査する処理", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "例外が出ない、または別の型の例外が出た" }
}
*/
template <typename Exception, typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (...) {
        throw std::runtime_error(message + ": 想定と違う種類の例外が出ました");
    }
    throw std::runtime_error(message + ": 例外が出ませんでした");
}

/*
{
  "責務": { "read_example": "例の Manifest ファイルを文字列として読む" },
  "引数": { "name": "examples 配下のファイル名" },
  "戻り値": { "text": "ファイルの内容" },
  "エラー": { "std::runtime_error": "ファイルを開けない" }
}
*/
std::string read_example(const std::string& name) {
    const std::string path = std::string(KADOKA_TECHNIQUE_EXAMPLE_DIR) + "/" + name;
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("例を開けません: " + path);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "load_example": "例の Manifest を読み込み、検査済みの値として返す" },
  "引数": { "name": "examples 配下のファイル名" },
  "戻り値": { "manifest": "読み込んだ Manifest" }
}
*/
TechniqueManifest load_example(const std::string& name) {
    return deserialize_manifest(read_example(name));
}

/*
{
  "責務": { "replace_once": "JSON 文字列の中の部分文字列を1つだけ置き換える（試験の不正入力を作る）" },
  "引数": { "text": "元の文字列", "from": "置き換える文字列", "to": "置き換え後の文字列" },
  "戻り値": { "text": "置き換えた文字列" },
  "エラー": { "std::runtime_error": "置き換える文字列が無い" }
}
*/
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const auto position = text.find(from);
    if (position == std::string::npos)
        throw std::runtime_error("試験の置換対象が見つかりません: " + from);
    text.replace(position, from.size(), to);
    return text;
}

/*
{
  "責務": { "read_manifest": "JSON 文字列を読み込み、戻り値を捨てる（読み込みの成否だけを試験に使う）" },
  "引数": { "text": "読み込む JSON 文字列" },
  "エラー": { "std::runtime_error": "読み込みに失敗した" }
}
*/
void read_manifest(const std::string& text) {
    static_cast<void>(deserialize_manifest(text));
}

/*
{
  "責務": { "test_examples_are_valid": "例の Manifest が検査を通り、書き出しと再読込で同じ内容になることを確かめる" },
  "処理": ["各例を読み込む", "検査違反が無いことを確かめる", "書き出して再読込し、2回目の書き出し結果と一致することを確かめる"]
}
*/
void test_examples_are_valid() {
    const std::vector<std::string> names{"alpha_beta_pure.json", "td_learning_learning.json",
                                         "linear_evaluation_reference.json"};
    for (const auto& name : names) {
        const auto manifest = load_example(name);
        require(validate_manifest(manifest).empty(), name + " must pass validation");
        const auto first = serialize_manifest(manifest);
        const auto second = serialize_manifest(deserialize_manifest(first));
        require(first == second, name + " must round-trip to the same JSON");
    }
}

/*
{
  "責務": { "test_validation_rules": "検査規則の違反をそれぞれ検出することを確かめる" },
  "処理": ["正しい例を基にして1項目ずつ違反を作る", "違反が検出されることを確かめる"]
}
*/
void test_validation_rules() {
    const auto base = load_example("alpha_beta_pure.json");
    const auto learning = load_example("td_learning_learning.json");
    const auto reference = load_example("linear_evaluation_reference.json");

    auto broken = base;
    broken.format = "kadoka.technique_manifest.v0";
    require(!validate_manifest(broken).empty(), "wrong format must be rejected");

    broken = base;
    broken.technique_id = "Search.AlphaBeta";
    require(!validate_manifest(broken).empty(), "uppercase technique_id must be rejected");

    broken = base;
    broken.version = "1.0";
    require(!validate_manifest(broken).empty(), "two-part version must be rejected");

    broken = base;
    broken.applicable_games.clear();
    require(!validate_manifest(broken).empty(), "empty applicable_games must be rejected");

    broken = base;
    broken.applicable_games.push_back(broken.applicable_games.front());
    require(!validate_manifest(broken).empty(), "duplicate applicable_games must be rejected");

    broken = base;
    broken.variants.clear();
    require(!validate_manifest(broken).empty(), "empty variants must be rejected");

    broken = base;
    broken.variants.front().name = "CPU Light";
    require(!validate_manifest(broken).empty(), "variant name with space must be rejected");

    broken = base;
    broken.variants.push_back(broken.variants.front());
    require(!validate_manifest(broken).empty(), "duplicate variant name must be rejected");

    broken = base;
    broken.classification = Classification::learning;
    require(!validate_manifest(broken).empty(), "learning class without carry_over must be rejected");

    broken = learning;
    broken.classification = Classification::pure;
    require(!validate_manifest(broken).empty(), "carry_over with non-learning class must be rejected");

    broken = learning;
    broken.trainer_ref.reset();
    require(!validate_manifest(broken).empty(), "carry_over without trainer must be rejected");

    broken = learning;
    broken.training_required = false;
    broken.training_cost = Cost::none;
    require(!validate_manifest(broken).empty(), "carry_over without training must be rejected");

    broken = learning;
    broken.checkpoint_support.supported = false;
    broken.checkpoint_support.required = false;
    require(!validate_manifest(broken).empty(), "carry_over without checkpoint support must be rejected");

    broken = base;
    broken.training_cost = Cost::low;
    require(!validate_manifest(broken).empty(), "training cost without training must be rejected");

    broken = reference;
    broken.checkpoint_support.supported = false;
    require(!validate_manifest(broken).empty(), "required checkpoint without support must be rejected");

    broken = base;
    broken.trainer_ref = "Trainer";
    require(!validate_manifest(broken).empty(), "malformed trainer_ref must be rejected");

    broken = base;
    broken.io_contract.input.push_back("board");
    require(!validate_manifest(broken).empty(), "io item outside fixed set must be rejected");

    broken = base;
    broken.io_contract.output.clear();
    require(!validate_manifest(broken).empty(), "empty io output must be rejected");

    broken = base;
    broken.adapter_capabilities.push_back("legal_moves");
    require(!validate_manifest(broken).empty(), "duplicate adapter capability must be rejected");

    broken = base;
    broken.strengths.push_back("");
    require(!validate_manifest(broken).empty(), "empty strength item must be rejected");

    broken = base;
    broken.strengths.push_back("bad \xff utf8");
    require(!validate_manifest(broken).empty(), "invalid UTF-8 must be rejected");

    broken = base;
    broken.source.license.clear();
    require(!validate_manifest(broken).empty(), "empty license must be rejected");

    broken = base;
    broken.experiment_evidence.push_back(ExperimentEvidence{"", "summary"});
    require(!validate_manifest(broken).empty(), "empty evidence id must be rejected");

    broken = base;
    broken.experiment_evidence.push_back(ExperimentEvidence{"exp-1", "a"});
    broken.experiment_evidence.push_back(ExperimentEvidence{"exp-1", "b"});
    require(!validate_manifest(broken).empty(), "duplicate evidence id must be rejected");

    broken = base;
    broken.cross_game_review_status = ReviewStatus::adopted;
    require(!validate_manifest(broken).empty(), "adopted without evidence must be rejected");

    broken = base;
    broken.cross_game_review_status = ReviewStatus::adopted;
    broken.experiment_evidence.push_back(ExperimentEvidence{"exp-1", "league pass"});
    require(validate_manifest(broken).empty(), "adopted with evidence must pass");
}

/*
{
  "責務": { "test_round_trip_escapes": "特殊文字と日本語を含む文字列が書き出しと再読込で保たれることを確かめる" },
  "処理": ["制御文字・引用符・逆スラッシュ・日本語を含む項目を作る", "書き出して再読込する", "項目が一致することを確かめる"]
}
*/
void test_round_trip_escapes() {
    auto manifest = load_example("alpha_beta_pure.json");
    manifest.strengths = {"quote \" and backslash \\", "tab\tnewline\nreturn\r", "日本語の説明", "control \x01 char"};
    const auto restored = deserialize_manifest(serialize_manifest(manifest));
    require(restored.strengths == manifest.strengths, "strings must survive escape and parse");
    require(restored.source.reference == manifest.source.reference, "reference must survive round trip");
}

/*
{
  "責務": { "test_reader_rejects_bad_input": "不正な JSON と未知の項目・型・値・検査違反を読み込みで拒否することを確かめる" },
  "処理": ["構文エラー、重複キー、未知の項目、欠落、型の違い、未知の列挙値、検査違反を順に与える", "すべて runtime_error になることを確かめる"]
}
*/
void test_reader_rejects_bad_input() {
    const auto base_text = serialize_manifest(load_example("alpha_beta_pure.json"));

    expect_throws<std::runtime_error>([] { static_cast<void>(deserialize_manifest("{")); }, "syntax error");
    expect_throws<std::runtime_error>(
        [] { static_cast<void>(deserialize_manifest("{\"format\":\"a\",\"format\":\"b\"}")); }, "duplicate key");
    expect_throws<std::runtime_error>([&] { read_manifest(replace_once(base_text, "{", "{\"extra\":1,")); },
                                      "unknown field");
    expect_throws<std::runtime_error>([&] { read_manifest(replace_once(base_text, "\"roles\":", "\"rolesX\":")); },
                                      "missing field");
    expect_throws<std::runtime_error>(
        [&] { read_manifest(replace_once(base_text, "\"training_required\":false", "\"training_required\":\"no\"")); },
        "wrong type");
    expect_throws<std::runtime_error>(
        [&] { read_manifest(replace_once(base_text, "\"layer\":\"full\"", "\"layer\":\"half\"")); },
        "unknown enum value");
    expect_throws<std::runtime_error>(
        [&] { read_manifest(replace_once(base_text, "\"learning\":\"none\"", "\"learning\":\"carry_over\"")); },
        "validation violation");
    expect_throws<std::runtime_error>(
        [] { static_cast<void>(deserialize_manifest(std::string((std::size_t{1} << 20) + 1, ' '))); },
        "input size limit");
}

/*
{
  "責務": { "test_writer_rejects_invalid": "検査に違反する Manifest を書き出さないことを確かめる" },
  "引数": { "なし": "試験の内部で不正な値を作る" },
  "エラー": { "std::invalid_argument": "書き出しが拒否されることを確かめる" }
}
*/
void test_writer_rejects_invalid() {
    auto broken = load_example("alpha_beta_pure.json");
    broken.technique_id = "invalid";
    expect_throws<std::invalid_argument>([&] { static_cast<void>(serialize_manifest(broken)); },
                                         "invalid manifest must not be written");
}

} // namespace

int main() {
    try {
        test_examples_are_valid();
        test_validation_rules();
        test_round_trip_escapes();
        test_reader_rejects_bad_input();
        test_writer_rejects_invalid();
    } catch (const std::exception& error) {
        std::cerr << "technique_manifest_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
