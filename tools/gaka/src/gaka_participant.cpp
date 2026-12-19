#include "kadoka/gaka/gaka_participant.hpp"

#include "kadoka/best/manifest.hpp"

#include <cmath>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>

namespace kadoka::gaka {
namespace {

// Gaka の個体の family と model 参照（Registry の ASCII token 制約に合う）
constexpr const char* kGakaFamily = "gaka";
constexpr const char* kGakaModelId = "gaka_art_v1";
constexpr const char* kGakaModelVersion = "1";

/* {
  "責務": "format_double: 設定値の実数を、往復可能な %.17g の文字列にする（std::to_string の小数点以下6桁では差が潰れるため）",
  "処理": ["1: -0.0 は 0.0 に正規化する", "2: %.17g で書式化する"],
  "引数": "value: 有限の実数",
  "戻り値": "往復可能な十進表現の文字列",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "同じ値は常に同じ文字列になる。呼び出し側は有限の値だけを渡す"
} */
std::string format_double(double value) {
    if (value == 0.0)
        value = 0.0;
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

} // namespace

/* {
  "責務": "make_gaka_participant: 描画 preset・絵評価器の設定・ガード preset から Gaka の Participant を作り、再現可能な ID を付ける",
  "処理": ["1: 設定・epsilon を検査する", "2: 描画・評価・ガードの設定を正規化した map から search_config_hash を作る", "3: 系統 experimental、層 raw、family gaka で Participant を組み立てる", "4: participant_id で ID を付けて返す"],
  "引数": ["preset: 描画の preset", "config: 絵評価器の設定", "guard: ガード preset", "epsilon: NearEqual の許容差（Pure では hash に入れない）"],
  "戻り値": "ID つきの Participant",
  "副作用": "なし",
  "エラー": "設定や epsilon が不正なら std::invalid_argument"
} */
best::Participant make_gaka_participant(RenderPreset preset, const ArtEvaluatorConfig& config, StrengthGuard guard,
                                        double epsilon) {
    validate_art_evaluator_config(config);
    if (!std::isfinite(epsilon) || epsilon < 0.0)
        throw std::invalid_argument("make_gaka_participant: epsilon must be a finite value of 0 or more");
    // Pure は epsilon を使わないので、同じ個体が epsilon の違いで別 ID にならないよう 0 に固定する
    const double effective_epsilon = guard == StrengthGuard::Pure ? 0.0 : epsilon;

    const std::map<std::string, std::string> search_config = {
        {"renderer_version", std::to_string(kBoardArtRendererVersion)},
        {"preset", std::string(preset_id(preset))},
        {"guard", std::string(guard_preset_name(guard))},
        {"epsilon", format_double(effective_epsilon)},
        {"evaluator_version", std::to_string(kArtEvaluatorVersion)},
        {"weight_balance", format_double(config.weights.balance)},
        {"weight_negative_space", format_double(config.weights.negative_space)},
        {"weight_contrast", format_double(config.weights.contrast)},
        {"weight_symmetry", format_double(config.weights.symmetry)},
        {"weight_focal", format_double(config.weights.focal)},
        {"weight_rhythm", format_double(config.weights.rhythm)},
        {"weight_complexity", format_double(config.weights.complexity)},
        {"negative_space_target", format_double(config.negative_space_target)},
    };

    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = kGakaFamily;
    participant.layer = best::LayerType::raw;
    participant.model_id = kGakaModelId;
    participant.model_version = kGakaModelVersion;
    participant.search_config_hash = best::compute_config_hash(search_config);
    participant.orchestrator_config_hash = best::compute_config_hash({{"orchestrator", "none_gaka_v1"}});
    participant.time_control_config_hash = best::compute_config_hash({{"time_control", "none_gaka_v1"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::gaka
