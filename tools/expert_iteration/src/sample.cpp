#include "kadoka/expert_iteration/sample.hpp"

#include <cmath>
#include <unordered_set>

namespace kadoka::expert_iteration {

namespace {

// {
//   "責務": "値が有限で、閉区間 [low, high] に入っているかを判定する",
//   "引数": {"value": "判定する値", "low": "下限", "high": "上限"},
//   "戻り値": "範囲内なら真"
// }
bool in_range(double value, double low, double high) {
    return std::isfinite(value) && value >= low && value <= high;
}

// {
//   "責務": "検証結果を失敗の理由付きで作る",
//   "引数": {"reason": "理由コード"},
//   "戻り値": "ok が偽の検証結果"
// }
ValidationResult reject(const char* reason) {
    return ValidationResult{false, reason};
}

} // namespace

/*
{
  "責務": "サンプルが学習に使える形か（有限値、範囲、方策空間内の番号、出所）を検証する",
  "処理": ["1: 識別子の空を見る", "2: 特徴量の次元を見る", "3: 候補の番号と重複を見る", "4: 訪問数の総和と値の範囲を見る"],
  "引数": {"sample": "検証するサンプル", "policy_size": "方策空間の大きさ", "feature_dim": "特徴量の次元"},
  "戻り値": "検証結果"
}
*/
ValidationResult validate_sample(const ExItSample& sample, std::size_t policy_size, std::size_t feature_dim) {
    if (sample.position_key.empty())
        return reject("empty_position_key");
    if (sample.league_id.empty())
        return reject("empty_league_id");
    if (sample.participant_id.empty())
        return reject("empty_participant_id");
    if (sample.provenance.teacher_id.empty())
        return reject("empty_teacher_id");
    if (sample.features.size() != feature_dim)
        return reject("feature_dim_mismatch");
    for (const float f : sample.features) {
        if (!std::isfinite(f))
            return reject("non_finite_feature");
    }
    if (sample.candidates.empty())
        return reject("empty_candidates");

    std::unordered_set<std::uint32_t> seen;
    double total_visits = 0.0;
    for (const CandidateTarget& c : sample.candidates) {
        if (c.action_index >= policy_size)
            return reject("action_index_out_of_range");
        if (!seen.insert(c.action_index).second)
            return reject("duplicate_action_index");
        if (!std::isfinite(c.visits) || c.visits < 0.0)
            return reject("invalid_visits");
        if (!in_range(c.q, -1.0, 1.0))
            return reject("q_out_of_range");
        total_visits += c.visits;
    }
    if (!(total_visits > 0.0))
        return reject("zero_total_visits");
    if (!in_range(sample.value_target, -1.0, 1.0))
        return reject("value_out_of_range");
    if (sample.game_result && !in_range(*sample.game_result, -1.0, 1.0))
        return reject("game_result_out_of_range");
    if (!in_range(sample.provenance.confidence, 0.0, 1.0))
        return reject("confidence_out_of_range");
    if (!in_range(sample.provenance.disagreement, 0.0, 1.0))
        return reject("disagreement_out_of_range");
    return ValidationResult{true, ""};
}

/*
{
  "責務": "候補の訪問数から、方策空間上の正規化済み soft policy（総和1）を作る",
  "処理": ["1: 方策空間の大きさの 0 配列を作る", "2: 各候補の訪問数を総和で割って番号へ入れる"],
  "引数": {"sample": "検証済みのサンプル", "policy_size": "方策空間の大きさ"},
  "戻り値": "方策空間の長さの soft policy"
}
*/
std::vector<float> dense_soft_policy(const ExItSample& sample, std::size_t policy_size) {
    std::vector<float> target(policy_size, 0.0f);
    double total = 0.0;
    for (const CandidateTarget& c : sample.candidates)
        total += c.visits;
    if (!(total > 0.0))
        return target;
    for (const CandidateTarget& c : sample.candidates) {
        target[c.action_index] = static_cast<float>(c.visits / total);
    }
    return target;
}

/*
{
  "責務": "名簿外の個体や別リーグ由来のサンプルを拒否し、自己リーグ由来だけを通す",
  "処理": ["1: league_id を名簿と比べる", "2: participant_id が名簿に含まれるかを見る"],
  "引数": {"sample": "判定するサンプル", "roster": "自己リーグの名簿"},
  "戻り値": "受理なら ok、拒否なら理由コード"
}
*/
ValidationResult accept_for_own_league(const ExItSample& sample, const LeagueRoster& roster) {
    if (sample.league_id != roster.league_id)
        return reject("foreign_league");
    if (roster.participants.find(sample.participant_id) == roster.participants.end()) {
        return reject("foreign_participant");
    }
    return ValidationResult{true, ""};
}

} // namespace kadoka::expert_iteration
