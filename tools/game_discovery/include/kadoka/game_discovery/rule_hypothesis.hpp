#pragma once

#include "kadoka/game_discovery/rule_knowledge.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::game_discovery {

/* {
  "責務": {"RuleHypothesisSet": "同じ対象の合法性について競合する複数の規則仮説を、それぞれの信念として保持する"},
  "フィールド": {
    "entries": "仮説ごとの名前と信念の組。登録順に並ぶ"
  },
  "処理": [
    "仮説を名前付きで登録する",
    "1回の観測を、各仮説の予測と照らして信念へ加える",
    "食い違いが最も少ない仮説を最有力として返す"
  ],
  "補足": [
    "仮説の予測値は利用側（ゲームの Adapter）が与える。この型は予測の生成を行わない",
    "最有力の選び方（食い違いの少なさ、同点は件数の多さ、さらに同点は登録順）は設計書 GAME_DISCOVERY_V1 に理由を書く（#328）"
  ]
} */
class RuleHypothesisSet {
  public:
    /* {
      "責務": {"add": "名前付きの規則仮説を1件登録し、その添字を返す"},
      "処理": ["名前が空でなく重複しないことを検査する", "設定から観測0件の信念を作って末尾へ加える"],
      "引数": {"name": "仮説の名前", "config": "信念の事前分布と確定判定の設定"},
      "戻り値": {"index": "登録した仮説の添字"},
      "副作用": {"entries": "1件増える"},
      "エラー": {"std::invalid_argument": "名前が空、または既存の名前と重複する場合。設定が不正な場合"}
    } */
    std::size_t add(std::string name, RuleBeliefConfig config = {});

    /* {
      "責務": {"observe": "1回の実際の合法性を、各仮説の予測と照らして信念へ加える"},
      "処理": [
        "評価段階が更新を許すかを先に確かめる",
        "予測の件数が仮説の件数と一致するかを確かめる",
        "各仮説へ、その仮説の予測を添えて観測を加える"
      ],
      "引数": {
        "actual_legal": "環境が返した合法性",
        "predictions": "仮説の登録順に並べた予測された合法性",
        "phase": "評価段階"
      },
      "戻り値": {"contradicted": "仮説の登録順に並べた、各仮説が食い違ったかのフラグ"},
      "副作用": {"各仮説の信念": "観測に応じて件数が加算される"},
      "エラー": {
        "std::logic_error": "Frozen段階で呼ばれた場合（何も変更しない）",
        "std::invalid_argument": "予測の件数が仮説の件数と一致しない場合（何も変更しない）"
      }
    } */
    std::vector<bool> observe(bool actual_legal, const std::vector<bool>& predictions, EvaluationPhase phase);

    /* {
      "責務": {"leading": "食い違いが最も少ない仮説の添字を返す"},
      "処理": [
        "食い違い件数が最も少ない仮説を選ぶ",
        "同点なら観測件数が多い仮説を選ぶ",
        "さらに同点なら登録順が先の仮説を選ぶ"
      ],
      "引数": {},
      "戻り値": {"index": "最有力の仮説の添字。仮説が無ければ空"}
    } */
    [[nodiscard]] std::optional<std::size_t> leading() const;

    /* {
      "責務": {"belief": "指定した仮説の信念を読み取り専用で返す"},
      "処理": ["添字の範囲を確かめ、信念への参照を返す"],
      "引数": {"index": "仮説の添字"},
      "戻り値": {"belief": "仮説の信念"},
      "エラー": {"std::out_of_range": "添字が仮説の件数以上の場合"}
    } */
    [[nodiscard]] const RuleBelief& belief(std::size_t index) const;

    /* {
      "責務": {"name": "指定した仮説の名前を返す"},
      "処理": ["添字の範囲を確かめ、名前を返す"],
      "引数": {"index": "仮説の添字"},
      "戻り値": {"name": "仮説の名前。参照は次に add するまで有効"},
      "エラー": {"std::out_of_range": "添字が仮説の件数以上の場合"}
    } */
    [[nodiscard]] std::string_view name(std::size_t index) const;

    /* {
      "責務": {"size": "登録している仮説の件数を返す"},
      "処理": ["登録の件数を返す"],
      "引数": {},
      "戻り値": {"count": "仮説の件数"}
    } */
    [[nodiscard]] std::size_t size() const noexcept;

  private:
    /* {
      "責務": {"Entry": "仮説の名前と信念の組を保持する"},
      "フィールド": {"name": "仮説の名前", "belief": "仮説の信念"}
    } */
    struct Entry {
        std::string name;
        RuleBelief belief;
    };

    std::vector<Entry> entries_;
};

} // namespace kadoka::game_discovery
