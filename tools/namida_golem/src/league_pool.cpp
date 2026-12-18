#include "kadoka/namida_golem/league_pool.hpp"

#include "kadoka/best/manifest.hpp"

#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>

namespace kadoka::namida_golem {
namespace {

// {
//   責務: [next_unit: splitmix64 で乱数を1つ進め、[0,1) の値を返す],
//   引数: [state: 乱数の状態（更新される）]
//   戻り値: [0 以上 1 未満の値]
// }
double next_unit(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return static_cast<double>(z >> 11) / 9007199254740992.0;
}

// {
//   責務: [pick: 確率の列から1つ標本する],
//   引数: [weights: 確率（和は1）] [state: 乱数の状態]
//   戻り値: [選んだ添字（丸め誤差は末尾が受ける）]
// }
std::size_t pick(const std::vector<double>& weights, std::uint64_t& state) {
    const double u = next_unit(state);
    double acc = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        acc += weights[i];
        if (u < acc) {
            return i;
        }
    }
    return weights.size() - 1;
}

// {
//   責務: [token: 文字列を Registry の token（ASCII の英数字と ._-）にする],
//   引数: [text: 元の文字列]
//   戻り値: [許されない文字を _ に置き換えた文字列]
// }
std::string token(const std::string& text) {
    std::string out = text;
    for (char& c : out) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' ||
                        c == '_' || c == '-';
        if (!ok) {
            c = '_';
        }
    }
    return out;
}

// {
//   責務: [number: 浮動小数点を再現できる文字列にする],
//   引数: [v: 値]
//   戻り値: [%.17g の文字列]
// }
std::string number(double v) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", v);
    return buffer;
}

// {
//   責務: [variant_text: 更新規則の名前を返す],
//   引数: [variant: 更新規則]
//   戻り値: [vanilla / plus / discounted]
// }
std::string variant_text(CfrVariant variant) {
    switch (variant) {
    case CfrVariant::vanilla:
        return "vanilla";
    case CfrVariant::plus:
        return "plus";
    case CfrVariant::discounted:
        return "discounted";
    }
    return "unknown";
}

// {
//   責務: [finish_participant: 設定の hash と個体 ID を埋める],
//   引数: [participant: 個体（family・kind・model_id・model_version は設定済み）] [search: 探索設定の map] [orchestrator: 構成設定の map]
//   戻り値: [ID まで埋めた個体]
// }
kadoka::best::Participant finish_participant(kadoka::best::Participant participant,
                                             const std::map<std::string, std::string>& search,
                                             const std::map<std::string, std::string>& orchestrator) {
    participant.layer = kadoka::best::LayerType::raw;
    participant.search_config_hash = kadoka::best::compute_config_hash(search);
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash(orchestrator);
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"budget", "none"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace

// {
//   責務: [make_solver_entry: ソルバーの平均戦略から Pool の参加者を作る],
//   引数: [solver: 対象のソルバー] [role: learner か snapshot] [label: 識別子]
//   戻り値: [参加者],
//   エラー: [role が不正なら std::invalid_argument]
// }
PoolEntry make_solver_entry(const GenericCfrSolver& solver, const std::string& role, const std::string& label) {
    if (role != "learner" && role != "snapshot") {
        throw std::invalid_argument("role は learner か snapshot です");
    }
    const DiscountParams p = solver.params();
    const std::string game = solver.game().name;
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = "namida-golem";
    participant.model_id = token("cfr-" + game + "-" + label);
    participant.model_version = "iter" + std::to_string(solver.iterations());
    PoolEntry entry;
    entry.name = participant.model_id + "@" + participant.model_version;
    entry.role = role;
    entry.profile = solver.average_profile();
    entry.participant = finish_participant(participant,
                                           {{"variant", variant_text(solver.variant())},
                                            {"alpha", number(p.alpha)},
                                            {"beta", number(p.beta)},
                                            {"gamma", number(p.gamma)},
                                            {"iterations", std::to_string(solver.iterations())}},
                                           {{"game_fingerprint", game_fingerprint(solver.game())}, {"role", role}});
    return entry;
}

// {
//   責務: [make_fixed_entry: 固定方策の参加者を作る],
//   引数: [game: 対象の game tree] [kind: uniform / first / last]
//   戻り値: [参加者],
//   エラー: [未知の kind は std::invalid_argument]
// }
PoolEntry make_fixed_entry(const ExplicitGame& game, const std::string& kind) {
    PoolEntry entry;
    entry.profile = fixed_policy_profile(game, kind);
    if (entry.profile.empty()) {
        throw std::invalid_argument("未知の固定方策: " + kind);
    }
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "fixed-policy";
    participant.model_id = token("fixed-" + kind + "-" + game.name);
    participant.model_version = "1";
    entry.name = participant.model_id;
    entry.role = "fixed";
    entry.participant =
        finish_participant(participant, {{"policy", kind}}, {{"game_fingerprint", game_fingerprint(game)}});
    return entry;
}

// {
//   責務: [sample_result: 2つの戦略で1局を標本抽出する],
//   引数: [game: 対象の game tree] [p0: P0 の戦略] [p1: P1 の戦略] [rng_state: 乱数の状態]
//   戻り値: [P0 から見た結果]
// }
kadoka::league::GameResult sample_result(const ExplicitGame& game, const Profile& p0, const Profile& p1,
                                         std::uint64_t& rng_state) {
    int node = 0;
    while (game.nodes[static_cast<std::size_t>(node)].kind != GameNode::Kind::terminal) {
        const GameNode& n = game.nodes[static_cast<std::size_t>(node)];
        std::size_t child = 0;
        if (n.kind == GameNode::Kind::chance) {
            child = pick(n.probabilities, rng_state);
        } else {
            const Profile& profile = n.player == 0 ? p0 : p1;
            child = pick(profile[static_cast<std::size_t>(n.infoset)], rng_state);
        }
        node = n.children[child];
    }
    const double u = game.nodes[static_cast<std::size_t>(node)].utility[0];
    if (u > 1e-12) {
        return kadoka::league::GameResult::black_win;
    }
    if (u < -1e-12) {
        return kadoka::league::GameResult::white_win;
    }
    return kadoka::league::GameResult::draw;
}

// {
//   責務: [run_league: 参加者を登録し、総当たりで標本対局して Rating と厳密な対戦表を作る],
//   引数: [game: 対象の game tree] [entries: 参加者] [games_per_seat: 席ごとの対局数] [seed: 乱数の種]
//   戻り値: [LeagueReport],
//   エラー: [参加者が2件未満・ID の重複は std::invalid_argument]
// }
LeagueReport run_league(const ExplicitGame& game, const std::vector<PoolEntry>& entries, std::size_t games_per_seat,
                        std::uint64_t seed) {
    if (entries.size() < 2) {
        throw std::invalid_argument("参加者は2件以上必要です");
    }
    std::vector<kadoka::best::ParticipantId> ids;
    for (const PoolEntry& entry : entries) {
        ids.push_back(entry.participant.id);
    }
    LeagueReport report(ids);
    for (const PoolEntry& entry : entries) {
        report.registry.register_participant(entry.participant);
        report.names.push_back(entry.name);
    }
    std::uint64_t rng = seed;
    report.matchup.assign(entries.size(), std::vector<double>(entries.size(), 0.0));
    for (std::size_t i = 0; i < entries.size(); ++i) {
        for (std::size_t j = 0; j < entries.size(); ++j) {
            if (i == j) {
                continue;
            }
            report.matchup[i][j] = evaluate_profile(game, [&] {
                // 行 i が P0、列 j が P1 の戦略の組を作る
                Profile joint(game.infosets.size());
                for (std::size_t k = 0; k < game.infosets.size(); ++k) {
                    joint[k] = game.infosets[k].player == 0 ? entries[i].profile[k] : entries[j].profile[k];
                }
                return joint;
            }())[0];
            for (std::size_t g = 0; g < games_per_seat; ++g) {
                report.ratings.record_result(entries[i].participant.id, entries[j].participant.id,
                                             sample_result(game, entries[i].profile, entries[j].profile, rng));
            }
        }
    }
    return report;
}

} // namespace kadoka::namida_golem
