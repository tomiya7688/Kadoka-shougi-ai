#include "kadoka/trap_mouse/trap_league.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::trap_mouse {
namespace {

// AI Pool 上での公式トラップネズミの family と model_id（#307）。
constexpr std::string_view kFamily = "trap_mouse";
constexpr std::string_view kModelId = "kadoka_trap_mouse";

// {
//   責務: [format_number: 設定値を hash 用に桁落ちなしの文字列へ変換する],
//   処理: [1: 有効数字17桁で書き出す],
//   引数: [value: 変換する値],
//   戻り値: [十進表記の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_number(const double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

} // namespace

// {
//   責務: [collect_trap_match_record: リーグ対局1局の罠の手の結果から、罠の集計の1件（TrapMatchRecord）を作る],
//   処理: [1: 実現評価の有限性を検証する] [2: 罠を採用していなければ採用なしの記録を返す] [3: 罠を採用した時は、候補の基礎評価の最大（同点は先）を baseline とし、実現評価から baseline の基礎評価を引いた利得を求める] [4: 利得が負なら罠の失敗とする],
//   引数: [candidates: 対局局面の罠の候補（手番側の視点へ揃え、窓と上限で絞った後の並び）] [decision: 罠の選択の結果（decision.index は candidates の添字）] [realized_value: 指した手を指した後の手番側から見た実現評価],
//   戻り値: [record: 罠の集計の1件（採用なしなら採用なし・失敗なし・利得0）],
//   副作用: [なし],
//   エラー: [実現評価が非有限、罠を採用した時に候補が空や添字が範囲外なら invalid_argument]
// }
TrapMatchRecord collect_trap_match_record(const std::span<const TrapCandidateInput> candidates,
                                          const TrapDecision& decision, const double realized_value) {
    if (!std::isfinite(realized_value))
        throw std::invalid_argument("realized value must be finite");
    TrapMatchRecord record;
    if (!decision.is_trap)
        return record;
    if (candidates.empty())
        throw std::invalid_argument("trap candidates must not be empty");
    if (!decision.index || *decision.index >= candidates.size())
        throw std::invalid_argument("trap index is out of range");

    // 同局面の baseline は基礎評価が最大の候補（同点は先に出た候補）とする。
    std::size_t baseline = 0;
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        if (candidates[i].robust_value > candidates[baseline].robust_value)
            baseline = i;
    }
    if (!std::isfinite(candidates[baseline].robust_value))
        throw std::invalid_argument("robust value must be finite");

    record.trap_used = true;
    record.realized_gain = realized_value - candidates[baseline].robust_value;
    record.trap_failed = record.realized_gain < 0.0;
    return record;
}

// {
//   責務: [ingest_kifu_observations: 棋譜から読んだ相手の応手の観測を OpponentModel へ投入する],
//   処理: [1: 複製した予測器へ全件を observe する] [2: 全件が通ったら元の予測器へ反映する（途中で拒否されたら元は変えない）],
//   引数: [model: 投入先の相手応手分布の予測器（成功時に更新される）] [observations: 棋譜から読んだ観測の列],
//   戻り値: [count: 投入した観測の件数],
//   副作用: [成功時に model へ観測が加わる],
//   エラー: [局面キー・応手 ID が不正なら invalid_argument（model は変わらない）]
// }
std::size_t ingest_kifu_observations(OpponentModel& model, const std::span<const KifuReplyObservation> observations) {
    OpponentModel next = model;
    for (const auto& observation : observations)
        next.observe(observation.position_key, observation.reply_id, 1);
    model = std::move(next);
    return observations.size();
}

// {
//   責務: [aggregate_trap_league_stats: リーグ対局の罠の結果を重み更新の入力 TrapLeagueStats へ集計する],
//   処理: [1: 各対局の利得の有限性と失敗フラグの整合を検証する] [2: 罠を採用した対局だけを数える] [3: 対局数・平均利得・失敗率を求める],
//   引数: [records: リーグ対局1局ごとの罠の結果],
//   戻り値: [罠を採用した対局の成績。採用が0件なら 0 の成績],
//   副作用: [なし],
//   エラー: [利得が非有限、または罠を採用していない対局で失敗が真ならinvalid_argument]
// }
TrapLeagueStats aggregate_trap_league_stats(const std::span<const TrapMatchRecord> records) {
    TrapLeagueStats stats;
    double gain_sum = 0.0;
    std::size_t failed = 0;
    for (const TrapMatchRecord& record : records) {
        if (!std::isfinite(record.realized_gain))
            throw std::invalid_argument("realized gain must be finite");
        if (record.trap_failed && !record.trap_used)
            throw std::invalid_argument("a failed trap requires the trap to be used");
        // 罠を採用しなかった対局は、罠の成績に入れない。
        if (!record.trap_used)
            continue;
        ++stats.sample_count;
        gain_sum += record.realized_gain;
        if (record.trap_failed)
            ++failed;
    }
    if (stats.sample_count == 0)
        return stats;
    stats.mean_exploit_gain = gain_sum / static_cast<double>(stats.sample_count);
    stats.trap_failure_rate = static_cast<double>(failed) / static_cast<double>(stats.sample_count);
    return stats;
}

// {
//   責務: [trap_config_hash: 罠と相手予測の設定から再現可能な sha256 形式の hash を作る],
//   処理: [1: 設定の各値を固定の文字列へ変換する] [2: 正規化した設定 map の hash を計算する],
//   引数: [manifest: hash 対象の公式トラップネズミ設定],
//   戻り値: [sha256: 接頭辞つきの hash],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string trap_config_hash(const TrapMouseManifest& manifest) {
    const std::map<std::string, std::string> config = {
        {"weights.downside_weight", format_number(manifest.weights.downside_weight)},
        {"weights.confidence_high", format_number(manifest.weights.confidence_high)},
        {"weights.confidence_low", format_number(manifest.weights.confidence_low)},
        {"weights.exploit_weight", format_number(manifest.weights.exploit_weight)},
        {"weights.max_robust_drop", format_number(manifest.weights.max_robust_drop)},
        {"generation.max_candidates", std::to_string(manifest.generation.max_candidates)},
        {"generation.robust_window", format_number(manifest.generation.robust_window)},
        {"tuning.learning_rate", format_number(manifest.tuning.learning_rate)},
        {"tuning.min_samples", std::to_string(manifest.tuning.min_samples)},
        {"tuning.target_exploit_gain", format_number(manifest.tuning.target_exploit_gain)},
        {"tuning.target_failure_rate", format_number(manifest.tuning.target_failure_rate)},
        {"tuning.exploit_weight_min", format_number(manifest.tuning.exploit_weight_min)},
        {"tuning.exploit_weight_max", format_number(manifest.tuning.exploit_weight_max)},
        {"tuning.downside_weight_min", format_number(manifest.tuning.downside_weight_min)},
        {"tuning.downside_weight_max", format_number(manifest.tuning.downside_weight_max)},
        {"tuning.max_robust_drop_min", format_number(manifest.tuning.max_robust_drop_min)},
        {"tuning.max_robust_drop_max", format_number(manifest.tuning.max_robust_drop_max)},
        {"tuning.confidence_min", format_number(manifest.tuning.confidence_min)},
        {"tuning.confidence_max", format_number(manifest.tuning.confidence_max)},
        {"opponent.prior_strength", format_number(manifest.opponent.prior_strength)},
        {"opponent.confidence_scale", format_number(manifest.opponent.confidence_scale)},
    };
    return best::compute_config_hash(config);
}

// {
//   責務: [make_trap_mouse_participant: 公式トラップネズミの設定を AI Pool の競技個体へ変換する],
//   処理: [1: 設定から search_config_hash を作る] [2: family・層・種別を固定の値で入れる] [3: 個体 ID を再現可能に計算して入れる],
//   引数: [manifest: 公式トラップネズミの設定],
//   戻り値: [登録可能な競技個体],
//   副作用: [なし],
//   エラー: [model_version や hash が不正ならinvalid_argument]
// }
best::Participant make_trap_mouse_participant(const TrapMouseManifest& manifest) {
    best::Participant participant;
    // 実験段階の個体として扱う。リーグで確認した後に種別を見直す（#307）。
    participant.kind = best::ParticipantKind::experimental;
    // 基礎エンジンの読みを使うので integrated 層とする（#307）。
    participant.layer = best::LayerType::integrated;
    participant.family = std::string(kFamily);
    participant.model_id = std::string(kModelId);
    participant.model_version = manifest.model_version;
    participant.search_config_hash = trap_config_hash(manifest);
    participant.orchestrator_config_hash = manifest.orchestrator_config_hash;
    participant.time_control_config_hash = manifest.time_control_config_hash;
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [register_trap_mouse: 公式トラップネズミを AI Pool（ParticipantRegistry）へ登録し、個体 ID を返す],
//   処理: [1: 競技個体を作る] [2: Registry へ登録する（不正・重複は Registry が拒否する）] [3: 個体 ID を返す],
//   引数: [registry: 登録先の AI Pool] [manifest: 公式トラップネズミの設定],
//   戻り値: [登録された個体 ID],
//   副作用: [registry へ個体を1件追加する],
//   エラー: [不正な設定や重複の登録は invalid_argument]
// }
best::ParticipantId register_trap_mouse(best::ParticipantRegistry& registry, const TrapMouseManifest& manifest) {
    best::Participant participant = make_trap_mouse_participant(manifest);
    const best::ParticipantId id = participant.id;
    registry.register_participant(std::move(participant));
    return id;
}

// {
//   責務: [is_holdout_sample: 標本の番号から held-out に回すかを決める（番号の決定的な分割）],
//   処理: [1: holdout_every が0なら拒否する] [2: 番号を holdout_every で割った余りが0なら held-out とする],
//   引数: [sample_index: 標本の番号] [holdout_every: 何件に1件を held-out にするか（1以上）],
//   戻り値: [held: held-out に回すならtrue],
//   副作用: [なし],
//   エラー: [holdout_every が0ならinvalid_argument]
// }
bool is_holdout_sample(const std::size_t sample_index, const std::size_t holdout_every) {
    if (holdout_every == 0)
        throw std::invalid_argument("holdout_every must be 1 or more");
    return sample_index % holdout_every == 0;
}

// {
//   責務: [evaluate_holdout_prediction: 学習済みの予測器を held-out の実際の応手で評価し、予測精度の指標を返す],
//   処理: [1: 各標本の合法応手と実際の応手を検証する] [2: 予測確率を求め、実際の応手の確率（下限で切る）の負の対数を集計する] [3: 最大確率の応手の一致と信頼度を集計する] [4: 件数で平均する],
//   引数: [model: 評価する予測器（変更しない）] [heldout: held-out の標本の列],
//   戻り値: [score: 予測精度の指標（件数0なら全て0）],
//   副作用: [なし],
//   エラー: [合法応手が空、または実際の応手が合法応手に無い標本があればinvalid_argument]
// }
HoldoutScore evaluate_holdout_prediction(const OpponentModel& model, const std::span<const HeldoutReply> heldout) {
    HoldoutScore score;
    if (heldout.empty())
        return score;
    double log_loss_sum = 0.0;
    double confidence_sum = 0.0;
    std::size_t hits = 0;
    for (const auto& sample : heldout) {
        if (sample.legal_replies.empty())
            throw std::invalid_argument("held-out sample must have legal replies");
        const auto found = std::find(sample.legal_replies.begin(), sample.legal_replies.end(), sample.actual_reply);
        if (found == sample.legal_replies.end())
            throw std::invalid_argument("actual reply must be one of the legal replies");
        const OpponentPrediction prediction = model.predict(sample.position_key, sample.legal_replies);

        const std::size_t actual = static_cast<std::size_t>(found - sample.legal_replies.begin());
        const double actual_probability = std::max(prediction.probabilities[actual], kHoldoutProbabilityFloor);
        log_loss_sum += -std::log(actual_probability);

        // 最大確率の応手（同点は先）と実際の応手が一致したかを数える。
        std::size_t best = 0;
        for (std::size_t i = 1; i < prediction.probabilities.size(); ++i) {
            if (prediction.probabilities[i] > prediction.probabilities[best])
                best = i;
        }
        if (best == actual)
            ++hits;
        confidence_sum += prediction.confidence;
    }
    const auto count = static_cast<double>(heldout.size());
    score.count = heldout.size();
    score.mean_log_loss = log_loss_sum / count;
    score.top1_accuracy = static_cast<double>(hits) / count;
    score.mean_confidence = confidence_sum / count;
    return score;
}

// {
//   責務: [select_prior_strength: 候補の事前強さのうち held-out の平均負対数尤度が最小のものを選ぶ（リーグ対局の観測で調整する入口）],
//   処理: [1: 候補と held-out を検証する] [2: 候補ごとに、基礎の設定の事前強さを入れた新しい予測器へ学習の観測を投入し、held-out を評価する] [3: 平均負対数尤度が最小の候補を選ぶ（同点は先）],
//   引数: [base: 基礎の予測設定] [training: 学習の観測] [heldout: 評価に使う held-out の標本] [candidates: 事前強さの候補],
//   戻り値: [config: 選んだ事前強さを入れた予測設定],
//   副作用: [なし],
//   エラー: [候補が空・非正・非有限、held-out が空、または不正な観測・標本があればinvalid_argument]
// }
OpponentModelConfig select_prior_strength(OpponentModelConfig base,
                                          const std::span<const KifuReplyObservation> training,
                                          const std::span<const HeldoutReply> heldout,
                                          const std::span<const double> candidates) {
    if (candidates.empty())
        throw std::invalid_argument("prior strength candidates must not be empty");
    if (heldout.empty())
        throw std::invalid_argument("held-out samples must not be empty");
    for (const double candidate : candidates) {
        if (!std::isfinite(candidate) || candidate <= 0.0)
            throw std::invalid_argument("prior strength candidate must be positive and finite");
    }

    double best_loss = 0.0;
    OpponentModelConfig best = base;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        OpponentModelConfig config = base;
        config.prior_strength = candidates[i];
        OpponentModel model(config);
        for (const auto& observation : training)
            model.observe(observation.position_key, observation.reply_id, 1);
        const double loss = evaluate_holdout_prediction(model, heldout).mean_log_loss;
        if (i == 0 || loss < best_loss) {
            best_loss = loss;
            best = config;
        }
    }
    return best;
}

} // namespace kadoka::trap_mouse
