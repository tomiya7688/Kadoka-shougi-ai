#include "kadoka/formula_search/champion_registry.hpp"
#include "kadoka/formula_search/paired_league.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::formula_search::ChampionEntry;
using kadoka::formula_search::ChampionRegistry;
using kadoka::formula_search::final_evaluation_ids;
using kadoka::formula_search::HoldoutSplit;
using kadoka::formula_search::is_valid_holdout_split;
using kadoka::formula_search::PairedSummary;
using kadoka::formula_search::PromotionGate;
using kadoka::formula_search::summarize_paired;

/* {
  "責務": "回帰条件を Release でも評価し、失敗時に理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "二つの実数が許容誤差内で一致するか判定する",
  "処理": ["差の絶対値が 1e-9 以下なら一致とみなす"],
  "引数": {"a": "比較値", "b": "比較値"},
  "戻り値": "一致すれば true",
  "副作用": {},
  "エラー": {}
} */
bool near(const double a, const double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": "paired集計の平均・標準誤差・信頼区間と、組数不足の扱いを検証する",
  "処理": [
    "組数1では nullopt を返すことを確かめる",
    "全組が五分（合計1.0）なら平均0.5・標準誤差0になることを確かめる",
    "先後で勝敗が分かれる例で標準誤差と信頼区間を手計算値と比べる",
    "範囲外の得点・非有限の得点・不正な z を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "検証に失敗したとき"}
} */
void test_summarize_paired() {
    const std::vector<double> one{1.5};
    require(!summarize_paired(one, 1.96).has_value(), "組数1は集計できない");

    const std::vector<double> draws{1.0, 1.0, 1.0};
    const auto flat = summarize_paired(draws, 1.96);
    require(flat.has_value(), "五分の集計が得られない");
    require(flat->pairs == 3, "組数が違う");
    require(near(flat->mean, 0.5), "五分の平均が0.5でない");
    require(near(flat->standard_error, 0.0), "分散0の標準誤差が0でない");

    // 1組あたり 1.0 と 0.0 が半々。標本分散 0.5、標準誤差 sqrt(0.5/2) = 0.5。
    const std::vector<double> split{2.0, 0.0};
    const auto mixed = summarize_paired(split, 1.96);
    require(mixed.has_value(), "二組の集計が得られない");
    require(near(mixed->mean, 0.5), "二組の平均が0.5でない");
    require(near(mixed->standard_error, 0.5), "二組の標準誤差が0.5でない");
    require(near(mixed->ci_low, 0.5 - 1.96 * 0.5), "信頼区間の下限が違う");
    require(near(mixed->ci_high, 0.5 + 1.96 * 0.5), "信頼区間の上限が違う");

    bool rejected = false;
    try {
        const std::vector<double> bad{2.5, 1.0};
        (void)summarize_paired(bad, 1.96);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "範囲外の得点を拒否しない");

    rejected = false;
    try {
        const std::vector<double> nan{std::nan(""), 1.0};
        (void)summarize_paired(nan, 1.96);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "非有限の得点を拒否しない");

    rejected = false;
    try {
        (void)summarize_paired(draws, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "z=0 を拒否しない");
}

/* {
  "責務": "三分割の検証と、最終評価IDから選抜済みIDを除く規則を検証する",
  "処理": [
    "互いに素で空でない三分割を受け入れることを確かめる",
    "空の集合・集合内の重複・集合どうしの重なりを拒否することを確かめる",
    "選抜に使ったIDが最終評価から外れ、元の順序が保たれることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "検証に失敗したとき"}
} */
void test_holdout_split() {
    HoldoutSplit ok;
    ok.generation = {"g1", "g2"};
    ok.selection = {"s1"};
    ok.holdout = {"h1", "h2", "h3"};
    require(is_valid_holdout_split(ok), "正しい三分割を拒否した");

    HoldoutSplit empty_group = ok;
    empty_group.selection.clear();
    require(!is_valid_holdout_split(empty_group), "空の集合を受け入れた");

    HoldoutSplit duplicate = ok;
    duplicate.holdout = {"h1", "h1"};
    require(!is_valid_holdout_split(duplicate), "集合内の重複を受け入れた");

    HoldoutSplit overlap = ok;
    overlap.selection = {"h2"};
    require(!is_valid_holdout_split(overlap), "集合どうしの重なりを受け入れた");

    const std::vector<std::string> holdout{"h1", "h2", "h3", "h4"};
    const std::vector<std::string> used{"h2", "h4", "zz"};
    const auto remaining = final_evaluation_ids(holdout, used);
    require(remaining == std::vector<std::string>({"h1", "h3"}), "選抜済みIDの除外が違う");
}

/* {
  "責務": "Championの昇格条件・根拠の区別・rollback を検証する",
  "処理": [
    "空の初期IDを拒否することを確かめる",
    "holdout 以外の根拠、組数不足、信頼区間の下限が基準以下なら昇格しないことを確かめる",
    "条件を満たす候補で昇格し、rollback で直前のChampionへ戻ることを確かめる",
    "履歴が無いときの rollback は false を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "検証に失敗したとき"}
} */
void test_champion_registry() {
    bool rejected = false;
    try {
        (void)ChampionRegistry(ChampionEntry{"", "m0"});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "空の formula_id を初期Championとして受け入れた");

    ChampionRegistry registry(ChampionEntry{"f0", "m0"});
    require(!registry.rollback(), "履歴が無いのに rollback が成功した");

    const PromotionGate gate{4, 0.5};
    const PairedSummary good{10, 0.7, 0.05, 0.6, 0.8};
    const PairedSummary few{3, 0.9, 0.05, 0.8, 1.0};
    const PairedSummary weak{10, 0.6, 0.05, 0.5, 0.7};

    require(!registry.promote(ChampionEntry{"f1", "m1"}, good, false, gate), "holdout 外の根拠で昇格した");
    require(!registry.promote(ChampionEntry{"f1", "m1"}, few, true, gate), "組数不足で昇格した");
    require(!registry.promote(ChampionEntry{"f1", "m1"}, weak, true, gate), "信頼区間の下限が基準以下で昇格した");
    require(registry.current().formula_id == "f0", "棄却後に現在値が変わった");
    require(registry.history_size() == 0, "棄却後に履歴が増えた");

    require(registry.promote(ChampionEntry{"f1", "m1"}, good, true, gate), "条件を満たす候補を昇格できない");
    require(registry.current().formula_id == "f1", "昇格後に現在値が変わらない");
    require(registry.history_size() == 1, "昇格で履歴が増えない");

    require(registry.rollback(), "rollback が成功しない");
    require(registry.current().formula_id == "f0", "rollback で直前のChampionへ戻らない");
    require(registry.current().manifest_id == "m0", "rollback で manifest が戻らない");
    require(registry.history_size() == 0, "rollback で履歴が減らない");
}

} // namespace

/* {
  "責務": "paired集計・holdout分離・Champion昇格とrollbackの試験を実行する",
  "処理": ["各試験を順に実行し、失敗があれば報告して終了コード1を返す"],
  "引数": {},
  "戻り値": "全試験が通れば0、失敗があれば1",
  "副作用": "標準出力・標準エラーへ結果を書く",
  "エラー": {}
} */
int main() {
    try {
        test_summarize_paired();
        test_holdout_split();
        test_champion_registry();
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "formula league tests passed\n";
    return 0;
}
