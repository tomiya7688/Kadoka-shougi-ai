#include "kadoka/tsumeru/league.hpp"

namespace kadoka::tsumeru {

// {
//   責務: [collect_league_stats: リーグ対局で試みた詰み証明の結果を、update_tuning 用の件数に集計する],
//   処理: [
//     1: 試みた件数として attempts の要素数を数える,
//     2: そのうち status が Unknown の件数を数える（Disproven は未確定ではなく結論として数える）
//   ],
//   引数: [attempts: 対局の各局面で試みた詰み証明の結果（順序は問わない）]
//   戻り値: [LeagueStats: proof_attempts と unknown_results]
//   補足: [件数だけを数え、乱数や時刻を使わない。同じ入力には同じ出力を返す]
// }
LeagueStats collect_league_stats(const std::vector<MateProof>& attempts) {
    LeagueStats stats;
    stats.proof_attempts = attempts.size();
    for (const MateProof& proof : attempts) {
        if (proof.status == ProofStatus::Unknown)
            ++stats.unknown_results;
    }
    return stats;
}

// {
//   責務: [tune_after_league: リーグ1回分の詰み証明結果から、次の詰み証明の設定を決定的に作る],
//   処理: [
//     1: collect_league_stats で件数を集計する,
//     2: update_tuning に集計・現在の設定・方針を渡して調整後の設定を得る
//   ],
//   引数: [current: 現在の設定], [attempts: リーグ1回分の詰み証明結果], [policy: 調整の閾値と上下限]
//   戻り値: [調整後の TuningConfig。試みが0件なら current と同じ値]
//   エラー: [std::invalid_argument: update_tuning が矛盾を検出した場合]
//   補足: [リーグを繰り返すたびに本関数を呼ぶことで、予算が未確定率に応じて自動で調整される]
// }
TuningConfig tune_after_league(const TuningConfig& current, const std::vector<MateProof>& attempts,
                               const TuningPolicy& policy) {
    return update_tuning(current, collect_league_stats(attempts), policy);
}

} // namespace kadoka::tsumeru
