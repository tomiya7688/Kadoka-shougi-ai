#undef NDEBUG
#include "kadoka/research_registry/research_registry.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::research_registry;

namespace {

// 失敗した検査の件数。CHECK マクロが加算し、main の戻り値に使う。
int g_failures = 0;

/*
{
  "責務": {
    "check": "条件を1件検査し、失敗なら場所と説明を表示する"
  },
  "引数": {
    "ok": "検査する条件の結果",
    "expression": "条件の文字列（表示用）",
    "line": "検査の行番号"
  },
  "副作用": {
    "標準出力": "失敗時に場所を表示する",
    "内部状態": "失敗件数を加算する"
  }
}
*/
void check(bool ok, const char* expression, int line) {
    if (!ok) {
        ++g_failures;
        std::printf("FAILED line %d: %s\n", line, expression);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/*
{
  "責務": {
    "throws_invalid": "処理が std::invalid_argument を投げることを確かめる"
  },
  "引数": {
    "function": "検査対象の処理"
  },
  "戻り値": {
    "thrown": "invalid_argument が投げられたならtrue"
  }
}
*/
template <class Function> bool throws_invalid(Function&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": {
    "throws_out_of_range": "処理が std::out_of_range を投げることを確かめる"
  },
  "引数": {
    "function": "検査対象の処理"
  },
  "戻り値": {
    "thrown": "out_of_range が投げられたならtrue"
  }
}
*/
template <class Function> bool throws_out_of_range(Function&& function) {
    try {
        function();
    } catch (const std::out_of_range&) {
        return true;
    }
    return false;
}

/*
{
  "責務": {
    "make_entry": "テスト用の項目を作る"
  },
  "引数": {
    "id": "項目の識別子",
    "kind": "項目の種類",
    "evidence": "根拠の識別子の列"
  },
  "戻り値": {
    "entry": "作った項目"
  }
}
*/
Entry make_entry(const std::string& id, EntryKind kind, std::vector<std::string> evidence = {}) {
    return Entry{id, kind, "要約: " + id, std::move(evidence)};
}

/*
{
  "責務": {
    "test_identifier_rules": "識別子の形式の許可・拒否を確かめる"
  },
  "処理": [
    "英数字で始まる識別子と . _ - を許可する",
    "空・先頭の記号・空白・連続するドット・128文字超を拒否する"
  ]
}
*/
void test_identifier_rules() {
    CHECK(is_valid_id("paper-2024_a.v1"));
    CHECK(is_valid_id("P1"));
    CHECK(!is_valid_id(""));
    CHECK(!is_valid_id("-leading"));
    CHECK(!is_valid_id("_leading"));
    CHECK(!is_valid_id("has space"));
    CHECK(!is_valid_id("a..b"));
    CHECK(!is_valid_id("a/b"));
    CHECK(is_valid_id(std::string(128, 'a')));
    CHECK(!is_valid_id(std::string(129, 'a')));
}

/*
{
  "責務": {
    "test_add_rejects_invalid_entries": "add の入力検査と、失敗時に状態が変わらないことを確かめる"
  },
  "処理": [
    "不正な識別子・空の要約・重複・自己参照・重複した根拠・未登録の根拠を拒否する",
    "拒否された項目が登録されていないことを確かめる"
  ]
}
*/
void test_add_rejects_invalid_entries() {
    ResearchRegistry registry{};
    registry.add(make_entry("base", EntryKind::paper));
    CHECK(registry.size() == 1);

    CHECK(throws_invalid([&] { registry.add(make_entry("bad id", EntryKind::paper)); }));
    CHECK(throws_invalid([&] { registry.add(Entry{"empty-summary", EntryKind::paper, "", {}}); }));
    CHECK(throws_invalid([&] { registry.add(Entry{"long-summary", EntryKind::paper, std::string(4097, 'x'), {}}); }));
    CHECK(throws_invalid([&] { registry.add(make_entry("base", EntryKind::experiment)); }));
    CHECK(throws_invalid([&] { registry.add(make_entry("self", EntryKind::decision, {"self"})); }));
    CHECK(throws_invalid([&] { registry.add(make_entry("dup-ref", EntryKind::decision, {"base", "base"})); }));
    CHECK(throws_invalid([&] { registry.add(make_entry("missing", EntryKind::decision, {"nowhere"})); }));

    // 拒否された項目は登録されない
    CHECK(registry.size() == 1);
    CHECK(registry.find("self") == nullptr);
    CHECK(registry.find("missing") == nullptr);
}

/*
{
  "責務": {
    "test_link_rejects_cycles": "link の循環・自己参照・重複・未登録の拒否を確かめる"
  },
  "処理": [
    "A -> B -> C の根拠を張った後、C -> A の追加が循環として拒否されることを確かめる",
    "自己参照、重複、未登録の項目を拒否する",
    "拒否された辺が追加されていないことを確かめる"
  ]
}
*/
void test_link_rejects_cycles() {
    ResearchRegistry registry{};
    registry.add(make_entry("A", EntryKind::decision));
    registry.add(make_entry("B", EntryKind::experiment));
    registry.add(make_entry("C", EntryKind::paper));

    registry.link("A", "B");
    registry.link("B", "C");
    CHECK(registry.find("A")->evidence_ids == std::vector<std::string>{"B"});

    CHECK(throws_invalid([&] { registry.link("C", "A"); }));
    CHECK(throws_invalid([&] { registry.link("C", "C"); }));
    CHECK(throws_invalid([&] { registry.link("A", "B"); }));
    CHECK(throws_out_of_range([&] { registry.link("A", "missing"); }));
    CHECK(throws_out_of_range([&] { registry.link("missing", "A"); }));

    // 拒否された辺は追加されていない
    CHECK(registry.find("C")->evidence_ids.empty());
    CHECK(registry.find("A")->evidence_ids == std::vector<std::string>{"B"});
}

/*
{
  "責務": {
    "test_trace_returns_full_sorted_closure": "根拠の全集合が重複なく昇順で返ることを確かめる"
  },
  "処理": [
    "直接と間接の根拠を含む項目を作り、全集合を確かめる",
    "根拠が無い項目は空を返すことを確かめる",
    "同じ入力を2回たどり、結果が一致することを確かめる"
  ]
}
*/
void test_trace_returns_full_sorted_closure() {
    ResearchRegistry registry{};
    registry.add(make_entry("paper-b", EntryKind::paper));
    registry.add(make_entry("paper-a", EntryKind::paper));
    registry.add(make_entry("philosophy", EntryKind::philosophy));
    registry.add(make_entry("experiment", EntryKind::experiment, {"paper-b", "paper-a"}));
    registry.add(make_entry("decision", EntryKind::decision, {"experiment", "philosophy"}));

    const std::vector<std::string> expected{"experiment", "paper-a", "paper-b", "philosophy"};
    const std::vector<std::string> first = registry.trace_evidence("decision");
    CHECK(first == expected);
    CHECK(registry.trace_evidence("decision") == first);

    // 共有する根拠は1回だけ現れる（paper-a と paper-b は2経路で届く）
    registry.add(make_entry("summary", EntryKind::decision, {"experiment", "paper-a"}));
    CHECK(registry.trace_evidence("summary") == (std::vector<std::string>{"experiment", "paper-a", "paper-b"}));

    CHECK(registry.trace_evidence("paper-a").empty());
    CHECK(throws_out_of_range([&] { static_cast<void>(registry.trace_evidence("missing")); }));
}

/*
{
  "責務": "Technique -> Paper -> Implementation -> Experiment -> Result -> Decision の全種類を鎖で登録し、最後の Decision から全根拠をたどれることを検査する",
  "処理": [
    "6種類の項目を根拠の鎖で add する",
    "Decision から trace_evidence し、残りの5項目が昇順で全て返ることを確かめる"
  ],
  "副作用": {
    "標準出力": "失敗した検査の場所を表示する"
  }
}
*/
void test_evidence_chain_covers_all_kinds() {
    ResearchRegistry registry{};
    registry.add(make_entry("technique", EntryKind::technique));
    registry.add(make_entry("paper", EntryKind::paper, {"technique"}));
    registry.add(make_entry("implementation", EntryKind::implementation, {"paper"}));
    registry.add(make_entry("experiment", EntryKind::experiment, {"implementation"}));
    registry.add(make_entry("result", EntryKind::result, {"experiment"}));
    registry.add(make_entry("decision", EntryKind::decision, {"result"}));

    const std::vector<std::string> expected{"experiment", "implementation", "paper", "result", "technique"};
    CHECK(registry.trace_evidence("decision") == expected);
    CHECK(registry.trace_evidence("technique").empty());
}

/*
{
  "責務": {
    "test_listing_is_sorted": "ids が識別子の昇順で、find が登録した内容を返すことを確かめる"
  },
  "処理": [
    "登録順と異なる識別子の列が昇順になることを確かめる",
    "find が種類と根拠を保つことを確かめる"
  ]
}
*/
void test_listing_is_sorted() {
    ResearchRegistry registry{};
    registry.add(make_entry("zeta", EntryKind::philosophy));
    registry.add(make_entry("alpha", EntryKind::paper, {"zeta"}));
    CHECK((registry.ids() == std::vector<std::string>{"alpha", "zeta"}));

    const Entry* alpha = registry.find("alpha");
    CHECK(alpha != nullptr);
    CHECK(alpha->kind == EntryKind::paper);
    CHECK(alpha->evidence_ids == std::vector<std::string>{"zeta"});
    CHECK(registry.find("none") == nullptr);
}

} // namespace

/*
{
  "責務": {
    "test_status_names": "状態の文字列変換が往復し、未知の文字列を拒否することを確かめる"
  },
  "処理": [
    "6つの状態を文字列に変換し、読み戻して同じ値になることを確かめる",
    "未知の文字列は空になることを確かめる"
  ]
}
*/
void test_status_names() {
    const Status all[] = {Status::proposed, Status::implementing, Status::tested,
                          Status::adopted,  Status::rejected,     Status::superseded};
    for (const Status status : all) {
        const auto parsed = parse_status(status_name(status));
        CHECK(parsed.has_value() && *parsed == status);
    }
    CHECK(status_name(Status::rejected) == "rejected");
    CHECK(!parse_status("unknown").has_value());
    CHECK(!parse_status("").has_value());
}

/*
{
  "責務": {
    "test_status_and_reject": "状態の変更と不採用の理由の保存が、削除せずに行われることを確かめる"
  },
  "処理": [
    "既定の状態が proposed であることを確かめる",
    "rejected への set_status を拒否し、reject では理由を保存することを確かめる",
    "理由が空の reject を拒否し、項目を変更しないことを確かめる",
    "不採用の項目が一覧と根拠のたどりに残ることを確かめる",
    "不採用の理由を伴わない rejected の add を拒否することを確かめる"
  ]
}
*/
void test_status_and_reject() {
    ResearchRegistry registry;
    registry.add(make_entry("idea", EntryKind::philosophy));
    CHECK(registry.find("idea")->status == Status::proposed);

    registry.set_status("idea", Status::implementing);
    CHECK(registry.find("idea")->status == Status::implementing);
    CHECK(throws_invalid([&] { registry.set_status("idea", Status::rejected); }));
    CHECK(throws_out_of_range([&] { registry.set_status("missing", Status::tested); }));
    CHECK(registry.find("idea")->status == Status::implementing);

    const Verdict verdict{"学習率0.1で比較", "過学習で勝率が低下", "データ量が増えたら再検証"};
    registry.add(make_entry("experiment", EntryKind::experiment));
    registry.add(make_entry("decision", EntryKind::decision, {"experiment"}));
    registry.reject("experiment", verdict);
    CHECK(registry.find("experiment")->status == Status::rejected);
    CHECK(registry.find("experiment")->verdict == verdict);

    // 空の理由は拒否され、項目は変更されない。
    CHECK(throws_invalid([&] { registry.reject("idea", Verdict{"", "x", "y"}); }));
    CHECK(throws_invalid([&] { registry.reject("idea", Verdict{"x", "", "y"}); }));
    CHECK(throws_invalid([&] { registry.reject("idea", Verdict{"x", "y", std::string(4097, 'z')}); }));
    CHECK(throws_out_of_range([&] { registry.reject("missing", verdict); }));
    CHECK(registry.find("idea")->status == Status::implementing);
    CHECK(registry.find("idea")->verdict == Verdict{});

    // 不採用は削除されず、根拠のたどりにも残る。
    CHECK(registry.size() == 3);
    CHECK(registry.trace_evidence("decision") == std::vector<std::string>{"experiment"});

    // 状態を別の値へ変えても、保存した理由は残る。
    registry.set_status("experiment", Status::superseded);
    CHECK(registry.find("experiment")->status == Status::superseded);
    CHECK(registry.find("experiment")->verdict == verdict);

    // 不採用の項目は理由を伴わないと登録できない。
    CHECK(throws_invalid([&] {
        Entry entry = make_entry("bad-reject", EntryKind::experiment);
        entry.status = Status::rejected;
        registry.add(entry);
    }));
    CHECK(registry.find("bad-reject") == nullptr);
    Entry accepted = make_entry("good-reject", EntryKind::experiment);
    accepted.status = Status::rejected;
    accepted.verdict = verdict;
    registry.add(accepted);
    CHECK(registry.find("good-reject")->verdict == verdict);
}

/*
{
  "責務": {
    "main": "研究台帳の純粋部分の回帰検査を実行する"
  },
  "処理": [
    "識別子の規則、add の拒否、link の循環拒否、根拠のたどり、一覧の順序、状態と不採用の理由の保存を検査する",
    "失敗件数が0なら成功とする"
  ],
  "引数": {},
  "戻り値": {
    "exit_code": "失敗が無ければ0、あれば1"
  },
  "副作用": {
    "標準出力": "失敗した検査の場所を表示する"
  }
}
*/
int main() {
    test_identifier_rules();
    test_add_rejects_invalid_entries();
    test_link_rejects_cycles();
    test_trace_returns_full_sorted_closure();
    test_evidence_chain_covers_all_kinds();
    test_listing_is_sorted();
    test_status_names();
    test_status_and_reject();
    if (g_failures != 0) {
        std::printf("research_registry_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("research_registry_test: all checks passed\n");
    return 0;
}
