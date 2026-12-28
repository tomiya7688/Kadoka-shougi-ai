#pragma once

// {
//   責務: [Specialty設定（objective_id・objective_version・preset・weight・params）の解析と、正規化文字列からのconfig hashを提供する],
//   依存: [kadoka_shogi_json（設定JSONの解析）]
// }

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::specialty {

// {
//   責務: [SpecialtyPreset: 基準評価との合成方法の種類を表す],
//   値: [Pure: 基準評価を使わず specialty のみで決める] [Integrated: 基準評価と specialty を合成する]
// }
enum class SpecialtyPreset : std::uint8_t {
    Pure,
    Integrated,
};

// {
//   責務: [SpecialtyParam: Objectiveのパラメータ1件を、正規化したJSON値の文字列として保持する],
//   フィールド: [key: パラメータ名（空でない）] [json_value: 正規化したJSON値（null・真偽・有限の数値・文字列のいずれか）],
//   副作用: [なし],
//   エラー: [なし]
// }
struct SpecialtyParam {
    std::string key;
    std::string json_value;
};

// {
//   責務: [SpecialtyConfig: 1つのSpecialty AIの設定を表す],
//   フィールド: [objective_id: 評価関数の識別子（英小文字・数字・_ の1〜64文字で先頭は英字）]
//              [objective_version: 評価関数の版（1以上）] [preset: 合成方法] [weight: 合成時の重み（0以上の有限値）]
//              [params: パラメータ（key の昇順に並べる）],
//   副作用: [なし],
//   エラー: [なし]
// }
struct SpecialtyConfig {
    std::string objective_id;
    int objective_version{1};
    SpecialtyPreset preset{SpecialtyPreset::Pure};
    double weight{1.0};
    std::vector<SpecialtyParam> params{};
};

// {
//   責務: [parse_specialty_config: 設定JSON（最上位に "specialty" オブジェクトを持つ）を解析し、検査済みの SpecialtyConfig にする],
//   処理: [1: JSONを解析する] [2: 未知のキーと必須キーの欠落を拒否する] [3: 各値の型と範囲を検査する] [4: params を key の昇順に並べる],
//   引数: [json_text: 設定JSONの文字列],
//   戻り値: [config: 検査済みの設定],
//   副作用: [なし],
//   エラー: [JSON不正・未知のキー・型不一致・範囲外・未知のpresetは invalid_argument]
// }
SpecialtyConfig parse_specialty_config(std::string_view json_text);

// {
//   責務: [canonical_specialty_config: 設定を一意な正規化JSON文字列にする（同じ設定は必ず同じ文字列になる）],
//   処理: [1: キーを固定順に並べる] [2: params を key の昇順に並べる] [3: 数値を有限の倍精度の表記にする],
//   引数: [config: 正規化する設定],
//   戻り値: [text: 正規化したJSON文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string canonical_specialty_config(const SpecialtyConfig& config);

// {
//   責務: [fnv1a64: バイト列のFNV-1a 64bitハッシュを計算する],
//   処理: [1: offset basis から始める] [2: 各バイトを XOR して prime を掛ける],
//   引数: [bytes: ハッシュするバイト列],
//   戻り値: [hash: 64bitのハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t fnv1a64(std::string_view bytes) noexcept;

// {
//   責務: [specialty_config_hash: 正規化した設定文字列のFNV-1a 64bitを config hash として返す],
//   処理: [1: canonical_specialty_config で正規化する] [2: fnv1a64 でハッシュする],
//   引数: [config: 対象の設定],
//   戻り値: [hash: config hash],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t specialty_config_hash(const SpecialtyConfig& config);

} // namespace kadoka::specialty
