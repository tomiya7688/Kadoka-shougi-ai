#undef NDEBUG
#include "kadoka/engine.hpp"

#include <array>
#include <cassert>
#include <string>

using namespace kadoka::shogi;

namespace {

/*
{
  "責務": { "LegacyEngine": "取消に対応しない既存型の派生クラス。呼び出し回数を数える" },
  "フィールド": { "calls": "レガシー search が呼ばれた回数" }
}
*/
class LegacyEngine final : public Engine {
  public:
    /*
    {
      "責務": { "name": "試験用の名前を返す" },
      "戻り値": { "name": "legacy" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "legacy";
    }

    /*
    {
      "責務": { "search": "呼び出しを数えて空の結果を返す" },
      "戻り値": { "result": "既定値の結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        ++calls;
        return SearchResult{};
    }

    int calls{0};
};

/*
{
  "責務": { "test_token_propagation": "token の既定値、共有、親子の伝播、寿命を確かめる" }
}
*/
void test_token_propagation() {
    assert(!CancelToken{}.cancel_requested());

    CancelSource parent;
    CancelSource child(parent.token());
    CancelSource sibling(parent.token());
    const CancelSource grandchild(child.token());
    const CancelToken copy = child.token();

    // 子の取消は、子と孫へ伝わり、親と兄弟へは伝わらない
    child.request_cancel();
    child.request_cancel();
    assert(copy.cancel_requested());
    assert(grandchild.token().cancel_requested());
    assert(!parent.token().cancel_requested());
    assert(!sibling.token().cancel_requested());

    // 親の取消は子へ伝わる
    parent.request_cancel();
    assert(sibling.token().cancel_requested());

    // 発行元が破棄された後も token は読める。空の親を持つ子は根と同じ
    CancelToken orphan;
    {
        CancelSource temporary;
        const CancelSource inner(temporary.token());
        orphan = inner.token();
        temporary.request_cancel();
    }
    assert(orphan.cancel_requested());
    assert(!CancelSource(CancelToken{}).token().cancel_requested());
}

/*
{
  "責務": { "test_default_adapter": "既定の Engine は取消非対応で、3要素の SearchRequest も使えることを確かめる" }
}
*/
void test_default_adapter() {
    const Position start = Position::startpos();
    const std::array<Position, 1> history{start};
    LegacyEngine legacy;
    Engine& engine = legacy;
    assert(!engine.cancel_aware());

    const SearchRequest without_cancel{start, SearchLimits{}, SearchHistoryView{history}};
    assert(!without_cancel.cancel.cancel_requested());

    CancelSource source;
    source.request_cancel();
    const SearchRequest cancelled{start, SearchLimits{}, SearchHistoryView{history}, source.token()};
    static_cast<void>(engine.search(cancelled));
    assert(legacy.calls == 1);
}

} // namespace

int main() {
    test_token_propagation();
    test_default_adapter();
    return 0;
}
