#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/namida_golem/generic_cfr.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::namida_golem {

// {
//   責務: [PoolEntry: AI Pool の1参加者（学習中の戦略・固定方策・古い checkpoint）を表す],
//   フィールド: [
//     name: 表示名,
//     role: learner（学習した戦略）・fixed（固定方策）・snapshot（古い checkpoint）のいずれか,
//     profile: 全情報集合の戦略,
//     participant: 競技個体 Registry へ登録する個体
//   ]
// }
struct PoolEntry {
    std::string name;
    std::string role;
    Profile profile;
    kadoka::best::Participant participant;
};

// {
//   責務: [make_solver_entry: ソルバーの現在の平均戦略から Pool の参加者を作る],
//   引数: [solver: 対象のソルバー] [role: learner か snapshot] [label: 名前に付ける識別子]
//   戻り値: [参加者。kind は experimental、family は namida-golem、layer は raw。設定の hash に更新規則・割引指数・反復数・game の指紋を含める],
//   エラー: [role が learner / snapshot 以外なら std::invalid_argument]
// }
PoolEntry make_solver_entry(const GenericCfrSolver& solver, const std::string& role, const std::string& label);

// {
//   責務: [make_fixed_entry: 固定方策（uniform / first / last）の参加者を作る],
//   引数: [game: 対象の game tree] [kind: 固定方策の種類]
//   戻り値: [参加者。kind は classical、family は fixed-policy],
//   エラー: [未知の kind は std::invalid_argument]
// }
PoolEntry make_fixed_entry(const ExplicitGame& game, const std::string& kind);

// {
//   責務: [LeagueReport: 総当たりの結果（Registry・Rating・期待値の対戦表）を保持する],
//   フィールド: [registry: 登録した個体] [ratings: 対局結果で更新した Rating] [names: Pool の並び] [matchup: 行の参加者が P0、列が P1 の時の P0 の期待利得（厳密）]
// }
struct LeagueReport {
    explicit LeagueReport(const std::vector<kadoka::best::ParticipantId>& ids) : ratings(ids) {}

    kadoka::best::ParticipantRegistry registry;
    kadoka::league::RatingStore ratings;
    std::vector<std::string> names;
    std::vector<std::vector<double>> matchup;
};

// {
//   責務: [sample_result: 2つの戦略で1局を標本抽出し、P0 から見た結果を返す],
//   引数: [game: 対象の game tree] [p0: P0 の戦略] [p1: P1 の戦略] [rng_state: 乱数の状態（更新される）]
//   戻り値: [P0 の利得が正なら black_win、負なら white_win、0 なら draw]
// }
kadoka::league::GameResult sample_result(const ExplicitGame& game, const Profile& p0, const Profile& p1,
                                         std::uint64_t& rng_state);

// {
//   責務: [run_league: Pool の全参加者を Registry へ登録し、総当たり（両席）で標本対局を行って Rating と対戦表を作る],
//   引数: [game: 対象の game tree] [entries: 参加者の一覧（2件以上、個体 ID が重複しない）] [games_per_seat: 組み合わせ・席ごとの対局数] [seed: 乱数の種]
//   戻り値: [LeagueReport],
//   エラー: [参加者が2件未満、個体 ID が重複する場合は std::invalid_argument]
// }
LeagueReport run_league(const ExplicitGame& game, const std::vector<PoolEntry>& entries, std::size_t games_per_seat,
                        std::uint64_t seed);

} // namespace kadoka::namida_golem
