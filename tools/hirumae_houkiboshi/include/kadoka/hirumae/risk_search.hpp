#pragma once

// {
//   責務: [真昼のほうき星（#308）の深さ 2 の αβ 探索（根の手と相手の応手の 2 手先）を提供する。葉の分布は方針の点数で比べ、相手は点数が最も低い応手を選ぶ（危険度を伝播させる）],
//   依存: [kadoka_shogi_core（着手・合法手）] [distribution_value（分布の予測）] [risk_selector（危険度指標と方針）]
// }

#include "kadoka/hirumae/distribution_value.hpp"
#include "kadoka/hirumae/risk_selector.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::hirumae {

// 探索の方式の名前（USI の Search オプションの値）。
inline constexpr const char* kSearchRoot = "root";
inline constexpr const char* kSearchAb2 = "ab2";
inline constexpr const char* kSearchAb3 = "ab3";

// {
//   責務: [SearchStats: 深さ 2 の探索で評価した葉と打ち切りの数を数える],
//   フィールド: [leaves: 分布を予測した葉の数] [cutoffs: αβ で打ち切った相手の応手の列の数]
// }
struct SearchStats {
    std::uint64_t leaves = 0;
    std::uint64_t cutoffs = 0;
};

// {
//   責務: [search_depth2: 根の合法手ごとに、相手の応手を含めた 2 手先の分布を αβ で求め、根の候補の列を作る],
//   処理: [1: 根の合法手を生成し、上限まで評価する] [2: 相手に合法手が無い根の手は証明済みの勝ちにする]
//   [3: 相手の各応手について、その後の局面（根の手番）の分布を予測する（応手の後に根に合法手が無ければ証明済みの負け）]
//   [4: 相手は方針の点数が最も低い応手を選ぶ（その分布を根の候補の分布にする）] [5: 根の既存の最良点より低くなった時点で打ち切る],
//   引数: [root: 根の局面（変更しない）] [model: 分布 Value] [policy_name: 方針の名前（ev・safe・upside のいずれか。auto は呼び出し側で決める）] [root_limit: 評価する根の合法手の上限] [stats: 探索の数を書く先（空でもよい）],
//   戻り値: [candidates: 根の候補の列（合法手の並び順）。打ち切られた手の分布は、その時点の最良の応手の分布（上界）],
//   副作用: [stats に数を足す],
//   エラー: [std::invalid_argument: 方針の名前が不正な時に送出する（get_policy が送出する）]
// }
[[nodiscard]] std::vector<Candidate> search_depth2(const shogi::Position& root, const DistValueModel& model,
                                                   const std::string& policy_name, std::size_t root_limit,
                                                   SearchStats* stats);

// {
//   責務: [search_depth3: 根の合法手ごとに、根・相手・根・葉の 4 手先（葉は相手の手番）の分布を αβ で求め、根の候補の列を作る（#308）],
//   処理: [1: 根の合法手を生成し、上限まで評価する] [2: 相手の応手と根の再応手を、根は点数最大・相手は点数最小として再帰で選ぶ（search_depth2 の一般化）] [3: 葉は相手の手番なので、分布を根の視点へ反転して点数にする] [4: 証明済みの勝ち・負けは葉より優先する],
//   引数: [root: 根の局面（変更しない）] [model: 分布 Value] [policy_name: 方針の名前（auto は呼び出し側で決める）] [root_limit: 評価する根の合法手の上限] [stats: 探索の数を書く先（空でもよい）],
//   戻り値: [candidates: 根の候補の列（合法手の並び順）],
//   副作用: [stats に数を足す],
//   エラー: [std::invalid_argument: 方針の名前が不正な時に送出する]
// }
[[nodiscard]] std::vector<Candidate> search_depth3(const shogi::Position& root, const DistValueModel& model,
                                                   const std::string& policy_name, std::size_t root_limit,
                                                   SearchStats* stats);

} // namespace kadoka::hirumae
