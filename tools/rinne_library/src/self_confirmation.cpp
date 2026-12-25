#include "kadoka/rinne_library/self_confirmation.hpp"

#include <cstdint>
#include <stdexcept>
#include <utility>

namespace kadoka::rinne_library {
namespace {

/* {"責務": "require: 条件が偽なら不正な入力として例外にする", "引数": {"condition": "満たすべき条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽ならinvalid_argument"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {"責務": "is_safe_name: 識別子が空でなく、制御文字・空白・カンマを含まないかを調べる（保存時の区切りを壊さないため）", "引数": {"name": "調べる識別子"}, "戻り値": {"ok": "使えるなら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_safe_name(const std::string& name) {
    if (name.empty())
        return false;
    for (const unsigned char c : name) {
        if (c < 0x20 || c == 0x7f || c == ' ' || c == ',')
            return false;
    }
    return true;
}

} // namespace

/* {"責務": "origin_name: 由来の英字名を返す", "引数": {"origin": "由来"}, "戻り値": {"name": "由来の英字名"}, "副作用": "なし", "エラー": "なし"} */
std::string origin_name(const EvidenceOrigin origin) {
    switch (origin) {
    case EvidenceOrigin::kSelfSearch:
        return "self_search";
    case EvidenceOrigin::kLeague:
        return "league";
    case EvidenceOrigin::kExternal:
        return "external";
    }
    return "unknown";
}

/* {"責務": "validate_training_sample: 学習候補の要素が判定に使える形かを確かめる", "処理": ["1: position_key が空でなく制御文字・空白・カンマを含まないかを確かめる", "2: evaluator が空でなく制御文字・空白・カンマを含まないかを確かめる"], "引数": {"sample": "検査する学習候補"}, "戻り値": {}, "副作用": "なし", "エラー": "不正なら invalid_argument"} */
void validate_training_sample(const TrainingSample& sample) {
    require(is_safe_name(sample.position_key), "局面キーが空か、区切り文字や空白を含む");
    require(is_safe_name(sample.evaluator), "評価器の識別子が空か、区切り文字や空白を含む");
}

/* {"責務": "held_out_bucket: 局面キーから決定的に 0 以上 99 以下の区分を求める（同じ局面は常に同じ区分）", "処理": ["1: FNV-1a 64bit の hash を局面キーから求める", "2: 100 で割った余りを返す"], "引数": {"position_key": "局面キー"}, "戻り値": {"bucket": "0以上99以下の区分"}, "副作用": "なし", "エラー": "なし"} */
unsigned held_out_bucket(const std::string& position_key) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char c : position_key) {
        hash ^= static_cast<std::uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    return static_cast<unsigned>(hash % 100ULL);
}

/* {"責務": "decide_training_sample: 学習候補1件について、学習・held-out・除外を決める", "処理": ["1: validate_training_sample で要素を検査する", "2: 自己探索資料で評価器が trainer_evaluator と同じかつ未証明なら除外する（reason=self_confirmation）", "3: held-out の区分（held_out_bucket < held_out_percent）に入るものは学習から外し検証に回す（reason=held_out）", "4: proven なら terminal truth を優先して学習に使う（reason=proven）", "5: 自己探索資料で別の評価器により生成されたものは学習に使う（reason=other_evaluator）", "6: 外部・リーグ由来は学習に使う（reason=external_or_league）"], "引数": {"sample": "学習候補", "trainer_evaluator": "学習する評価器の識別子", "held_out_percent": "検証に回す割合（0以上100以下）"}, "戻り値": {"decision": "判定結果"}, "副作用": "なし", "エラー": "要素が不正、または held_out_percent が100を超える時 invalid_argument"} */
SampleDecision decide_training_sample(const TrainingSample& sample, const std::string& trainer_evaluator,
                                      const unsigned held_out_percent) {
    validate_training_sample(sample);
    require(is_safe_name(trainer_evaluator), "学習する評価器の識別子が空か、区切り文字や空白を含む");
    require(held_out_percent <= 100, "held_out_percent は 0 以上 100 以下であること");

    SampleDecision decision;
    if (sample.origin == EvidenceOrigin::kSelfSearch && sample.evaluator == trainer_evaluator && !sample.proven) {
        decision.reason = "self_confirmation";
        return decision;
    }
    if (held_out_bucket(sample.position_key) < held_out_percent) {
        decision.validation = true;
        decision.reason = "held_out";
        return decision;
    }
    decision.train = true;
    if (sample.proven)
        decision.reason = "proven";
    else if (sample.origin == EvidenceOrigin::kSelfSearch)
        decision.reason = "other_evaluator";
    else
        decision.reason = "external_or_league";
    return decision;
}

/* {"責務": "plan_training_samples: 学習候補全体を自己確認防止の規則で分割し、由来ごとの件数を数える", "処理": ["1: 候補ごとに decide_training_sample を呼ぶ", "2: train・validation・除外の添字を振り分ける", "3: 学習に使う候補を由来ごとに数える"], "引数": {"samples": "学習候補の一覧", "trainer_evaluator": "学習する評価器の識別子", "held_out_percent": "検証に回す割合"}, "戻り値": {"plan": "分割結果"}, "副作用": "なし", "エラー": "いずれかの候補が不正なら invalid_argument"} */
SafeguardPlan plan_training_samples(const std::vector<TrainingSample>& samples, const std::string& trainer_evaluator,
                                    const unsigned held_out_percent) {
    SafeguardPlan plan;
    for (std::size_t index = 0; index < samples.size(); ++index) {
        const SampleDecision decision = decide_training_sample(samples[index], trainer_evaluator, held_out_percent);
        if (decision.train) {
            plan.train_indices.push_back(index);
            if (samples[index].origin == EvidenceOrigin::kSelfSearch)
                ++plan.self_search_train_count;
            else
                ++plan.external_train_count;
        } else if (decision.validation) {
            plan.validation_indices.push_back(index);
        } else {
            plan.excluded_indices.push_back(index);
        }
    }
    return plan;
}

} // namespace kadoka::rinne_library
