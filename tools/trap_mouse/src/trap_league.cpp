#include "kadoka/trap_mouse/trap_league.hpp"

#include <cmath>
#include <map>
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

} // namespace kadoka::trap_mouse
