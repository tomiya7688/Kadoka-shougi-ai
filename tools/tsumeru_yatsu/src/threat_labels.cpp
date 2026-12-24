#include "kadoka/tsumeru/threat_labels.hpp"

namespace kadoka::tsumeru {

/*
{
  "責務": { "to_string(ThreatKind)": "判定の対象を機械可読な名前に変換する" },
  "処理": ["値ごとの名前を返す", "定義にない値は invalid を返す"],
  "引数": { "kind": "判定の対象" },
  "戻り値": { "name": "snake_case の名前" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(ThreatKind kind) noexcept {
    switch (kind) {
    case ThreatKind::Hisshi:
        return "hisshi";
    case ThreatKind::Tsumero:
        return "tsumero";
    }
    return "invalid";
}

/*
{
  "責務": { "to_string(ThreatLabel)": "判定結果の分類を機械可読な名前に変換する" },
  "処理": ["値ごとの名前を返す", "定義にない値は invalid を返す"],
  "引数": { "label": "判定結果の分類" },
  "戻り値": { "name": "snake_case の名前" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(ThreatLabel label) noexcept {
    switch (label) {
    case ThreatLabel::HisshiProven:
        return "hisshi_proven";
    case ThreatLabel::TsumeroButEscapes:
        return "tsumero_but_escapes";
    case ThreatLabel::LosesToCounter:
        return "loses_to_counter";
    case ThreatLabel::NonCheckCorrect:
        return "non_check_correct";
    case ThreatLabel::Unknown:
        return "unknown";
    }
    return "invalid";
}

/*
{
  "責務": { "to_string(EvidenceKind)": "判定の根拠の種類を機械可読な名前に変換する" },
  "処理": ["値ごとの名前を返す", "定義にない値は invalid を返す"],
  "引数": { "evidence": "判定の根拠の種類" },
  "戻り値": { "name": "snake_case の名前" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(EvidenceKind evidence) noexcept {
    switch (evidence) {
    case EvidenceKind::None:
        return "none";
    case EvidenceKind::Proof:
        return "proof";
    case EvidenceKind::Heuristic:
        return "heuristic";
    }
    return "invalid";
}

/*
{
  "責務": { "to_string(ReplyKind)": "相手の応手の分類を機械可読な名前に変換する" },
  "処理": ["値ごとの名前を返す", "定義にない値は invalid を返す"],
  "引数": { "kind": "相手の応手の分類" },
  "戻り値": { "name": "snake_case の名前" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(ReplyKind kind) noexcept {
    switch (kind) {
    case ReplyKind::CounterCheck:
        return "counter_check";
    case ReplyKind::SelfMate:
        return "self_mate";
    case ReplyKind::CaptureThreat:
        return "capture_threat";
    case ReplyKind::Escape:
        return "escape";
    case ReplyKind::Entry:
        return "entry";
    case ReplyKind::Other:
        return "other";
    }
    return "invalid";
}

/*
{
  "責務": { "requires_proof": "判定結果の分類が、全幅の証明を必要とするかを返す" },
  "処理": ["Unknown 以外は証明を必要とする"],
  "引数": { "label": "判定結果の分類" },
  "戻り値": { "required": "証明を必要とするなら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool requires_proof(ThreatLabel label) noexcept {
    /* Unknown は判定できなかったことを表すので、証明を要求しない。 */
    return label != ThreatLabel::Unknown;
}

/*
{
  "責務": { "is_consistent": "判定結果の分類と根拠の種類の組み合わせが、証明と推定の区別に反しないかを検査する" },
  "処理": [
    "分類が証明を必要としなければ整合とする",
    "証明を必要とする分類は、根拠が Proof のときだけ整合とする"
  ],
  "引数": { "result": "検査する判定結果" },
  "戻り値": { "consistent": "整合なら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_consistent(const ThreatResult& result) noexcept {
    if (!requires_proof(result.label)) {
        return true;
    }
    /* 推定や検査なしの根拠で、証明済みの分類を付けないようにする。 */
    return result.evidence == EvidenceKind::Proof;
}

/*
{
  "責務": { "required_fixture_labels": "必至・詰めろの検証 fixture が必ず網羅すべき判定結果の分類を返す" },
  "処理": [
    "必至、詰めろだが受かる、反撃で負ける、非王手の正解、unknown の順に一覧を作る",
    "一覧を返す"
  ],
  "引数": {},
  "戻り値": { "labels": "網羅すべき分類の一覧" },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<ThreatLabel> required_fixture_labels() {
    return {
        ThreatLabel::HisshiProven,    ThreatLabel::TsumeroButEscapes, ThreatLabel::LosesToCounter,
        ThreatLabel::NonCheckCorrect, ThreatLabel::Unknown,
    };
}

/*
{
  "責務": { "missing_fixture_labels": "fixture 群が網羅していない必須の判定結果の分類を返す" },
  "処理": [
    "required_fixture_labels の各分類について、いずれかの fixture の期待する分類に一致するかを確かめる",
    "一致しない分類を、required_fixture_labels の順に集める"
  ],
  "引数": { "fixtures": "検査する fixture の一覧" },
  "戻り値": { "missing": "不足している分類の一覧。網羅していれば空" },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<ThreatLabel> missing_fixture_labels(const std::vector<ThreatFixture>& fixtures) {
    std::vector<ThreatLabel> missing;
    for (const ThreatLabel required : required_fixture_labels()) {
        bool found = false;
        for (const ThreatFixture& fixture : fixtures) {
            if (fixture.expected.label == required) {
                found = true;
                break;
            }
        }
        if (!found) {
            missing.push_back(required);
        }
    }
    return missing;
}

/*
{
  "責務": { "all_fixtures_consistent": "全 fixture の期待する判定結果が、証明と推定の区別に反しないかを検査する" },
  "処理": [
    "各 fixture の expected を is_consistent で検査する",
    "1件でも不整合があれば false を返す"
  ],
  "引数": { "fixtures": "検査する fixture の一覧" },
  "戻り値": { "consistent": "全件が整合なら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool all_fixtures_consistent(const std::vector<ThreatFixture>& fixtures) noexcept {
    for (const ThreatFixture& fixture : fixtures) {
        if (!is_consistent(fixture.expected)) {
            return false;
        }
    }
    return true;
}

} /* namespace kadoka::tsumeru */
