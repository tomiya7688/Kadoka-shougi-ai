#pragma once

#include "kadoka/runtime/resource_economy.hpp"

#include <string>
#include <string_view>

namespace kadoka::shogi::runtime {

/*
{
  "責務": "ボウケンシャA の参加者 identity hash に入る、設定以外の入力を表す（Issue #394）",
  "フィールド": {
    "hp_model_version": "HP 写像の版。空文字は不可",
    "mp_conversion_version": "MP と実時間の換算の版。空文字は不可",
    "skill_policy_version": "Skill 方針の版。空文字は不可",
    "hardware_profile": "計算機の profile を表す呼び出し側の文字列（中身は解釈しない）。空文字は不可",
    "time_control": "時間制御の種類。同じ AI でも時間制御が違えば別 identity"
  }
}
*/
struct ParticipantIdentityInput {
    std::string hp_model_version;
    std::string mp_conversion_version;
    std::string skill_policy_version;
    std::string hardware_profile;
    EconomyTimeControl time_control{EconomyTimeControl::SuddenDeath};
};

/*
{
  "責務": "時間制御の種類を identity 用の固定名に変換する",
  "処理": "SuddenDeath は sudden_death、Increment は increment、Byoyomi は byoyomi、Unlimited は unlimited を返す",
  "引数": {"control": "時間制御の種類"},
  "戻り値": "静的な文字列"
}
*/
[[nodiscard]] std::string_view time_control_name(EconomyTimeControl control) noexcept;

/*
{
  "責務": "Skill 登録簿の内容（各 Skill の版・費用・発動の目安）から loadout hash を求める",
  "処理": "Skill ごとに版・MP・各上限・trigger・全 MP 消費の有無を固定順の文字列にし、Skill 名を鍵とした map を SHA-256 config hash にする。登録順には依存しない。未設定の上限は none と書く",
  "引数": {"registry": "Skill 定義の登録簿"},
  "戻り値": "sha256: 接頭辞付きの 64 桁 16 進 hash",
  "エラー": "版の文字列に不正な UTF-8 が含まれる場合は std::invalid_argument"
}
*/
[[nodiscard]] std::string skill_loadout_hash(const SkillRegistry& registry);

/*
{
  "責務": "予約方針と MP 換算に使う設定から reserve policy hash を求める",
  "処理": "mp_max、ms_per_mp、safety_margin（ミリ秒）、expected_total_plies、reserve 割合と減衰量を鍵と値の map にし、SHA-256 config hash にする。実数は 17 桁の有効数字で書く",
  "引数": {"config": "資源経済の設定値"},
  "戻り値": "sha256: 接頭辞付きの 64 桁 16 進 hash"
}
*/
[[nodiscard]] std::string reserve_policy_hash(const EconomyConfig& config);

/*
{
  "責務": "ボウケンシャA の参加者 identity hash を求める（同じ設定でも時間制御が違えば別 ID）",
  "処理": "skill_loadout_hash、reserve_policy_hash と入力の版・hardware_profile・時間制御名を鍵と値の map にし、SHA-256 config hash にする",
  "引数": {
    "registry": "Skill 定義の登録簿",
    "config": "資源経済の設定値",
    "input": "identity に入る設定以外の入力"
  },
  "戻り値": "sha256: 接頭辞付きの 64 桁 16 進 hash",
  "エラー": "版または hardware_profile が空文字の場合、または不正な UTF-8 が含まれる場合は std::invalid_argument",
  "補足": "同一入力は同一 hash になり、どれか一つでも変えれば別 hash になる。改ざん検出や署名の役割は持たない"
}
*/
[[nodiscard]] std::string participant_identity_hash(const SkillRegistry& registry, const EconomyConfig& config,
                                                    const ParticipantIdentityInput& input);

} // namespace kadoka::shogi::runtime
