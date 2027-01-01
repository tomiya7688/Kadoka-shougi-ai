#include "kadoka/tsumeru/threat_labels.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace kadoka::tsumeru;

/*
{
  "責務": { "check": "条件が false なら検査を失敗させる" },
  "処理": ["条件を確認する", "false なら失敗理由を例外で通知する"],
  "引数": {
    "condition": "検査する条件",
    "message": "失敗理由"
  },
  "戻り値": []
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "test_label_names": "判定結果・根拠・応手・対象の機械可読な名前が仕様どおりであることを検査する" },
  "処理": [
    "各 enum の値ごとに名前を比較する",
    "名前が重複しないことを確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_label_names() {
    check(to_string(ThreatLabel::HisshiProven) == "hisshi_proven", "HisshiProven の名前");
    check(to_string(ThreatLabel::TsumeroButEscapes) == "tsumero_but_escapes", "TsumeroButEscapes の名前");
    check(to_string(ThreatLabel::LosesToCounter) == "loses_to_counter", "LosesToCounter の名前");
    check(to_string(ThreatLabel::NonCheckCorrect) == "non_check_correct", "NonCheckCorrect の名前");
    check(to_string(ThreatLabel::Unknown) == "unknown", "Unknown の名前");

    check(to_string(EvidenceKind::None) == "none", "None の名前");
    check(to_string(EvidenceKind::Proof) == "proof", "Proof の名前");
    check(to_string(EvidenceKind::Heuristic) == "heuristic", "Heuristic の名前");

    check(to_string(ThreatKind::Hisshi) == "hisshi", "Hisshi の名前");
    check(to_string(ThreatKind::Tsumero) == "tsumero", "Tsumero の名前");

    const std::vector<std::string_view> reply_names = {
        to_string(ReplyKind::CounterCheck), to_string(ReplyKind::SelfMate), to_string(ReplyKind::CaptureThreat),
        to_string(ReplyKind::Escape),       to_string(ReplyKind::Entry),    to_string(ReplyKind::Other),
    };
    const std::set<std::string_view> unique(reply_names.begin(), reply_names.end());
    check(unique.size() == reply_names.size(), "応手の名前が重複している");
    check(unique.count("invalid") == 0, "定義済みの応手に invalid が含まれている");
}

/*
{
  "責務": { "test_proof_requirement": "証明を必要とする分類と、Unknown だけが例外であることを検査する" },
  "処理": [
    "Unknown は証明を必要としないことを確かめる",
    "それ以外の分類は証明を必要とすることを確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_proof_requirement() {
    check(!requires_proof(ThreatLabel::Unknown), "Unknown は証明を必要としない");
    check(requires_proof(ThreatLabel::HisshiProven), "必至は証明を必要とする");
    check(requires_proof(ThreatLabel::TsumeroButEscapes), "詰めろだが受かるは証明を必要とする");
    check(requires_proof(ThreatLabel::LosesToCounter), "反撃で負けるは証明を必要とする");
    check(requires_proof(ThreatLabel::NonCheckCorrect), "非王手の正解は証明を必要とする");
}

/*
{
  "責務": { "test_proof_heuristic_separation": "推定の根拠だけで証明済みの分類を付けられないことを検査する" },
  "処理": [
    "推定の根拠で必至を付けると不整合になることを確かめる",
    "証明の根拠で必至を付けると整合になることを確かめる",
    "検査なしや推定で Unknown を付けると整合になることを確かめる",
    "検査なしで証明済みの分類を付けると不整合になることを確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_proof_heuristic_separation() {
    check(!is_consistent({ThreatLabel::HisshiProven, EvidenceKind::Heuristic}),
          "推定の根拠で必至を付けたのに整合になった");
    check(is_consistent({ThreatLabel::HisshiProven, EvidenceKind::Proof}), "証明の根拠の必至が不整合になった");
    check(!is_consistent({ThreatLabel::TsumeroButEscapes, EvidenceKind::Heuristic}),
          "推定の根拠で詰めろだが受かるを付けたのに整合になった");
    check(!is_consistent({ThreatLabel::LosesToCounter, EvidenceKind::None}),
          "検査なしで反撃で負けるを付けたのに整合になった");
    check(is_consistent({ThreatLabel::Unknown, EvidenceKind::Heuristic}), "推定の根拠の Unknown が不整合になった");
    check(is_consistent({ThreatLabel::Unknown, EvidenceKind::None}), "検査なしの Unknown が不整合になった");
}

/*
{
  "責務": { "test_required_fixture_labels": "検証 fixture が網羅すべき分類が、要求どおり過不足なく揃っていることを検査する" },
  "処理": [
    "分類の一覧が5件であることを確かめる",
    "必至、詰めろだが受かる、反撃で負ける、非王手の正解、unknown が含まれることを確かめる",
    "一覧に重複がないことを確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_required_fixture_labels() {
    const std::vector<ThreatLabel> labels = required_fixture_labels();
    check(labels.size() == 5, "網羅すべき分類が5件ではない");
    const std::set<ThreatLabel> unique(labels.begin(), labels.end());
    check(unique.size() == labels.size(), "網羅すべき分類に重複がある");
    for (const ThreatLabel expected :
         {ThreatLabel::HisshiProven, ThreatLabel::TsumeroButEscapes, ThreatLabel::LosesToCounter,
          ThreatLabel::NonCheckCorrect, ThreatLabel::Unknown}) {
        check(std::find(labels.begin(), labels.end(), expected) != labels.end(),
              std::string("網羅すべき分類に不足: ") + std::string(to_string(expected)));
    }
}

/*
{
  "責務": { "test_fixture_coverage": "fixture 群の網羅検査と、証明と推定の区別の検査が、不足や不整合を正しく見つけることを確かめる" },
  "処理": [
    "5分類すべての合成 fixture は網羅しており、不足は空であることを確かめる",
    "反撃で負ける分類を欠くと、その分類が不足として返ることを確かめる",
    "推定の根拠で必至を付けた fixture があると、全体が不整合になることを確かめる",
    "証明の根拠のみの fixture 群は整合であることを確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_fixture_coverage() {
    /* 合成データで検査する。実局面の fixture は探索本体の実装後に追加する（依存: #191・#192 後続）。 */
    const std::vector<ThreatFixture> all = {
        {"synthetic_hisshi", "", ThreatKind::Hisshi, {ThreatLabel::HisshiProven, EvidenceKind::Proof}},
        {"synthetic_escapes", "", ThreatKind::Tsumero, {ThreatLabel::TsumeroButEscapes, EvidenceKind::Proof}},
        {"synthetic_counter", "", ThreatKind::Tsumero, {ThreatLabel::LosesToCounter, EvidenceKind::Proof}},
        {"synthetic_non_check", "", ThreatKind::Hisshi, {ThreatLabel::NonCheckCorrect, EvidenceKind::Proof}},
        {"synthetic_unknown", "", ThreatKind::Hisshi, {ThreatLabel::Unknown, EvidenceKind::None}},
    };
    check(missing_fixture_labels(all).empty(), "5分類を網羅した fixture で不足が出た");
    check(all_fixtures_consistent(all), "証明の根拠のみの fixture が不整合になった");

    std::vector<ThreatFixture> without_counter = all;
    without_counter.erase(without_counter.begin() + 2);
    const std::vector<ThreatLabel> missing = missing_fixture_labels(without_counter);
    check(missing.size() == 1 && missing.front() == ThreatLabel::LosesToCounter,
          "反撃で負ける分類の不足を検出できなかった");

    std::vector<ThreatFixture> heuristic_hisshi = all;
    heuristic_hisshi.front().expected = {ThreatLabel::HisshiProven, EvidenceKind::Heuristic};
    check(!all_fixtures_consistent(heuristic_hisshi), "推定の根拠の必至 fixture を不整合として検出できなかった");
}

} /* namespace */

/*
{
  "責務": { "main": "つめるやつの判定ラベル・証明と推定の区別・fixture の網羅要件を検査する" },
  "処理": [
    "名前の検査を行う",
    "証明の要否の検査を行う",
    "証明と推定の区別の検査を行う",
    "fixture 網羅要件の検査を行う",
    "fixture の網羅と整合の検査を行う",
    "失敗があれば終了コード1を返す"
  ],
  "引数": {},
  "戻り値": { "exit_code": "全検査が通れば0" }
}
*/
int main() {
    try {
        test_label_names();
        test_proof_requirement();
        test_proof_heuristic_separation();
        test_required_fixture_labels();
        test_fixture_coverage();
    } catch (const std::exception& error) {
        std::cerr << "tsumeru_threat_labels_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "tsumeru_threat_labels_test passed\n";
    return 0;
}
