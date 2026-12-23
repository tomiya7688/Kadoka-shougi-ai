#include "kadoka/hyper_alcohol/hyper_alcohol.hpp"

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::hyper_alcohol {

namespace {

/* {
  "責務": "[kAlcoholStateNames: 急襲の段階の表示名を列挙順に保持する静的な表]",
  "補足": "[AlcoholState の列挙の順序と一致させる]"
} */
constexpr std::array<std::string_view, 11> kAlcoholStateNames = {
    "SOBER_SETUP", "FIRST_SHOT",   "HIGH",         "HYPER",      "TRAP_TRIGGERED", "RESISTED",
    "HANGOVER",    "SWITCH_DRINK", "SECOND_ROUND", "DESCENDANT", "OUTSIDE",
};

/* {
  "責務": "[kIdentityModeNames: identity の表示名を列挙順に保持する静的な表]",
  "補足": "[IdentityMode の列挙の順序と一致させる]"
} */
constexpr std::array<std::string_view, 2> kIdentityModeNames = {
    "OPEN_IDENTITY",
    "HIDDEN_IDENTITY",
};

/* {
  "責務": "[kProvenanceNames: 由来の表示名を列挙順に保持する静的な表]",
  "補足": "[Provenance の列挙の順序と一致させる]"
} */
constexpr std::array<std::string_view, 10> kProvenanceNames = {
    "CLASSICAL_ONIGOROSHI", "KNOWN_CLASSICAL_DEFENSE",
    "NEW_ONIGOROSHI",       "ISHIDA_TRANSITION",
    "LONG_GAME_TRANSITION", "MODERN_ENGINE_REFUTATION",
    "AI_REPAIRED_BRANCH",   "RECOVERY",
    "SECOND_ATTACK",        "DESCENDANT",
};

/* {
  "責務": "[kPureTechniqueNames: 参照実装の機械名を列挙順に保持する静的な表]",
  "補足": "[PureTechnique の列挙の順序と一致させる]"
} */
constexpr std::array<std::string_view, 2> kPureTechniqueNames = {
    "pure_advanced_knight_attack_v1",
    "pure_trap_soundness_tradeoff_v1",
};

/* {
  "責務": "[require_unit: 値が [0,1] の有限値かを確かめる内部補助]",
  "処理": "[1: 非有限または範囲外なら invalid_argument] [2: 問題が無ければ何もしない]",
  "引数": "[value: 確かめる値] [name: 失敗時の項目名]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[非有限または [0,1] の外は invalid_argument]"
} */
void require_unit(double value, std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument("hyper_alcohol: " + std::string(name) + " must be finite in [0,1]");
}

/* {
  "責務": "[name_at: 列挙の添字で表から表示名を引く内部補助]",
  "処理": "[1: 添字が表の範囲外なら invalid_argument] [2: 表の要素を返す]",
  "引数": "[table: 表示名の表] [index: 列挙の添字]",
  "戻り値": "[name: 表示名]",
  "副作用": "[なし]",
  "エラー": "[範囲外の添字は invalid_argument]"
} */
template <std::size_t N> std::string_view name_at(const std::array<std::string_view, N>& table, std::size_t index) {
    if (index >= N)
        throw std::invalid_argument("hyper_alcohol: unknown enum value");
    return table[index];
}

} // namespace

/* {
  "責務": "[advanced_knight_value: 高跳びの桂の価値を求める（定義は実装詳細の式どおり）]",
  "処理": "[1: 7項をそれぞれ確かめる] [2: 正の4項の和から負の3項の和を引く]",
  "引数": "[inputs: 桂の評価の入力]",
  "戻り値": "[value: 桂の価値]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
double advanced_knight_value(const AdvancedKnightInputs& inputs) {
    require_unit(inputs.fork_pressure, "fork_pressure");
    require_unit(inputs.square_control, "square_control");
    require_unit(inputs.tempo_gain, "tempo_gain");
    require_unit(inputs.attack_synergy, "attack_synergy");
    require_unit(inputs.capture_risk, "capture_risk");
    require_unit(inputs.retreat_impossibility, "retreat_impossibility");
    require_unit(inputs.stranded_probability, "stranded_probability");
    const double gain = inputs.fork_pressure + inputs.square_control + inputs.tempo_gain + inputs.attack_synergy;
    const double loss = inputs.capture_risk + inputs.retreat_impossibility + inputs.stranded_probability;
    return gain - loss;
}

/* {
  "責務": "[alcohol_concentration: 急襲の濃度を5項の和として求める]",
  "処理": "[1: 5項をそれぞれ確かめる] [2: 和を返す]",
  "引数": "[inputs: 急襲の濃度の入力]",
  "戻り値": "[concentration: 濃度]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
double alcohol_concentration(const ConcentrationInputs& inputs) {
    require_unit(inputs.tactical_commitment, "tactical_commitment");
    require_unit(inputs.irreversible_attack_moves, "irreversible_attack_moves");
    require_unit(inputs.sacrifice_amount, "sacrifice_amount");
    require_unit(inputs.king_exposure, "king_exposure");
    require_unit(inputs.knight_overextension, "knight_overextension");
    return inputs.tactical_commitment + inputs.irreversible_attack_moves + inputs.sacrifice_amount +
           inputs.king_exposure + inputs.knight_overextension;
}

/* {
  "責務": "[trap_value: 罠の価値を、相手の誤りの確率と罰の価値の積として求める]",
  "処理": "[1: 両引数を確かめる] [2: 積を返す]",
  "引数": "[opponent_error_probability: 相手が誤る確率] [punishment_value: 誤りを罰する価値]",
  "戻り値": "[value: 罠の価値]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の引数は invalid_argument]"
} */
double trap_value(double opponent_error_probability, double punishment_value) {
    require_unit(opponent_error_probability, "opponent_error_probability");
    require_unit(punishment_value, "punishment_value");
    return opponent_error_probability * punishment_value;
}

/* {
  "責務": "[onigoroshi_value: 鬼殺しの価値を、最善応手の価値を基準に求める]",
  "処理": "[1: 4項を確かめる] [2: 最善応手・上振れ・遷移の和から反駁の危険を引く]",
  "引数": "[inputs: 鬼殺しの価値の入力]",
  "戻り値": "[value: 鬼殺しの価値]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
double onigoroshi_value(const OnigoroshiInputs& inputs) {
    require_unit(inputs.best_response_value, "best_response_value");
    require_unit(inputs.exploit_upside, "exploit_upside");
    require_unit(inputs.transition_value, "transition_value");
    require_unit(inputs.refutation_risk, "refutation_risk");
    return inputs.best_response_value + inputs.exploit_upside + inputs.transition_value - inputs.refutation_risk;
}

/* {
  "責務": "[keeps_soundness: 最善応手の価値が下限以上かを判定する]",
  "処理": "[1: 下限と最善応手の価値を確かめる] [2: 最善応手の価値が下限以上かを返す]",
  "引数": "[inputs: 鬼殺しの価値の入力] [floor: 最善応手の価値の下限]",
  "戻り値": "[ok: 下限以上なら true]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の引数は invalid_argument]"
} */
bool keeps_soundness(const OnigoroshiInputs& inputs, double floor) {
    require_unit(floor, "floor");
    require_unit(inputs.best_response_value, "best_response_value");
    return inputs.best_response_value >= floor;
}

/* {
  "責務": "[recovery_value: 攻めが止まった後の回収価値を求める]",
  "処理": "[1: 5項を確かめる] [2: 正の4項の和から恒久的な損失を引く]",
  "引数": "[inputs: 回収価値の入力]",
  "戻り値": "[value: 回収価値]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
double recovery_value(const RecoveryInputs& inputs) {
    require_unit(inputs.survival, "survival");
    require_unit(inputs.transition_quality, "transition_quality");
    require_unit(inputs.compensation, "compensation");
    require_unit(inputs.future_attack, "future_attack");
    require_unit(inputs.permanent_structure_loss, "permanent_structure_loss");
    return inputs.survival + inputs.transition_quality + inputs.compensation + inputs.future_attack -
           inputs.permanent_structure_loss;
}

/* {
  "責務": "[surprise_dependency: 非公開と公開の勝率の差を、奇襲への依存度として求める]",
  "処理": "[1: 両勝率を確かめる] [2: hidden から open を引く]",
  "引数": "[win_rate_hidden: HIDDEN_IDENTITY の勝率] [win_rate_open: OPEN_IDENTITY の勝率]",
  "戻り値": "[dependency: 奇襲依存度]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の勝率は invalid_argument]"
} */
double surprise_dependency(double win_rate_hidden, double win_rate_open) {
    require_unit(win_rate_hidden, "win_rate_hidden");
    require_unit(win_rate_open, "win_rate_open");
    return win_rate_hidden - win_rate_open;
}

/* {
  "責務": "[open_identity_viable: OPEN_IDENTITY の勝率が下限以上かを判定する]",
  "処理": "[1: 勝率と下限を確かめる] [2: 勝率が下限以上かを返す]",
  "引数": "[win_rate_open: OPEN_IDENTITY の勝率] [floor: 戦えているとみなす下限]",
  "戻り値": "[ok: 下限以上なら true]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の引数は invalid_argument]"
} */
bool open_identity_viable(double win_rate_open, double floor) {
    require_unit(win_rate_open, "win_rate_open");
    require_unit(floor, "floor");
    return win_rate_open >= floor;
}

/* {
  "責務": "[oni_affinity: 特徴と重みの内積を、鬼殺し territory の親和度として求める]",
  "処理": "[1: 個数が等しく空でないことを確かめる] [2: 特徴を [0,1]、重みを 0 以上の有限値として確かめる] [3: 内積を返す]",
  "引数": "[features: 局面の特徴] [weights: 特徴ごとの重み]",
  "戻り値": "[affinity: 親和度]",
  "副作用": "[なし]",
  "エラー": "[個数の不一致・空・範囲外は invalid_argument]"
} */
double oni_affinity(std::span<const double> features, std::span<const double> weights) {
    if (features.empty() || features.size() != weights.size())
        throw std::invalid_argument("oni_affinity: features and weights must be non-empty and the same size");
    double sum = 0.0;
    for (std::size_t i = 0; i < features.size(); ++i) {
        require_unit(features[i], "feature");
        if (!std::isfinite(weights[i]) || weights[i] < 0.0)
            throw std::invalid_argument("oni_affinity: weight must be finite and non-negative");
        sum += features[i] * weights[i];
    }
    return sum;
}

/* {
  "責務": "[alcohol_state_name: 急襲の段階の表示名を返す]",
  "処理": "[1: 添字で表から引く] [2: 表に無ければ例外]",
  "引数": "[state: 急襲の段階]",
  "戻り値": "[name: 表示名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
std::string_view alcohol_state_name(AlcoholState state) {
    return name_at(kAlcoholStateNames, static_cast<std::size_t>(state));
}

/* {
  "責務": "[alcohol_state_from_name: 表示名から急襲の段階を引く]",
  "処理": "[1: 表を先頭から比較する] [2: 一致した段階を返し、無ければ nullopt]",
  "引数": "[name: 表示名]",
  "戻り値": "[state: 一致した段階。無ければ nullopt]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<AlcoholState> alcohol_state_from_name(std::string_view name) {
    for (std::size_t i = 0; i < kAlcoholStateNames.size(); ++i) {
        if (kAlcoholStateNames[i] == name)
            return static_cast<AlcoholState>(i);
    }
    return std::nullopt;
}

/* {
  "責務": "[identity_mode_name: identity の表示名を返す]",
  "処理": "[1: 添字で表から引く] [2: 表に無ければ例外]",
  "引数": "[mode: identity]",
  "戻り値": "[name: 表示名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
std::string_view identity_mode_name(IdentityMode mode) {
    return name_at(kIdentityModeNames, static_cast<std::size_t>(mode));
}

/* {
  "責務": "[provenance_name: 枝の由来の表示名を返す]",
  "処理": "[1: 添字で表から引く] [2: 表に無ければ例外]",
  "引数": "[provenance: 由来]",
  "戻り値": "[name: 表示名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
std::string_view provenance_name(Provenance provenance) {
    return name_at(kProvenanceNames, static_cast<std::size_t>(provenance));
}

/* {
  "責務": "[pure_technique_name: 参照実装の機械名を返す]",
  "処理": "[1: 添字で表から引く] [2: 表に無ければ例外]",
  "引数": "[technique: 参照実装の技法]",
  "戻り値": "[name: 機械名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
std::string_view pure_technique_name(PureTechnique technique) {
    return name_at(kPureTechniqueNames, static_cast<std::size_t>(technique));
}

} /* namespace kadoka::hyper_alcohol */
