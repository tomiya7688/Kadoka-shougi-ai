#include "kadoka/punishment/punishment_event.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>

namespace kadoka::punishment {
namespace {

/*
{
  "責務": {"is_unit_interval": "値が有限かつ0以上1以下か判定する"},
  "処理": ["有限かを確認する", "0以上1以下かを確認する"],
  "引数": {"value": "判定する値（重大度または信頼度）"},
  "戻り値": {"valid": "有効な値ならtrue"},
  "副作用": {},
  "エラー": {},
  "補足": ["値域は blame の CollapseEvent 検査と同じ [0, 1]"]
}
*/
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": {"is_complete_provenance": "由来情報の全項目が空でないか判定する"},
  "処理": ["Provenance の全項目を確認し、一つでも空があれば偽にする"],
  "引数": {"provenance": "判定する由来情報"},
  "戻り値": {"complete": "全項目が空でなければtrue"},
  "副作用": {},
  "エラー": {},
  "補足": ["書式（識別子の形など）は未決のため、ここでは空かどうかだけを見る（依存: 学習基盤、#297）"]
}
*/
bool is_complete_provenance(const Provenance& provenance) {
    return !provenance.dataset_id.empty() && !provenance.game_id.empty() && !provenance.sample_id.empty() &&
           !provenance.detector_id.empty() && !provenance.detector_version.empty() &&
           !provenance.evaluator_source.empty() && !provenance.config_hash.empty();
}

/*
{
  "責務": {"append_json_string": "文字列を JSON の文字列リテラルとして出力列へ追加する"},
  "処理": [
    "引用符と円記号をバックスラッシュでエスケープする",
    "制御文字（0x20未満）を \\u00XX の形で書く",
    "それ以外の文字はそのまま書く"
  ],
  "引数": {
    "out": "追加先の文字列",
    "text": "書く文字列"
  },
  "戻り値": {},
  "副作用": {"out": "文字列リテラルを末尾へ追加する"},
  "エラー": {},
  "補足": ["16進数は小文字で書き、出力を一意にする"]
}
*/
void append_json_string(std::string& out, const std::string_view text) {
    constexpr char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (byte < 0x20) {
            out += "\\u00";
            out.push_back(hex[byte >> 4]);
            out.push_back(hex[byte & 0x0f]);
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
}

/*
{
  "責務": {"append_json_number": "有限な実数を最短の往復可能な表現で出力列へ追加する"},
  "処理": ["std::to_chars で最短表現を作る", "作った文字列を末尾へ追加する"],
  "引数": {
    "out": "追加先の文字列",
    "value": "書く実数（validate_event 済みの有限値）"
  },
  "戻り値": {},
  "副作用": {"out": "数値の文字列を末尾へ追加する"},
  "エラー": {},
  "補足": ["同じ値は常に同じ文字列になり、処理系の書式設定（ロケール）に依存しない"]
}
*/
void append_json_number(std::string& out, const double value) {
    // 最短表現は 64 文字に収まる（倍精度の場合）
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

/*
{
  "責務": {"append_optional_number": "任意の非負整数を、値があれば数値、無ければ null として出力列へ追加する"},
  "処理": ["値が無ければ null を書く", "値があれば十進数で書く"],
  "引数": {
    "out": "追加先の文字列",
    "value": "書く任意の整数"
  },
  "戻り値": {},
  "副作用": {"out": "数値または null を末尾へ追加する"},
  "エラー": {},
  "補足": ["JSON の null で欠落を表し、0 と区別する"]
}
*/
void append_optional_number(std::string& out, const std::optional<std::size_t>& value) {
    if (value.has_value())
        out += std::to_string(*value);
    else
        out += "null";
}

/*
{
  "責務": {"append_event_json": "1つの出来事を固定の順番のキーを持つ JSON オブジェクトとして出力列へ追加する"},
  "処理": [
    "種類・発生手数・局面の識別子・重大度・信頼度・根拠を、この順に書く",
    "由来情報を、Provenance の宣言順に書く",
    "任意項目（反撃の開始手数・強制負けまでの手数）を、無ければ null で書く"
  ],
  "引数": {
    "out": "追加先の文字列",
    "event": "書く出来事（validate_event 済み）"
  },
  "戻り値": {},
  "副作用": {"out": "JSON オブジェクトを末尾へ追加する"},
  "エラー": {},
  "補足": ["キーの順番は直列化の形式の一部のため、変更しない"]
}
*/
void append_event_json(std::string& out, const PunishmentEvent& event) {
    const auto& p = event.provenance;
    out += "{\"kind\":";
    append_json_string(out, kind_name(event.kind));
    out += ",\"observed_ply\":";
    out += std::to_string(event.observed_ply);
    out += ",\"position_id\":";
    append_json_string(out, event.position_id);
    out += ",\"severity\":";
    append_json_number(out, event.severity);
    out += ",\"confidence\":";
    append_json_number(out, event.confidence);
    out += ",\"evidence\":";
    append_json_string(out, event.evidence);
    out += ",\"provenance\":{\"dataset_id\":";
    append_json_string(out, p.dataset_id);
    out += ",\"game_id\":";
    append_json_string(out, p.game_id);
    out += ",\"sample_id\":";
    append_json_string(out, p.sample_id);
    out += ",\"detector_id\":";
    append_json_string(out, p.detector_id);
    out += ",\"detector_version\":";
    append_json_string(out, p.detector_version);
    out += ",\"evaluator_source\":";
    append_json_string(out, p.evaluator_source);
    out += ",\"config_hash\":";
    append_json_string(out, p.config_hash);
    out += "}";
    out += ",\"refutation_start_ply\":";
    append_optional_number(out, event.refutation_start_ply);
    out += ",\"forced_loss_distance\":";
    append_optional_number(out, event.forced_loss_distance);
    out += "}";
}

} // namespace

/*
{
  "責務": {"kind_name": "出来事の種類を直列化用の固定の名前に変換する"},
  "処理": ["列挙値ごとに固定の英語名を返す", "範囲外の値は例外にする"],
  "引数": {"kind": "変換する種類"},
  "戻り値": {"name": "種類の固定の名前（例: EvalDrop）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "種類が列挙の範囲外の場合"},
  "補足": ["名前は列挙名と同じ。直列化の形式の一部のため、変更しない"]
}
*/
std::string_view kind_name(const PunishmentKind kind) {
    switch (kind) {
    case PunishmentKind::EvalDrop:
        return "EvalDrop";
    case PunishmentKind::MaterialLoss:
        return "MaterialLoss";
    case PunishmentKind::KingSafetyCollapse:
        return "KingSafetyCollapse";
    case PunishmentKind::TacticalRefutation:
        return "TacticalRefutation";
    case PunishmentKind::ForcedLossEntry:
        return "ForcedLossEntry";
    case PunishmentKind::MateThreat:
        return "MateThreat";
    case PunishmentKind::MobilityCollapse:
        return "MobilityCollapse";
    case PunishmentKind::Other:
        return "Other";
    }
    throw std::invalid_argument("kind is out of range");
}

/*
{
  "責務": {"validate_event": "1つの出来事が共通スキーマの値域を満たすか確認する"},
  "処理": [
    "種類が列挙の範囲内か確認する",
    "重大度と信頼度が有限かつ0以上1以下か確認する",
    "局面の識別子が空でないか確認する",
    "由来情報の全項目が空でないか確認する",
    "反撃の開始手数がある場合、発生手数以上か確認する"
  ],
  "引数": {"event": "検査する出来事"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "種類が範囲外、重大度または信頼度が非有限または範囲外、局面の識別子または由来の項目が空、反撃の開始手数が発生手数より前の場合"},
  "補足": ["負の発生手数は std::size_t の型で表せないため検査しない"]
}
*/
void validate_event(const PunishmentEvent& event) {
    // 列挙の最後の値（Other）より大きい値は範囲外として拒否する。負の値は符号なしに直すと大きくなるため同じく拒否される
    const auto kind_value = static_cast<unsigned>(event.kind);
    if (kind_value > static_cast<unsigned>(PunishmentKind::Other))
        throw std::invalid_argument("kind is out of range");
    if (!is_unit_interval(event.severity))
        throw std::invalid_argument("severity must be finite and within [0, 1]");
    if (!is_unit_interval(event.confidence))
        throw std::invalid_argument("confidence must be finite and within [0, 1]");
    if (event.position_id.empty())
        throw std::invalid_argument("position_id must not be empty");
    if (!is_complete_provenance(event.provenance))
        throw std::invalid_argument("provenance fields must not be empty");
    if (event.refutation_start_ply.has_value() && *event.refutation_start_ply < event.observed_ply)
        throw std::invalid_argument("refutation_start_ply must not be before observed_ply");
}

/*
{
  "責務": {"validate_events": "出来事の一覧が全て有効で、同じ出来事が重複していないか確認する"},
  "処理": ["各出来事を validate_event で検査する", "（局面の識別子、発生手数、種類）の組を集合へ入れ、既に入っている組は重複として拒否する"],
  "引数": {"events": "検査する出来事の一覧"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "いずれかの出来事が無効、または同じ組の出来事が重複する場合"},
  "補足": ["重複の判定は組だけで行う。重大度・信頼度・根拠・由来は見ない"]
}
*/
void validate_events(const std::span<const PunishmentEvent> events) {
    // 既に見た（局面の識別子、発生手数、種類）の組
    std::set<std::tuple<std::string, std::size_t, PunishmentKind>> seen;
    for (const auto& event : events) {
        validate_event(event);
        const auto key = std::make_tuple(event.position_id, event.observed_ply, event.kind);
        if (!seen.insert(key).second)
            throw std::invalid_argument("duplicate event (position_id, observed_ply, kind)");
    }
}

/*
{
  "責務": {"filter_by_kind": "出来事の一覧から指定した種類の出来事だけを取り出す"},
  "処理": ["validate_events で一覧全体を検査する", "種類が一致する出来事を入力の順番のまま集める"],
  "引数": {"events": "絞り込む出来事の一覧", "kind": "取り出す種類"},
  "戻り値": {"filtered": "指定した種類の出来事の一覧（入力の順番を保つ。該当がなければ空）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "validate_events が拒否する一覧の場合"},
  "補足": ["検査を通した一覧だけを絞り込むため、戻り値の出来事は全て有効"]
}
*/
std::vector<PunishmentEvent> filter_by_kind(const std::span<const PunishmentEvent> events, const PunishmentKind kind) {
    validate_events(events);
    std::vector<PunishmentEvent> filtered;
    for (const auto& event : events) {
        if (event.kind == kind)
            filtered.push_back(event);
    }
    return filtered;
}

/*
{
  "責務": {"calibrate_severity": "観測された悪化量を、重大度の値域 [0, 1) へ飽和させて写す"},
  "処理": [
    "悪化量が有限かつ0以上、半値点が有限かつ正であることを確認する",
    "悪化量 / (悪化量 + 半値点) を返す"
  ],
  "引数": {
    "deterioration": "検出器が観測した悪化量（非負。単位は検出器ごとの生の値）",
    "half_point": "重大度が 0.5 になる悪化量（正。検出器ごとに実測して決める）"
  },
  "戻り値": {"severity": "[0, 1) の重大度。悪化量が大きいほど単調に増える"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "悪化量が非有限または負、または半値点が非有限または0以下の場合"},
  "補足": ["半値点の具体的な値は未決のため、この関数は値を持たない（依存: 学習基盤、#297）"]
}
*/
double calibrate_severity(const double deterioration, const double half_point) {
    if (!std::isfinite(deterioration) || deterioration < 0.0)
        throw std::invalid_argument("deterioration must be finite and non-negative");
    if (!std::isfinite(half_point) || half_point <= 0.0)
        throw std::invalid_argument("half_point must be finite and positive");
    return deterioration / (deterioration + half_point);
}

/*
{
  "責務": {"is_temporal_overlap": "2つの出来事が同じ対局で発生手数の差が窓以内か判定する（重複統合の候補の境界）"},
  "処理": [
    "dataset_id と game_id が両方一致するか確認する",
    "発生手数の差の絶対値が window_plies 以下か確認する"
  ],
  "引数": {
    "a": "比較する出来事",
    "b": "比較する出来事",
    "window_plies": "重なりとみなす手数の差（呼び出し側が決める）"
  },
  "戻り値": {"overlap": "同じ対局で手数の差が窓以内ならtrue"},
  "副作用": {},
  "エラー": {},
  "補足": ["統合の規則は未決のため、この関数は候補の判定だけを行う（依存: 学習基盤、#297）"]
}
*/
bool is_temporal_overlap(const PunishmentEvent& a, const PunishmentEvent& b, const std::size_t window_plies) {
    if (a.provenance.dataset_id != b.provenance.dataset_id || a.provenance.game_id != b.provenance.game_id)
        return false;
    const std::size_t gap =
        a.observed_ply > b.observed_ply ? a.observed_ply - b.observed_ply : b.observed_ply - a.observed_ply;
    return gap <= window_plies;
}

/*
{
  "責務": {"serialize_events": "出来事の一覧を、入力の順番に依存しない決定的な JSON 配列の文字列にする"},
  "処理": [
    "validate_events で一覧全体を検査する",
    "（局面の識別子、発生手数、種類）の順に並べたポインタの一覧を作る",
    "各出来事を append_event_json で書き、カンマで区切って角括弧で囲む"
  ],
  "引数": {"events": "直列化する出来事の一覧"},
  "戻り値": {"json": "出来事の JSON 配列の文字列（一覧が空なら []）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "validate_events が拒否する一覧の場合"},
  "補足": [
    "同じ出来事の集合は、入力の順番が違っても同じ文字列になる（組が一意なので並びは全順序で決まる）",
    "直列化の形式は保存済みの記録と対応するため、変更する場合は版を上げる"
  ]
}
*/
std::string serialize_events(const std::span<const PunishmentEvent> events) {
    validate_events(events);

    std::vector<const PunishmentEvent*> ordered;
    ordered.reserve(events.size());
    for (const auto& event : events)
        ordered.push_back(&event);
    std::sort(ordered.begin(), ordered.end(), [](const PunishmentEvent* a, const PunishmentEvent* b) {
        return std::make_tuple(a->position_id, a->observed_ply, static_cast<unsigned>(a->kind)) <
               std::make_tuple(b->position_id, b->observed_ply, static_cast<unsigned>(b->kind));
    });

    std::string json = "[";
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        if (i > 0)
            json.push_back(',');
        append_event_json(json, *ordered[i]);
    }
    json.push_back(']');
    return json;
}

} // namespace kadoka::punishment
