#include "kadoka/sequence/game_sequence.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::sequence {
namespace {

// 正解の確率の下限。0 に近い確率で -log が発散しないよう切り上げる（既存の数値許容差と同じ桁、Issue #245）
constexpr double kMinProbability = 1e-12;
// 分布の合計の許容差。float32 からの変換の丸めを許す値（Issue #245）
constexpr double kSumTolerance = 1e-6;

/* {
  "責務": "validate_spec: 系列化の設定が使える値かを確かめる",
  "処理": ["action_count と max_length が 1 以上かを調べる"],
  "引数": { "spec": "検査する設定" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "どちらかが 0 のとき" }
} */
void validate_spec(const SequenceSpec& spec) {
    if (spec.action_count == 0)
        throw std::invalid_argument("action_count must be positive");
    if (spec.max_length == 0)
        throw std::invalid_argument("max_length must be positive");
}

/* {
  "責務": "validate_probabilities: 次の手の分布が確率として妥当かを確かめる",
  "処理": [
    "長さが action_count と一致するかを調べる",
    "各値が有限かつ 0 以上かを調べる",
    "合計が 1 から kSumTolerance 以内かを調べる"
  ],
  "引数": {
    "probabilities": "検査する分布",
    "action_count": "期待する長さ"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "長さ・値・合計のいずれかが不正なとき" }
} */
void validate_probabilities(std::span<const double> probabilities, std::size_t action_count) {
    if (probabilities.size() != action_count)
        throw std::invalid_argument("probabilities size must equal action_count");
    double sum = 0.0;
    for (const double value : probabilities) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("probabilities must be finite and non-negative");
        sum += value;
    }
    if (std::fabs(sum - 1.0) > kSumTolerance)
        throw std::invalid_argument("probabilities must sum to 1");
}

} // namespace

/* {
  "責務": "encode_history: 手の並びを最新 max_length 手のトークン列へ変換する",
  "処理": [
    "設定と各手の id の範囲を検査する",
    "最新側の手だけを残し、id + 1 のトークンにする",
    "末尾側を埋め草で埋め、マスクを作る"
  ],
  "引数": { "spec": "設定", "actions": "古い手から並んだ手の id" },
  "戻り値": "EncodedSequence",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定または手の id が不正なとき" }
} */
EncodedSequence encode_history(const SequenceSpec& spec, std::span<const std::uint32_t> actions) {
    validate_spec(spec);
    for (const std::uint32_t action : actions) {
        if (action >= spec.action_count)
            throw std::invalid_argument("action id must be less than action_count");
    }

    const std::size_t kept = std::min(actions.size(), spec.max_length);
    // 最新側の kept 手だけを使う（古い手は捨てる）
    const auto first = actions.end() - static_cast<std::ptrdiff_t>(kept);

    EncodedSequence encoded;
    encoded.tokens.assign(spec.max_length, kPadToken);
    encoded.padding_mask.assign(spec.max_length, 0);
    encoded.real_length = kept;
    std::size_t index = 0;
    for (auto it = first; it != actions.end(); ++it, ++index) {
        encoded.tokens[index] = *it + 1;
        encoded.padding_mask[index] = 1;
    }
    return encoded;
}

/* {
  "責務": "causal_attention_mask: 自分以前かつ実トークンの位置だけを見る注意マスクを作る",
  "処理": ["行 i、列 j について j <= i かつ j < real_length なら 1 を入れる"],
  "引数": { "encoded": "系列化の結果" },
  "戻り値": "行優先の max_length 次の正方マスク",
  "副作用": "なし",
  "エラー": { "std::bad_alloc": "大きさの確保に失敗したとき" }
} */
std::vector<std::uint8_t> causal_attention_mask(const EncodedSequence& encoded) {
    const std::size_t length = encoded.tokens.size();
    std::vector<std::uint8_t> mask(length * length, 0);
    for (std::size_t row = 0; row < length; ++row) {
        for (std::size_t column = 0; column <= row && column < encoded.real_length; ++column)
            mask[row * length + column] = 1;
    }
    return mask;
}

/* {
  "責務": "next_move_nll: 正解の手の確率から負の対数尤度を求める",
  "処理": [
    "分布を検査する",
    "正解の確率を kMinProbability 以上に切り上げる",
    "負の自然対数を返す"
  ],
  "引数": { "probabilities": "次の手の分布", "target": "正解の手の id" },
  "戻り値": "負の対数尤度",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "分布が不正、または target が範囲外のとき" }
} */
double next_move_nll(std::span<const double> probabilities, const std::size_t target) {
    validate_probabilities(probabilities, probabilities.size());
    if (target >= probabilities.size())
        throw std::invalid_argument("target must be less than action_count");
    const double probability = std::max(probabilities[target], kMinProbability);
    return -std::log(probability);
}

/* {
  "責務": "mean_next_move_nll: 行ごとの負の対数尤度を平均する",
  "処理": [
    "設定と行列の大きさを検査する",
    "各行を next_move_nll で評価して合計する",
    "行数で割る"
  ],
  "引数": {
    "action_count": "手の種類数",
    "probabilities": "行優先の確率行列",
    "targets": "各行の正解の手の id"
  },
  "戻り値": "平均負の対数尤度",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定、大きさ、または各行の検査に失敗したとき" }
} */
double mean_next_move_nll(const std::size_t action_count, std::span<const double> probabilities,
                          std::span<const std::size_t> targets) {
    if (action_count == 0)
        throw std::invalid_argument("action_count must be positive");
    if (targets.empty())
        throw std::invalid_argument("targets must not be empty");
    if (probabilities.size() != targets.size() * action_count)
        throw std::invalid_argument("probabilities size must equal targets * action_count");

    double total = 0.0;
    for (std::size_t row = 0; row < targets.size(); ++row) {
        total += next_move_nll(probabilities.subspan(row * action_count, action_count), targets[row]);
    }
    return total / static_cast<double>(targets.size());
}

} // namespace kadoka::sequence
