#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::punishment {

/*
{
  "責務": {"PunishmentKind": "崩壊（Collapse）と罰（Punishment）の出来事の種類を表す列挙"},
  "補足": [
    "崩壊の種類（KingSafetyCollapse・MobilityCollapse）と罰の種類を同じ列挙で扱う",
    "値の追加は末尾に行い、既存の値の順序を変えない（保存済みの記録と対応させるため）"
  ]
}
*/
enum class PunishmentKind {
    EvalDrop,
    MaterialLoss,
    KingSafetyCollapse,
    TacticalRefutation,
    ForcedLossEntry,
    MateThreat,
    MobilityCollapse,
    Other,
};

/*
{
  "責務": {"Provenance": "出来事をどのデータ・検出器・設定から得たかを追跡するための由来情報"},
  "フィールド": {
    "dataset_id": "データセットの識別子（空でない）",
    "game_id": "対局の識別子（空でない）",
    "sample_id": "サンプルの識別子（空でない）",
    "detector_id": "検出器の識別子（空でない）",
    "detector_version": "検出器の版（空でない）",
    "evaluator_source": "評価器・探索源の識別子（空でない）",
    "config_hash": "検出に使った設定のハッシュ（空でない）"
  },
  "補足": [
    "全項目を必須とし、教師ラベルを後から再生成・比較できるようにする",
    "識別子・版・ハッシュの書式は未決（依存: 学習基盤、#297）。この版では空でないことだけを検査する"
  ]
}
*/
struct Provenance {
    std::string dataset_id;
    std::string game_id;
    std::string sample_id;
    std::string detector_id;
    std::string detector_version;
    std::string evaluator_source;
    std::string config_hash;
};

/*
{
  "責務": {"PunishmentEvent": "崩壊または罰の出来事を、種類・発生手数・局面の識別子・重大度・信頼度・根拠・由来で表す"},
  "フィールド": {
    "kind": "出来事の種類（PunishmentKind の列挙値）",
    "observed_ply": "発生手数（0始まり）",
    "position_id": "局面の識別子（空でない）",
    "severity": "重大度（有限、0以上1以下）。悪手確率ではなく観測された悪化の深刻度",
    "confidence": "信頼度（有限、0以上1以下）。検出の確からしさで、重大度とは別に持つ",
    "evidence": "根拠（検出に使った情報の説明文）",
    "provenance": "由来情報（Provenance の全項目が空でないこと）"
  },
  "補足": [
    "重大度の値域は CollapseEvent（blame）と同じ [0, 1] とする",
    "局面からの検出・学習・Core への接続は未実装（依存: Core / 学習基盤、#297）"
  ]
}
*/
struct PunishmentEvent {
    PunishmentKind kind = PunishmentKind::Other;
    std::size_t observed_ply = 0;
    std::string position_id;
    double severity = 0.0;
    double confidence = 0.0;
    std::string evidence;
    Provenance provenance;
};

/*
{
  "責務": {"kind_name": "出来事の種類を直列化用の固定の名前に変換する"},
  "処理": ["列挙値ごとに固定の英語名を返す"],
  "引数": {"kind": "変換する種類"},
  "戻り値": {"name": "種類の固定の名前（例: EvalDrop）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "種類が列挙の範囲外の場合"},
  "補足": ["名前は列挙名と同じ。直列化の形式の一部のため、変更しない"]
}
*/
std::string_view kind_name(PunishmentKind kind);

/*
{
  "責務": {"validate_event": "1つの出来事が共通スキーマの値域を満たすか確認する"},
  "処理": [
    "種類が列挙の範囲内か確認する",
    "重大度と信頼度が有限かつ0以上1以下か確認する",
    "局面の識別子が空でないか確認する",
    "由来情報の全項目が空でないか確認する"
  ],
  "引数": {"event": "検査する出来事"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "種類が範囲外、重大度または信頼度が非有限または範囲外、局面の識別子または由来の項目が空の場合"},
  "補足": ["発生手数は std::size_t のため負にならない。根拠は自由記述で、ここでは検査しない"]
}
*/
void validate_event(const PunishmentEvent& event);

/*
{
  "責務": {"validate_events": "出来事の一覧が全て有効で、同じ出来事が重複していないか確認する"},
  "処理": [
    "各出来事を validate_event で検査する",
    "（局面の識別子、発生手数、種類）の組が一覧内で重複していないか確認する"
  ],
  "引数": {"events": "検査する出来事の一覧"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "いずれかの出来事が無効、または同じ組の出来事が重複する場合"},
  "補足": ["重大度・信頼度・根拠・由来が異なっていても、組が同じなら重複とみなす。同じ局面で種類が違う出来事は別の出来事として扱う"]
}
*/
void validate_events(std::span<const PunishmentEvent> events);

/*
{
  "責務": {"filter_by_kind": "出来事の一覧から指定した種類の出来事だけを取り出す"},
  "処理": [
    "validate_events で一覧全体を検査する",
    "種類が一致する出来事を入力の順番のまま集める"
  ],
  "引数": {
    "events": "絞り込む出来事の一覧",
    "kind": "取り出す種類"
  },
  "戻り値": {"filtered": "指定した種類の出来事の一覧（入力の順番を保つ。該当がなければ空）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "validate_events が拒否する一覧の場合"},
  "補足": ["種類の境界は呼び出し側が決める。この関数は崩壊と罰を区別せず、列挙値だけで絞り込む"]
}
*/
std::vector<PunishmentEvent> filter_by_kind(std::span<const PunishmentEvent> events, PunishmentKind kind);

/*
{
  "責務": {"serialize_events": "出来事の一覧を、入力の順番に依存しない決定的な JSON 配列の文字列にする"},
  "処理": [
    "validate_events で一覧全体を検査する",
    "（局面の識別子、発生手数、種類）の順に並べた複製を作る",
    "各出来事をキーの順番を固定した JSON オブジェクトとして書く",
    "重大度と信頼度は最短の往復可能な表現（std::to_chars）で書く",
    "文字列は JSON の規則に従ってエスケープする"
  ],
  "引数": {"events": "直列化する出来事の一覧"},
  "戻り値": {"json": "出来事の JSON 配列の文字列（一覧が空なら []）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "validate_events が拒否する一覧の場合"},
  "補足": [
    "同じ出来事の集合は、入力の順番が違っても同じ文字列になる",
    "直列化の形式は保存済みの記録と対応するため、変更する場合は版を上げる"
  ]
}
*/
std::string serialize_events(std::span<const PunishmentEvent> events);

} // namespace kadoka::punishment
