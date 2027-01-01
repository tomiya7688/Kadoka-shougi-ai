#include "kadoka/tsumeru/tsumeru_policy.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/*
{
  "責務": "失敗した契約検証を、位置と理由を持つ例外としてテスト失敗へ変換する",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "戻り値": "なし"
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "関数が std::invalid_argument を送出することを確かめる",
  "引数": { "action": "実行する処理" },
  "処理": ["処理を実行し、invalid_argument が出なければ失敗にする"],
  "戻り値": "なし"
}
*/
template <typename Action> void expect_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": "ノード上限と時間上限で探索が止まる条件を検査する",
  "処理": [
    "上限未満は Running、ノード上限到達は NodeLimit を返すことを確かめる",
    "時間上限到達は TimeLimit、時間の指定が無ければ時間では止まらないことを確かめる",
    "両方に達した時はノード上限を理由にすることを確かめる",
    "不正な上限と負の使用量は invalid_argument になることを確かめる"
  ]
}
*/
void test_decide_stop() {
    kadoka::tsumeru::TsumeruLimits limits;
    limits.node_limit = 100;
    limits.time_limit_ms = 500;
    using kadoka::tsumeru::StopReason;
    expect(kadoka::tsumeru::decide_stop(99, 499, limits) == StopReason::Running, "上限未満は Running のはず");
    expect(kadoka::tsumeru::decide_stop(100, 0, limits) == StopReason::NodeLimit, "ノード上限で NodeLimit のはず");
    expect(kadoka::tsumeru::decide_stop(0, 500, limits) == StopReason::TimeLimit, "時間上限で TimeLimit のはず");
    expect(kadoka::tsumeru::decide_stop(100, 500, limits) == StopReason::NodeLimit,
           "両方に達した時はノード上限を優先するはず");

    kadoka::tsumeru::TsumeruLimits no_time;
    no_time.node_limit = 10;
    no_time.time_limit_ms = std::nullopt;
    expect(kadoka::tsumeru::decide_stop(9, 1000000, no_time) == StopReason::Running,
           "時間制限が空なら時間では止まらないはず");

    expect_invalid([] { static_cast<void>(kadoka::tsumeru::decide_stop(0, 0, kadoka::tsumeru::TsumeruLimits{0, 10})); },
                   "node_limit が0なら例外のはず");
    expect_invalid([] { static_cast<void>(kadoka::tsumeru::decide_stop(0, 0, kadoka::tsumeru::TsumeruLimits{10, 0})); },
                   "time_limit_ms が0なら例外のはず");
    expect_invalid([&limits] { static_cast<void>(kadoka::tsumeru::decide_stop(-1, 0, limits)); },
                   "負のノード数は例外のはず");
    expect_invalid([&limits] { static_cast<void>(kadoka::tsumeru::decide_stop(0, -1, limits)); },
                   "負の経過時間は例外のはず");
}

/*
{
  "責務": "合法fallbackが番号順の最初の合法手を返し、無ければ空を返すことを確かめる",
  "処理": [
    "先頭が不正なら次の合法候補を返すことを確かめる",
    "全候補が不正なら空を返すことを確かめる",
    "候補が0なら判定せずに空を返すことを確かめる",
    "判定器が空なら invalid_argument になることを確かめる"
  ]
}
*/
void test_choose_legal_fallback() {
    const std::vector<bool> legal{false, false, true, true};
    const auto picked =
        kadoka::tsumeru::choose_legal_fallback(legal.size(), [&legal](std::size_t index) { return legal[index]; });
    expect(picked.has_value() && *picked == 2, "最初の合法候補 2 を返すはず");

    const std::vector<bool> none{false, false};
    expect(!kadoka::tsumeru::choose_legal_fallback(none.size(), [&none](std::size_t index) { return none[index]; })
                .has_value(),
           "合法候補が無ければ空のはず");

    std::size_t calls = 0;
    expect(!kadoka::tsumeru::choose_legal_fallback(0,
                                                   [&calls](std::size_t) {
                                                       ++calls;
                                                       return true;
                                                   })
                .has_value(),
           "候補が0なら空のはず");
    expect(calls == 0, "候補が0なら判定を呼ばないはず");

    expect_invalid(
        [] { static_cast<void>(kadoka::tsumeru::choose_legal_fallback(1, kadoka::tsumeru::LegalityCheck{})); },
        "判定器が空なら例外のはず");
}

/*
{
  "責務": "守備専用の依存が混入した時に検出し、独立な依存は通すことを確かめる",
  "処理": [
    "攻撃側だけの依存は independent になることを確かめる",
    "守備専用の依存を含むと forbidden に入り independent が false になることを確かめる",
    "禁止タグの一覧が katai を含むことを確かめる"
  ]
}
*/
void test_check_independent_dependencies() {
    const auto clean =
        kadoka::tsumeru::check_independent_dependencies({"kadoka_shogi_core", "kadoka_shogi_alpha_beta"});
    expect(clean.independent && clean.forbidden.empty(), "独立な依存は通るはず");

    const auto mixed = kadoka::tsumeru::check_independent_dependencies({"kadoka_shogi_core", "katai", "defense_only"});
    expect(!mixed.independent, "守備専用の依存を含めば独立ではないはず");
    expect(mixed.forbidden.size() == 2 && mixed.forbidden[0] == "katai" && mixed.forbidden[1] == "defense_only",
           "混入した依存を依存一覧の順に返すはず");

    const auto& tags = kadoka::tsumeru::forbidden_dependency_tags();
    expect(std::find(tags.begin(), tags.end(), std::string("katai")) != tags.end(), "katai は禁止タグのはず");
}

/*
{
  "責務": "登録情報が登録IDと非学習の設定を持ち、守備専用の依存を含まないことを確かめる",
  "処理": [
    "登録IDが kTsumeruYatsuId と一致することを確かめる",
    "非学習型であることを確かめる",
    "予定する依存が独立性の検査を通ることを確かめる"
  ]
}
*/
void test_registration() {
    const auto registration = kadoka::tsumeru::make_tsumeru_registration();
    expect(registration.registry_id == kadoka::tsumeru::kTsumeruYatsuId, "登録IDが一致するはず");
    expect(!registration.requires_learning, "つめるやつは非学習型のはず");
    expect(kadoka::tsumeru::check_independent_dependencies(registration.dependencies).independent,
           "登録情報の依存は独立のはず");
}

} /* namespace */

int main() {
    try {
        test_decide_stop();
        test_choose_legal_fallback();
        test_check_independent_dependencies();
        test_registration();
    } catch (const std::exception& error) {
        std::cerr << "つめるやつの純粋部分のテストに失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "つめるやつの純粋部分のテストが通りました\n";
    return 0;
}
