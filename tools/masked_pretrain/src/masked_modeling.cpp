#include "kadoka/pretrain/masked_modeling.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <string>

namespace kadoka::pretrain {
namespace {

// 2の53乗で割り、mt19937_64 の上位53bitを [0, 1) の double へ写す係数。
constexpr double kUnitScale = 1.0 / 9007199254740992.0;

/* {
  "責務": {"require_probability": "確率の値が有限かつ0以上1以下であることを検証する"},
  "処理": ["1: 有限性と閉区間の範囲を検証する"],
  "引数": {"value": "検査する値", "name": "エラーに含める項目名"},
  "戻り値": [],
  "エラー": {"invalid_argument": "値が有限でない、または0未満か1を超える場合"}
} */
void require_probability(const double value, const std::string& name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(name + " must be finite and within [0, 1]");
}

/* {
  "責務": {"validate_policy": "系列長と方針の組が、マスク位置の抽選に使えるかを検証する"},
  "処理": [
    "1: 系列が空でないことを確かめる",
    "2: mask_probability が有限かつ0から1の範囲にあることを確かめる",
    "3: min_masked_count が系列長以下であることを確かめる"
  ],
  "引数": {"length": "系列の長さ", "policy": "検証するマスク方針"},
  "戻り値": [],
  "エラー": {"invalid_argument": "系列が空、確率が範囲外、または最低数が系列長を超える場合"}
} */
void validate_policy(const std::size_t length, const MaskingPolicy& policy) {
    if (length == 0)
        throw std::invalid_argument("masking requires a non-empty sequence");
    require_probability(policy.mask_probability, "mask_probability");
    if (policy.min_masked_count > length)
        throw std::invalid_argument("min_masked_count must not exceed the sequence length");
}

/* {
  "責務": {"unit_interval": "乱数生成器の出力を [0, 1) の一様な実数へ写す"},
  "処理": ["1: 出力の上位53bitを取り出す", "2: 2の53乗で割って返す"],
  "引数": {"generator": "seed で初期化済みの乱数生成器。呼ぶたびに状態が進む"},
  "戻り値": {"value": "0以上1未満の実数。処理系によらず同じ値になる"},
  "副作用": {"generator": "内部状態を1つ進める"}
} */
double unit_interval(std::mt19937_64& generator) {
    return static_cast<double>(generator() >> 11) * kUnitScale;
}

/* {
  "責務": {"uniform_index": "乱数出力を剰余の偏りなく [0, bound) の整数へ写す"},
  "処理": [
    "1: 2の64乗を bound で割り切れない余りの領域を棄却する",
    "2: 棄却されなかった出力の bound による剰余を返す"
  ],
  "引数": {
    "generator": "seed で初期化済みの乱数生成器",
    "bound": "正の排他的上限"
  },
  "戻り値": {"index": "0以上 bound 未満の一様な整数"},
  "副作用": {"generator": "棄却の回数だけ内部状態を進める"},
  "補足": ["bound が0の呼び出しは呼び出し側の責任とし、この関数では検査しない"]
} */
std::size_t uniform_index(std::mt19937_64& generator, const std::size_t bound) {
    const auto n = static_cast<std::uint64_t>(bound);
    // 2の64乗を n で割った余り。この値未満の出力は偏りの原因になるため捨てる。
    const std::uint64_t threshold = (std::uint64_t{0} - n) % n;
    std::uint64_t value = 0;
    do {
        value = generator();
    } while (value < threshold);
    return static_cast<std::size_t>(value % n);
}

/* {
  "責務": {"sample_from_candidates": "候補の位置の中から、seed と方針で隠す位置を選ぶ"},
  "処理": [
    "1: mt19937_64 を seed で初期化し、各候補を確率 mask_probability で独立に選ぶ",
    "2: 選んだ数が min_masked_count に届かなければ、未選択の候補から一様抽選で補う",
    "3: 位置を昇順に整列して返す"
  ],
  "引数": {
    "candidates": "隠す対象にできる位置の昇順一覧。重複がないこと",
    "seed": "再現用の乱数初期値",
    "policy": "マスクの確率・最低数"
  },
  "戻り値": {"positions": "選ばれた位置の昇順一覧"},
  "エラー": {"invalid_argument": "min_masked_count が候補の数を超える場合"},
  "副作用": {"なし": "乱数状態は関数内の生成器にだけ存在する"},
  "補足": ["候補ごとに必ず1回乱数を使うため、結果は候補の途中の分岐に影響されない"]
} */
std::vector<std::size_t> sample_from_candidates(const std::vector<std::size_t>& candidates, const std::uint64_t seed,
                                                const MaskingPolicy& policy) {
    if (policy.min_masked_count > candidates.size())
        throw std::invalid_argument("min_masked_count must not exceed the number of candidate positions");
    std::mt19937_64 generator(seed);
    std::vector<std::size_t> positions;
    std::vector<std::size_t> unselected;
    for (const std::size_t candidate : candidates) {
        if (unit_interval(generator) < policy.mask_probability)
            positions.push_back(candidate);
        else
            unselected.push_back(candidate);
    }
    // 最低数に届かない分を、未選択の候補から取り除きながら補う。
    // min_masked_count <= 候補の数 のため、未選択の候補は不足の間は必ず残っている。
    while (positions.size() < policy.min_masked_count) {
        const std::size_t pick = uniform_index(generator, unselected.size());
        positions.push_back(unselected[pick]);
        unselected[pick] = unselected.back();
        unselected.pop_back();
    }
    std::sort(positions.begin(), positions.end());
    return positions;
}

} // namespace

/* {
  "責務": {"select_mask_positions": "seedで決まる再現可能な乱数により、隠す位置を系列から選ぶ"},
  "処理": [
    "1: 系列長と方針の値を検証する",
    "2: mt19937_64 を seed で初期化し、各位置を確率 mask_probability で独立に選ぶ",
    "3: 選んだ数が min_masked_count に届かなければ、未選択の位置から一様抽選で補う",
    "4: 位置を昇順に整列して返す"
  ],
  "引数": {
    "length": "系列の長さ。1以上であること",
    "seed": "再現用の乱数初期値",
    "policy": "マスクの確率・最低数"
  },
  "戻り値": {"positions": "隠す位置の昇順一覧。重複はなく、すべて length 未満"},
  "エラー": {"invalid_argument": "length が0、確率が範囲外、または min_masked_count が length を超える場合"},
  "副作用": {"なし": "乱数状態は関数内の生成器にだけ存在する"}
} */
std::vector<std::size_t> select_mask_positions(const std::size_t length, const std::uint64_t seed,
                                               const MaskingPolicy& policy) {
    validate_policy(length, policy);
    std::vector<std::size_t> candidates(length);
    for (std::size_t position = 0; position < length; ++position)
        candidates[position] = position;
    return sample_from_candidates(candidates, seed, policy);
}

/* {
  "責務": {"make_masked_sequence": "系列の一部を隠し、隠した位置と正解を記録したMaskedSequenceを作る"},
  "処理": [
    "1: 入力系列の検証と、mask_token と衝突する要素がないことの確認をする",
    "2: select_mask_positions で隠す位置を決める",
    "3: 隠した位置の正解を targets へ写し、入力系列の該当位置を mask_token に置き換える"
  ],
  "引数": {
    "tokens": "正解となる元の系列。空であってはならない",
    "seed": "隠す位置を決める乱数初期値",
    "policy": "マスクの確率・最低数・マスク記号"
  },
  "戻り値": {"sequence": "マスク済み入力、隠した位置、正解の組"},
  "エラー": {
    "invalid_argument": "系列が空、mask_token と同じ要素がある、または方針の値が不正な場合"
  },
  "副作用": {"なし": "入力系列を変更せず、結果を新しい値として返す"},
  "補足": ["検証を乱数の消費より前に行うため、不正入力では乱数を消費しない"]
} */
MaskedSequence make_masked_sequence(const std::span<const Token> tokens, const std::uint64_t seed,
                                    const MaskingPolicy& policy) {
    validate_policy(tokens.size(), policy);
    for (const Token token : tokens) {
        if (token == policy.mask_token)
            throw std::invalid_argument("input sequence must not contain the mask token");
    }
    MaskedSequence result;
    result.masked_positions = select_mask_positions(tokens.size(), seed, policy);
    result.tokens.assign(tokens.begin(), tokens.end());
    result.targets.reserve(result.masked_positions.size());
    for (const std::size_t position : result.masked_positions) {
        result.targets.push_back(tokens[position]);
        result.tokens[position] = policy.mask_token;
    }
    return result;
}

/* {
  "責務": {"make_observed_masked_sequence": "観測できない位置を入力にも正解にも残さず、観測できる位置だけから隠す位置を選ぶ"},
  "処理": [
    "1: 系列と方針を検証し、観測できる位置を集める。観測できる位置の値が mask_token と衝突しないことを確かめる",
    "2: 観測できる位置の数が min_masked_count 以上であることを確かめる",
    "3: sample_from_candidates で、観測できる位置の中から隠す位置を選ぶ",
    "4: 入力は全位置を mask_token にしたうえで、観測できる位置の値だけを写す。隠した位置の正解を targets へ写し、入力の該当位置を mask_token のままにする"
  ],
  "引数": {
    "tokens": "元の系列。観測できない位置の値は読まれず、結果にも残らない",
    "observable": "tokens と同じ長さ。true の位置だけ観測でき、隠す対象と正解になりうる",
    "seed": "隠す位置を決める乱数初期値",
    "policy": "マスクの確率・最低数・マスク記号"
  },
  "戻り値": {"sequence": "マスク済み入力、隠した位置（観測できる位置だけ）、正解の組"},
  "エラー": {
    "invalid_argument": "系列が空、observable の長さが一致しない、観測できる位置の値が mask_token と同じ、観測できる位置が最低数に届かない、または方針の値が不正な場合"
  },
  "副作用": {"なし": "入力を変更せず、結果を新しい値として返す"},
  "補足": ["不正入力では乱数を消費しない。検証は抽選より前に行う"]
} */
MaskedSequence make_observed_masked_sequence(const std::span<const Token> tokens, const std::vector<bool>& observable,
                                             const std::uint64_t seed, const MaskingPolicy& policy) {
    validate_policy(tokens.size(), policy);
    if (observable.size() != tokens.size())
        throw std::invalid_argument("observable must have the same length as tokens");
    std::vector<std::size_t> candidates;
    for (std::size_t position = 0; position < tokens.size(); ++position) {
        if (!observable[position])
            continue;
        if (tokens[position] == policy.mask_token)
            throw std::invalid_argument("observable input must not contain the mask token");
        candidates.push_back(position);
    }
    if (candidates.size() < policy.min_masked_count)
        throw std::invalid_argument("observable positions are fewer than min_masked_count");

    MaskedSequence result;
    result.masked_positions = sample_from_candidates(candidates, seed, policy);
    // 観測できない位置は、隠した位置でなくても入力に値を残さない。
    result.tokens.assign(tokens.size(), policy.mask_token);
    for (std::size_t position = 0; position < tokens.size(); ++position) {
        if (observable[position])
            result.tokens[position] = tokens[position];
    }
    result.targets.reserve(result.masked_positions.size());
    for (const std::size_t position : result.masked_positions) {
        result.targets.push_back(tokens[position]);
        result.tokens[position] = policy.mask_token;
    }
    return result;
}

/* {
  "責務": {"masked_match_loss": "隠した位置の予測が正解と一致しない割合を損失として返す"},
  "処理": [
    "1: 予測の件数が入力系列と一致し、隠した位置が1つ以上あることを検証する",
    "2: 隠した位置だけを取り出し、正解と比べて不一致を数える",
    "3: 不一致件数を隠した件数で割った値を返す"
  ],
  "引数": {
    "masked": "make_masked_sequence が作った系列",
    "predictions": "入力系列と同じ長さの予測トークン。隠していない位置の値は無視する"
  },
  "戻り値": {"result": "損失と件数の組"},
  "エラー": {
    "invalid_argument": "予測の件数が一致しない、隠した位置が無い、位置と正解の件数が食い違う、または位置が系列外の場合"
  },
  "副作用": {"なし": "入力を変更しない"},
  "補足": ["0-1損失の不一致率であり、確率出力を使う損失は学習基盤の実装後に追加する（未実装、依存: 学習基盤）"]
} */
MaskedLoss masked_match_loss(const MaskedSequence& masked, const std::span<const Token> predictions) {
    if (predictions.size() != masked.tokens.size())
        throw std::invalid_argument("predictions must have the same length as the masked sequence");
    if (masked.masked_positions.size() != masked.targets.size())
        throw std::invalid_argument("masked positions and targets must have the same count");
    if (masked.masked_positions.empty())
        throw std::invalid_argument("loss requires at least one masked position");

    MaskedLoss result;
    result.masked_count = masked.masked_positions.size();
    for (std::size_t index = 0; index < masked.masked_positions.size(); ++index) {
        const std::size_t position = masked.masked_positions[index];
        if (position >= predictions.size())
            throw std::invalid_argument("masked position is outside the sequence");
        // 隠していない位置の予測は評価に使わない。
        if (predictions[position] != masked.targets[index])
            ++result.mismatch_count;
    }
    result.loss = static_cast<double>(result.mismatch_count) / static_cast<double>(result.masked_count);
    return result;
}

} // namespace kadoka::pretrain
