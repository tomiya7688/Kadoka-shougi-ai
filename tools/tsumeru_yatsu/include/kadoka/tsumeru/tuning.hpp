#pragma once

#include "kadoka/tsumeru/mate_proof.hpp"

#include <cstdint>

namespace kadoka::tsumeru {

// {
//   責務: [TuningConfig: 詰み証明の予算などの調整対象の数値を、版番号つきで保持する],
//   フィールド: [
//     node_budget: 詰み証明のノード予算（既定値。リーグ実測で更新される）,
//     depth_limit: 詰み証明の深さ上限（既定値。本段階の update_tuning では変えない。後続で調整対象にする）,
//     version: 設定の版番号。値が変わるたびに1増える
//   ],
//   補足: [既定値は設計上の初期値であり、強さの数値目標ではない。値は update_tuning だけが変える]
// }
struct TuningConfig {
    std::uint64_t node_budget = 200000;
    int depth_limit = 15;
    std::uint64_t version = 1;
};

// {
//   責務: [TuningPolicy: 自動調整の閾値と上下限を保持する],
//   フィールド: [
//     raise_unknown_rate: 未確定率がこれを超えたら予算を増やす,
//     lower_unknown_rate: 未確定率がこれを下回ったら予算を減らす,
//     raise_numerator / raise_denominator: 予算増加の倍率（既定 5/4）,
//     lower_numerator / lower_denominator: 予算減少の倍率（既定 9/10）,
//     min_node_budget / max_node_budget: ノード予算の下限と上限,
//     min_depth_limit / max_depth_limit: 深さ上限の下限と上限
//   ],
//   補足: [閾値は初期提案。実測後に見直す。Issue #190 の「閾値は実測後に定義する」に従う]
// }
struct TuningPolicy {
    double raise_unknown_rate = 0.20;
    double lower_unknown_rate = 0.05;
    std::uint64_t raise_numerator = 5;
    std::uint64_t raise_denominator = 4;
    std::uint64_t lower_numerator = 9;
    std::uint64_t lower_denominator = 10;
    std::uint64_t min_node_budget = 10000;
    std::uint64_t max_node_budget = 10000000;
    int min_depth_limit = 1;
    int max_depth_limit = 31;
};

// {
//   責務: [LeagueStats: リーグ対局から集めた詰み証明の結果件数を保持する],
//   フィールド: [
//     proof_attempts: 詰み証明を試みた件数,
//     unknown_results: そのうち Unknown で終わった件数（unknown 分母は proof_attempts）
//   ],
//   補足: [件数は対局単位で集計する。unknown_results は proof_attempts 以下であること]
// }
struct LeagueStats {
    std::uint64_t proof_attempts = 0;
    std::uint64_t unknown_results = 0;
};

// {
//   責務: [update_tuning: リーグの未確定率に応じて詰み証明の予算を決定的に調整する],
//   処理: [
//     1: 証明件数が0なら、設定を変えずに返す,
//     2: 未確定率が raise_unknown_rate を超えれば、予算を倍率で増やす（上限で止める）,
//     3: 未確定率が lower_unknown_rate を下回れば、予算を倍率で減らす（下限で止める）,
//     4: 予算が変わった場合のみ version を1増やす
//   ],
//   引数: [current: 現在の設定], [stats: リーグ集計], [policy: 調整の閾値と上下限]
//   戻り値: [調整後の TuningConfig]
//   エラー: [std::invalid_argument: unknown_results が proof_attempts を超える場合、または current が上下限の外の場合]
// }
TuningConfig update_tuning(const TuningConfig& current, const LeagueStats& stats,
                           const TuningPolicy& policy = TuningPolicy{});

} // namespace kadoka::tsumeru
