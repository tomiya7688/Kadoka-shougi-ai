#include "kadoka/expert_iteration/replay.hpp"

#include "kadoka/expert_iteration/gate.hpp"

#include <cmath>
#include <utility>

namespace kadoka::expert_iteration {

namespace {

// {
//   "責務": "64 bit の状態から次の擬似乱数を取り出す（SplitMix64、処理系に依らず再現する）",
//   "引数": {"state": "状態（更新される）"},
//   "戻り値": "次の64 bit 値"
// }
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

} // namespace

/*
{
  "責務": "出所ごとに古い順に上限まで保持する replay buffer を、上限件数で作る",
  "処理": ["1: 上限を保存する"],
  "引数": {"capacity_per_source": "出所ごとの上限件数"},
  "戻り値": "なし"
}
*/
ReplayBuffer::ReplayBuffer(std::size_t capacity_per_source) : capacity_(capacity_per_source) {}

/*
{
  "責務": "学習サンプルを出所の末尾へ追加し、上限を超えた古いものを捨てる",
  "処理": ["1: 出所の deque の末尾へ入れる", "2: 上限を超えたら先頭から捨てる"],
  "引数": {"source": "出所の種類", "example": "学習サンプル"},
  "戻り値": "なし"
}
*/
void ReplayBuffer::add(const std::string& source, ExItSample example) {
    std::deque<ExItSample>& bucket = sources_[source];
    bucket.push_back(std::move(example));
    while (bucket.size() > capacity_)
        bucket.pop_front();
}

/*
{
  "責務": "全出所の保持件数の合計を返す",
  "戻り値": "件数"
}
*/
std::size_t ReplayBuffer::size() const {
    std::size_t total = 0;
    for (const auto& entry : sources_)
        total += entry.second.size();
    return total;
}

/*
{
  "責務": "指定の出所の保持件数を返す",
  "引数": {"source": "出所の種類"},
  "戻り値": "件数（無い出所は 0）"
}
*/
std::size_t ReplayBuffer::size_of(const std::string& source) const {
    const auto it = sources_.find(source);
    return it == sources_.end() ? 0 : it->second.size();
}

/*
{
  "責務": "出所の在庫に応じて均等に total 件を取り出す。同じ入力と seed なら同じ結果になる",
  "処理": ["1: 出所ごとの在庫で件数を決める", "2: 出所ごとに seed から順序を作り件数分を取る"],
  "引数": {"total": "取り出す件数", "seed": "順序を決める種"},
  "戻り値": "取り出したサンプル"
}
*/
std::vector<ExItSample> ReplayBuffer::sample_balanced(std::size_t total, std::uint64_t seed) const {
    std::vector<std::pair<std::string, std::size_t>> sizes;
    for (const auto& entry : sources_)
        sizes.emplace_back(entry.first, entry.second.size());
    const std::vector<std::size_t> quota = balanced_source_quota(sizes, total);

    std::vector<ExItSample> out;
    std::uint64_t state = seed;
    for (std::size_t s = 0; s < sizes.size(); ++s) {
        const std::deque<ExItSample>& bucket = sources_.at(sizes[s].first);
        std::vector<std::size_t> order(bucket.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        for (std::size_t i = order.size(); i > 1; --i) {
            const std::size_t j = static_cast<std::size_t>(next_random(state) % i);
            std::swap(order[i - 1], order[j]);
        }
        for (std::size_t k = 0; k < quota[s] && k < order.size(); ++k)
            out.push_back(bucket[order[k]]);
    }
    return out;
}

/*
{
  "責務": "AI Pool の対局から、自分の手ごとの学習サンプルを作る",
  "処理": ["1: 結果が範囲内か確かめる", "2: 各手について指した着手1つと結果を目標にしたサンプルを作る"],
  "引数": {"game": "対局記録"},
  "戻り値": "サンプルの列。範囲外の結果なら空"
}
*/
std::vector<ExItSample> ingest_pool_game(const PoolGame& game) {
    std::vector<ExItSample> samples;
    if (!std::isfinite(game.result_for_own) || game.result_for_own < -1.0 || game.result_for_own > 1.0) {
        return samples;
    }
    for (const PoolGameStep& step : game.steps) {
        ExItSample s;
        s.position_key = step.position_key;
        s.league_id = game.league_id;
        s.participant_id = game.participant_id;
        s.features = step.features;
        const double value = kOutcomeMixWeight * game.result_for_own + (1.0 - kOutcomeMixWeight) * step.material_value;
        s.candidates = {CandidateTarget{step.played_index, "", 1.0, value}};
        s.value_target = value;
        s.game_result = game.result_for_own;
        s.provenance.teacher_id = "game_outcome";
        s.provenance.teacher_version = "pool:" + game.opponent_id;
        s.provenance.config_hash = "none";
        s.provenance.depth = 1;
        s.provenance.nodes = 0;
        s.provenance.time_ms = 0;
        s.provenance.confidence = 1.0;
        s.provenance.disagreement = 0.0;
        s.provenance.forced = false;
        samples.push_back(std::move(s));
    }
    return samples;
}

} // namespace kadoka::expert_iteration
