#pragma once

/* つめるやつの必至・詰めろの判定ラベル、証明と推定の区別、相手の応手の分類を定める（探索本体は未実装。依存: #191 詰み証明）。依存: 標準ライブラリのみ */

#include <cstdint>
#include <string_view>
#include <vector>

namespace kadoka::tsumeru {

/*
{
  "責務": { "ThreatKind": "判定の対象（必至か詰めろか）を表す" },
  "値": {
    "Hisshi": "必至。相手の全合法応手に対して詰みまで到達できる（王手以外の脅威も含む）",
    "Tsumero": "詰めろ。手番側が次に指すと相手の応手を全て詰みに導ける手が存在する状態"
  },
  "補足": ["詰めろは、手番を交代させた想定上の局面ではなく、実際の合法遷移だけで判定する。"]
}
*/
enum class ThreatKind : std::uint8_t {
    Hisshi,
    Tsumero,
};

/*
{
  "責務": { "ThreatLabel": "必至・詰めろの判定結果の分類を表す" },
  "値": {
    "HisshiProven": "必至。全合法応手の検査で詰みまで到達することが証明された",
    "TsumeroButEscapes": "詰めろだが受かる。相手に詰みを逃れる応手が存在する",
    "LosesToCounter": "反撃で負ける。攻め側の脅威に対し、相手の反撃が先に勝ちを決める",
    "NonCheckCorrect": "非王手の正解。王手以外の手が正解として証明された",
    "Unknown": "判定不能。探索の予算切れ・循環などで証明も反証もできなかった"
  }
}
*/
enum class ThreatLabel : std::uint8_t {
    HisshiProven,
    TsumeroButEscapes,
    LosesToCounter,
    NonCheckCorrect,
    Unknown,
};

/*
{
  "責務": { "EvidenceKind": "判定の根拠の種類（全幅の証明か、静的な推定か、検査なしか）を表す" },
  "値": {
    "None": "検査を行っていない",
    "Proof": "全幅の参照探索で確定した証明",
    "Heuristic": "静的な近似。証明ではない"
  }
}
*/
enum class EvidenceKind : std::uint8_t {
    None,
    Proof,
    Heuristic,
};

/*
{
  "責務": { "ReplyKind": "必至の証明で検査する相手の合法応手の分類を表す" },
  "値": {
    "CounterCheck": "逆王手（攻め側の玉に王手をかける応手）",
    "SelfMate": "自玉詰み（相手自身の玉が詰む応手。反則ではなく、自玉の詰みで終わる応手）",
    "CaptureThreat": "脅威駒の捕獲（攻め駒を取る応手）",
    "Escape": "逃走（玉や脅かされた駒を安全な場所へ動かす応手）",
    "Entry": "入玉（相手玉が敵陣へ入る応手）",
    "Other": "上記以外の合法応手"
  }
}
*/
enum class ReplyKind : std::uint8_t {
    CounterCheck,
    SelfMate,
    CaptureThreat,
    Escape,
    Entry,
    Other,
};

/*
{
  "責務": { "ThreatResult": "必至・詰めろの判定結果と、その根拠の種類を組にして表す" },
  "フィールド": {
    "label": "判定結果の分類",
    "evidence": "判定の根拠の種類"
  },
  "補足": ["証明と推定の区別は is_consistent で検査する。推定の根拠だけで証明済みの分類を付けてはならない。"]
}
*/
struct ThreatResult {
    ThreatLabel label{ThreatLabel::Unknown};
    EvidenceKind evidence{EvidenceKind::None};
};

/*
{
  "責務": { "to_string(ThreatKind)": "判定の対象を機械可読な名前に変換する" },
  "引数": { "kind": "判定の対象" },
  "戻り値": { "name": "snake_case の名前（例: hisshi）。未知の値は invalid を返す" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(ThreatKind kind) noexcept;

/*
{
  "責務": { "to_string(ThreatLabel)": "判定結果の分類を機械可読な名前に変換する" },
  "引数": { "label": "判定結果の分類" },
  "戻り値": { "name": "snake_case の名前（例: hisshi_proven）。未知の値は invalid を返す" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(ThreatLabel label) noexcept;

/*
{
  "責務": { "to_string(EvidenceKind)": "判定の根拠の種類を機械可読な名前に変換する" },
  "引数": { "evidence": "判定の根拠の種類" },
  "戻り値": { "name": "snake_case の名前（例: proof）。未知の値は invalid を返す" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(EvidenceKind evidence) noexcept;

/*
{
  "責務": { "to_string(ReplyKind)": "相手の応手の分類を機械可読な名前に変換する" },
  "引数": { "kind": "相手の応手の分類" },
  "戻り値": { "name": "snake_case の名前（例: counter_check）。未知の値は invalid を返す" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(ReplyKind kind) noexcept;

/*
{
  "責務": { "requires_proof": "判定結果の分類が、全幅の証明を必要とするかを返す" },
  "処理": [
    "Unknown だけは証明を必要としないと判定する",
    "それ以外の分類は証明を必要とすると判定する"
  ],
  "引数": { "label": "判定結果の分類" },
  "戻り値": { "required": "証明を必要とするなら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool requires_proof(ThreatLabel label) noexcept;

/*
{
  "責務": { "is_consistent": "判定結果の分類と根拠の種類の組み合わせが、証明と推定の区別に反しないかを検査する" },
  "処理": [
    "分類が証明を必要とし、根拠が Proof でなければ不整合とする",
    "それ以外は整合とする"
  ],
  "引数": { "result": "検査する判定結果" },
  "戻り値": { "consistent": "整合なら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_consistent(const ThreatResult& result) noexcept;

/*
{
  "責務": { "required_fixture_labels": "必至・詰めろの検証 fixture が必ず網羅すべき判定結果の分類を返す" },
  "処理": [
    "必至、詰めろだが受かる、反撃で負ける、非王手の正解、unknown の順で返す"
  ],
  "引数": {},
  "戻り値": { "labels": "網羅すべき分類の一覧（順序に意味はない）" },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<ThreatLabel> required_fixture_labels();

/*
{
  "責務": { "ThreatFixture": "必至・詰めろの検証 fixture の1件（局面・対象・期待する判定結果）を表す" },
  "フィールド": {
    "name": "fixture の識別名",
    "sfen": "局面（SFEN）。実局面の作成は探索本体と詰み証明（#191・#192 後続）に依存するため、現時点では実データを持たない",
    "kind": "判定の対象（必至か詰めろか）",
    "expected": "期待する判定結果（分類と根拠の種類）"
  },
  "補足": ["期待する根拠が Proof でない fixture は、証明済みの分類を持てない（is_consistent で検査する）。"]
}
*/
struct ThreatFixture {
    std::string_view name;
    std::string_view sfen;
    ThreatKind kind{ThreatKind::Hisshi};
    ThreatResult expected{};
};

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
std::vector<ThreatLabel> missing_fixture_labels(const std::vector<ThreatFixture>& fixtures);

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
bool all_fixtures_consistent(const std::vector<ThreatFixture>& fixtures) noexcept;

} /* namespace kadoka::tsumeru */
