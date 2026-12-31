#include "kadoka/movegen.hpp"
#include "kadoka/tobiuo/shinkansen_tobiuo.hpp"
#include "kadoka/tobiuo/shinkansen_tobiuo_league.hpp"
#include "kadoka/tobiuo/shinkansen_tobiuo_learning.hpp"
#include "kadoka/tobiuo/shinkansen_tobiuo_telemetry.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [same_move: 2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる],
//   引数: [lhs: 比較する一方の指し手] [rhs: 比較するもう一方の指し手],
//   戻り値: [全て一致すれば true],
//   処理: [1: 移動元の有無と値を比べる] [2: 移動先・打つ駒・成りを比べる]
// }
bool same_move(const kadoka::shogi::Move& lhs, const kadoka::shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal_in: 指し手が局面の合法手に含まれるかを Core の合法手生成で調べる],
//   引数: [position: 局面] [move: 調べる指し手],
//   戻り値: [合法手なら true],
//   処理: [1: 合法手を生成する] [2: 一覧に同じ指し手があるか調べる]
// }
bool is_legal_in(const kadoka::shogi::Position& position, const kadoka::shogi::Move& move) {
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    for (const auto& candidate : legal) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [test_registry: 公式と Pure 版の Registry ID・個体 ID・重複拒否・保存形式を検証する],
//   処理: [1: manifest と ID を確認する] [2: 版ごとに ID が異なり、同じ設定で同じ ID になることを確認する] [3: 重複登録が拒否されることを確認する] [4: 保存と復元が一致することを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_registry() {
    const auto manifest = kadoka::tobiuo::official_manifest();
    expect(manifest.name == "新幹線トビウオ", "manifest name");
    expect(manifest.id == "shinkansen_tobiuo", "manifest id");
    expect(manifest.issue == "#327", "manifest issue");

    const kadoka::tobiuo::TobiuoConfig config{};
    const auto official = kadoka::tobiuo::make_shinkansen_tobiuo_participant(config);
    const auto again = kadoka::tobiuo::make_shinkansen_tobiuo_participant(config);
    expect(official.id.value == again.id.value, "same config must give the same participant id");
    const auto pure = kadoka::tobiuo::make_shinkansen_tobiuo_participant(
        config, kadoka::tobiuo::TobiuoVariant::PureSelfComplexityMinimizer);
    expect(pure.id.value != official.id.value, "variant must change the participant id");
    expect(pure.family == "pure_self_complexity_minimizer_v1", "pure family id");

    kadoka::tobiuo::TobiuoConfig changed = config;
    changed.strength_tolerance_cp += 1;
    const auto tweaked = kadoka::tobiuo::make_shinkansen_tobiuo_participant(changed);
    expect(tweaked.id.value != official.id.value, "config change must change the participant id");

    kadoka::best::ParticipantRegistry registry;
    kadoka::tobiuo::register_shinkansen_tobiuo_participant(registry, config);
    bool duplicate_rejected = false;
    try {
        kadoka::tobiuo::register_shinkansen_tobiuo_participant(registry, config);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "duplicate registration must be rejected");

    const std::string text = kadoka::best::serialize_registry(registry);
    const auto restored = kadoka::best::deserialize_registry(text);
    expect(kadoka::best::serialize_registry(restored) == text, "registry round trip must be stable");
}

// {
//   責務: [test_selection: 安全帯・同点の回転・予測式の版ごとの値を検証する],
//   処理: [1: 空の候補は空を返すことを確認する] [2: 強さの制約の外の手は、複雑さが小さくても選ばないことを確認する] [3: 同点は seed で決まる順で先の候補を選ぶことを確認する] [4: 版ごとの予測式の値を確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_selection() {
    expect(!kadoka::tobiuo::select_simplest_safe({}, 100, 0).has_value(), "empty candidates must give nothing");

    // 最良 100、許容 50：値 0 の手は安全帯の外なので、複雑さが小さくても選ばない
    const std::vector<kadoka::tobiuo::SafeCandidate> unsafe_case = {
        {0, 100, 5.0},
        {1, 0, 1.0},
    };
    const auto picked = kadoka::tobiuo::select_simplest_safe(unsafe_case, 50, 0);
    expect(picked.has_value() && *picked == 0, "candidate outside the strength band must not be chosen");

    // 同点の複雑さは seed の回転で先に走査した方が選ばれる
    const std::vector<kadoka::tobiuo::SafeCandidate> tie_case = {
        {0, 100, 2.0},
        {1, 100, 2.0},
    };
    const auto tie_seed0 = kadoka::tobiuo::select_simplest_safe(tie_case, 50, 0);
    const auto tie_seed1 = kadoka::tobiuo::select_simplest_safe(tie_case, 50, 1);
    expect(tie_seed0.has_value() && *tie_seed0 == 0, "seed 0 must start from the first candidate");
    expect(tie_seed1.has_value() && *tie_seed1 == 1, "seed 1 must start from the second candidate");

    // 予測式（既定の割引 0.5）: 幅 3、合法手数 10、候補差 2
    kadoka::tobiuo::SelfComplexityFeatures features;
    features.expected_width = 3.0;
    features.expected_branch = 10.0;
    features.expected_gap = 2.0;
    const kadoka::tobiuo::TobiuoConfig config{};
    const double pure_width = kadoka::tobiuo::predict_self_complexity(
        features, config, kadoka::tobiuo::TobiuoVariant::PureSelfComplexityMinimizer);
    const double pure_decision = kadoka::tobiuo::predict_self_complexity(
        features, config, kadoka::tobiuo::TobiuoVariant::PureDecisionCompressionSelector);
    const double pure_compute = kadoka::tobiuo::predict_self_complexity(
        features, config, kadoka::tobiuo::TobiuoVariant::PureComputeConservingSearch);
    expect(pure_width == 3.0, "pure self complexity minimizer uses the width only");
    expect(pure_decision == 1.0, "pure decision compression subtracts the gap");
    expect(pure_compute == 8.0, "pure compute conserving adds the discounted branch");
    const double official =
        kadoka::tobiuo::predict_self_complexity(features, config, kadoka::tobiuo::TobiuoVariant::Official);
    expect(official > 2.2 && official < 2.3, "official linear predictor value");
}

// {
//   責務: [test_fast_and_critical: 臨界判定と即指しの信頼を検証する],
//   処理: [1: 差が大きく警報が無ければ即指し、臨界ではないことを確認する] [2: 差が小さい・警報がある・王手の時は臨界で即指ししないことを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_fast_and_critical() {
    const kadoka::tobiuo::TobiuoConfig config{};
    expect(kadoka::tobiuo::is_fast_confident(500, 0, false, config), "wide gap without alarms is fast");
    expect(!kadoka::tobiuo::is_critical_position(500, 0, false, config), "wide gap is not critical");
    expect(!kadoka::tobiuo::is_fast_confident(50, 0, false, config), "near tie is not fast");
    expect(kadoka::tobiuo::is_critical_position(50, 0, false, config), "near tie is critical");
    expect(!kadoka::tobiuo::is_fast_confident(500, 1, false, config), "tactical alarm blocks fast exit");
    expect(!kadoka::tobiuo::is_fast_confident(500, 0, true, config), "check blocks fast exit");
    expect(kadoka::tobiuo::is_critical_position(500, 0, true, config), "check is critical");
}

// {
//   責務: [test_bank_and_cache: ComputeBank の下限と引き出し、先読みキャッシュの上限と消去を検証する],
//   処理: [1: 下限を残して引き出せることを確認する] [2: 上限を超えた先読みは古い件から消えることを確認する] [3: 消去で空になることを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_bank_and_cache() {
    kadoka::tobiuo::ComputeBank bank(30);
    bank.deposit(100);
    expect(bank.available() == 70, "available must keep the reserve floor");
    expect(bank.withdraw(200) == 70, "withdraw must not go below the floor");
    expect(bank.balance() == 30, "balance must stop at the floor");
    expect(bank.available() == 0, "nothing is available at the floor");
    bank.deposit(5);
    expect(bank.withdraw(3) == 3, "small withdraw is granted in full");

    kadoka::tobiuo::PreparedLineCache cache(2);
    kadoka::tobiuo::PreparedLineCache::Entry entry{};
    entry.predicted_width = 4;
    cache.store("a", entry);
    cache.store("b", entry);
    cache.store("c", entry);
    expect(cache.size() == 2, "cache must keep at most its capacity");
    expect(!cache.lookup("a").has_value(), "the oldest key must be evicted");
    expect(cache.lookup("c").has_value(), "the newest key must stay");
    cache.clear();
    expect(cache.size() == 0, "clear must empty the cache");
}

// {
//   責務: [test_failure_names: 失敗類型の固定名を検証する],
//   処理: [1: 代表的な類型の名前が仕様どおりか確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_failure_names() {
    expect(kadoka::tobiuo::tobiuo_failure_name(kadoka::tobiuo::TobiuoFailure::FastLoss) == "FAST_LOSS",
           "FAST_LOSS name");
    expect(kadoka::tobiuo::tobiuo_failure_name(kadoka::tobiuo::TobiuoFailure::EngineSpecificOverfit) ==
               "ENGINE_SPECIFIC_OVERFIT",
           "ENGINE_SPECIFIC_OVERFIT name");
}

// {
//   責務: [test_engine_legal: 版ごとに、平手と後手番の局面で合法手を返し、局面を変えないことを検証する],
//   処理: [1: 版ごとに固定の節点数で探索する] [2: 返した手が合法手であることを確認する] [3: 探索後も局面の SFEN が変わらないことを確認する] [4: 後手番でも合法手を返すことを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_engine_legal() {
    const auto start = kadoka::shogi::Position::startpos();
    const auto white_to_move =
        kadoka::shogi::Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const kadoka::tobiuo::TobiuoVariant variants[] = {
        kadoka::tobiuo::TobiuoVariant::Official,
        kadoka::tobiuo::TobiuoVariant::PureSelfComplexityMinimizer,
        kadoka::tobiuo::TobiuoVariant::PureDecisionCompressionSelector,
        kadoka::tobiuo::TobiuoVariant::PureComputeConservingSearch,
    };
    for (const auto variant : variants) {
        kadoka::shogi::SearchLimits limits;
        limits.node_limit = 6000;
        kadoka::tobiuo::ShinkansenTobiuoEngine engine(kadoka::tobiuo::TobiuoConfig{}, variant);
        const std::string before = start.to_sfen();
        const auto result = engine.search(start, limits);
        expect(is_legal_in(start, result.best_move), "returned move must be legal at the start position");
        expect(start.to_sfen() == before, "search must not change the position");
        expect(engine.name().size() > 0, "engine name");

        kadoka::tobiuo::ShinkansenTobiuoEngine second(kadoka::tobiuo::TobiuoConfig{}, variant);
        const auto again = second.search(start, limits);
        expect(same_move(result.best_move, again.best_move), "same input must give the same move");

        const auto black_result = engine.search(white_to_move, limits);
        expect(is_legal_in(white_to_move, black_result.best_move), "white to move must also get a legal move");
    }
}

// {
//   責務: [test_time_limit: 時間切れでも合法手を返すことを検証する],
//   処理: [1: 0 ミリ秒の時間制限で探索する] [2: 返した手が合法手であることを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_time_limit() {
    const auto start = kadoka::shogi::Position::startpos();
    kadoka::shogi::SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    kadoka::tobiuo::ShinkansenTobiuoEngine engine;
    const auto result = engine.search(start, limits);
    expect(is_legal_in(start, result.best_move), "time-out must still return a legal move");
}

// {
//   責務: [test_prepared_line: 予想した相手の応手の後で、先読みの即指しが使われることを検証する],
//   処理: [1: 平手で探索する] [2: 相手の各応手の後の局面で、探索器の複製を使って次の手を調べる] [3: 即指しの停止理由が1つ以上あり、返した手が合法手であることを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_prepared_line() {
    const auto start = kadoka::shogi::Position::startpos();
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 6000;

    // 既定の候補幅の閾値では、平手の先読みは幅が広く即指しに使われない
    kadoka::tobiuo::ShinkansenTobiuoEngine default_engine;
    const auto default_first = default_engine.search(start, limits);
    expect(is_legal_in(start, default_first.best_move), "default first move must be legal");
    const auto default_after = start.after_move(default_first.best_move);
    std::size_t default_hits = 0;
    for (const auto& reply : kadoka::shogi::generate_legal_moves(default_after)) {
        kadoka::tobiuo::ShinkansenTobiuoEngine copy = default_engine;
        if (copy.search(default_after.after_move(reply), limits).info.find("prepared_line_hit") != std::string::npos) {
            ++default_hits;
        }
    }
    expect(default_hits == 0, "wide prepared lines must not be trusted under the default threshold");

    // 閾値を広げると、予想した応手の後で即指しが使われる
    kadoka::tobiuo::TobiuoConfig wide;
    wide.shock_width_threshold = 1000;
    kadoka::tobiuo::ShinkansenTobiuoEngine engine(wide);
    const auto first = engine.search(start, limits);
    expect(is_legal_in(start, first.best_move), "first move must be legal");

    const auto after_move = start.after_move(first.best_move);
    const auto replies = kadoka::shogi::generate_legal_moves(after_move);
    std::size_t hits = 0;
    for (const auto& reply : replies) {
        const auto next_position = after_move.after_move(reply);
        kadoka::tobiuo::ShinkansenTobiuoEngine copy = engine;
        const auto next = copy.search(next_position, limits);
        expect(is_legal_in(next_position, next.best_move), "next move must be legal");
        if (next.info.find("prepared_line_hit") != std::string::npos) {
            ++hits;
        }
    }
    expect(hits >= 1, "the expected reply must reuse the prepared line at least once");
}

// {
//   責務: [test_refinement: ComputeBank に貯めた節約を、複雑さの衝撃の時に深読みへ使うことを検証する],
//   処理: [1: 既定より大きい通常予算で1手探索し、節約を銀行へ貯める] [2: 予想と違う局面を探索して衝撃の深読みが使われたことを確認する] [3: 返した手が合法手であることを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_refinement() {
    kadoka::tobiuo::TobiuoConfig config;
    config.normal_node_budget = 200000;
    config.bank_reserve_floor = 0;
    kadoka::tobiuo::ShinkansenTobiuoEngine engine(config);
    const auto start = kadoka::shogi::Position::startpos();
    const auto first = engine.search(start, kadoka::shogi::SearchLimits{});
    expect(is_legal_in(start, first.best_move), "first move must be legal");
    expect(engine.bank_balance() > 0, "a normal search must bank the saved compute");

    // 予想していない局面（開始局面そのもの）で探索すると、衝撃として深読みに入る
    const auto second = engine.search(start, kadoka::shogi::SearchLimits{});
    expect(is_legal_in(start, second.best_move), "shock search must return a legal move");
    expect(second.info.find("stop=shock_refined") != std::string::npos,
           "a deviation with a banked budget must take the refined shock path");
    expect(second.depth == 4, "a refined shock search must report the 4-ply depth");
}

// {
//   責務: [test_league: 新幹線トビウオを Registry へ登録し、リーグ対局で2件以上の対局ログが出ることを検証する],
//   処理: [1: 公式と Pure 版の個体と Engine を作る] [2: 短い対局上限でリーグを回す] [3: 登録の保存形式と対局ログが出ることを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [Engine の search が呼ばれる],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_league() {
    kadoka::tobiuo::ShinkansenTobiuoEngine official_engine;
    kadoka::tobiuo::ShinkansenTobiuoEngine pure_engine(kadoka::tobiuo::TobiuoConfig{},
                                                       kadoka::tobiuo::TobiuoVariant::PureSelfComplexityMinimizer);
    std::vector<kadoka::tobiuo::LeagueEntrant> entrants;
    entrants.push_back(
        kadoka::tobiuo::LeagueEntrant{kadoka::tobiuo::make_shinkansen_tobiuo_participant(), &official_engine});
    entrants.push_back(kadoka::tobiuo::LeagueEntrant{
        kadoka::tobiuo::make_shinkansen_tobiuo_participant(kadoka::tobiuo::TobiuoConfig{},
                                                           kadoka::tobiuo::TobiuoVariant::PureSelfComplexityMinimizer),
        &pure_engine});

    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 2000;
    limits.white_search.node_limit = 2000;
    limits.max_plies = 8;
    const auto run = kadoka::tobiuo::run_shinkansen_tobiuo_league(entrants, kadoka::league::SchedulerOptions{}, limits,
                                                                  kadoka::shogi::Position::startpos());
    expect(!run.registry_text.empty(), "league must produce a registry text");
    expect(run.games.size() >= 2, "round robin of two entrants must play at least two games");
    expect(!run.games.front().black_think.empty() && !run.games.front().black_trace.empty(), "league records traces");
    expect(kadoka::tobiuo::tobiuo_timeline_tsv(run).find("\tblack\t") != std::string::npos, "timeline rows");
    for (const auto& game : run.games) {
        expect(game.black_illegal == 0 && game.white_illegal == 0, "league engines must not output illegal moves");
    }

    bool threw = false;
    try {
        kadoka::tobiuo::LeagueEntrant lone{kadoka::tobiuo::make_shinkansen_tobiuo_participant(), &official_engine};
        (void)kadoka::tobiuo::run_shinkansen_tobiuo_league({lone}, kadoka::league::SchedulerOptions{}, limits,
                                                           kadoka::shogi::Position::startpos());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "league with one entrant must be rejected");
}

// {
//   責務: [test_future_cost: 割引の合計と、数手番先の費用が選択の記録に反映されることを検証する],
//   処理: [1: 割引の合計の値を確認する] [2: horizon 1 と 2 で同じ局面を読み、2 の方が多く葉評価を使うことを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_future_cost() {
    expect(kadoka::tobiuo::discounted_future_cost({}, 0.5) == 0.0, "empty costs are zero");
    expect(kadoka::tobiuo::discounted_future_cost({4.0, 2.0, 8.0}, 0.5) == 7.0, "costs are discounted per turn");

    const auto start = kadoka::shogi::Position::startpos();
    kadoka::tobiuo::TobiuoConfig near_config;
    near_config.future_horizon = 1;
    kadoka::tobiuo::ShinkansenTobiuoEngine near_engine(near_config);
    kadoka::tobiuo::ShinkansenTobiuoEngine far_engine;
    const auto near_result = near_engine.search(start, kadoka::shogi::SearchLimits{});
    const auto far_result = far_engine.search(start, kadoka::shogi::SearchLimits{});
    expect(far_result.nodes > near_result.nodes, "looking two own turns ahead must cost extra probes");
    expect(is_legal_in(start, far_result.best_move), "future cost search must return a legal move");
    expect(far_engine.trace().size() == 1 && far_engine.trace().front().searched, "search must be traced");
    far_engine.new_game();
    expect(far_engine.trace().empty() && far_engine.bank_balance() == 0, "new game must reset the state");
}

// {
//   責務: [test_cached_fallback: 読み切れない時に、準備した手を fallback に使うことを検証する],
//   処理: [1: 即指しを禁じる閾値で 1 手読む] [2: 相手の各応手の後を葉評価 1 で読み、準備した手の fallback が現れることを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_cached_fallback() {
    kadoka::tobiuo::TobiuoConfig config;
    config.shock_width_threshold = 0;
    kadoka::tobiuo::ShinkansenTobiuoEngine engine(config);
    const auto start = kadoka::shogi::Position::startpos();
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 6000;
    const auto after = start.after_move(engine.search(start, limits).best_move);
    kadoka::shogi::SearchLimits tiny;
    tiny.node_limit = 1;
    std::size_t cached = 0;
    for (const auto& reply : kadoka::shogi::generate_legal_moves(after)) {
        kadoka::tobiuo::ShinkansenTobiuoEngine copy = engine;
        const auto next = after.after_move(reply);
        const auto result = copy.search(next, tiny);
        expect(is_legal_in(next, result.best_move), "fallback must be legal");
        if (result.info.find("cached_fallback") != std::string::npos) {
            ++cached;
        }
    }
    expect(cached == 1, "only the expected reply must use the cached fallback");
}

// {
//   責務: [test_learning: 線形の教師標本から重みを復元できることと、不足標本の拒否、教師値の作成を検証する],
//   処理: [1: 既知の重みで標本を作り学習する] [2: 予測が一致することを確認する] [3: 標本不足が拒否されることを確認する] [4: 実探索の教師標本が正の費用を持つことを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_learning() {
    kadoka::tobiuo::TobiuoConfig truth;
    truth.weight_width = 3.0;
    truth.weight_branch = 0.4;
    truth.weight_gap = 2.0;
    truth.bias = 7.0;
    std::vector<kadoka::tobiuo::TeacherSample> samples;
    for (int i = 0; i < 12; ++i) {
        kadoka::tobiuo::TeacherSample sample;
        sample.features.expected_width = 1.0 + i % 4;
        sample.features.expected_branch = 10.0 + 3.0 * (i % 5);
        sample.features.expected_gap = 0.5 * (i % 3) + 0.1 * i;
        sample.future_compute =
            kadoka::tobiuo::predict_self_complexity(sample.features, truth, kadoka::tobiuo::TobiuoVariant::Official);
        samples.push_back(sample);
    }
    const auto fitted = kadoka::tobiuo::fit_self_complexity_weights(samples, kadoka::tobiuo::TobiuoConfig{});
    expect(kadoka::tobiuo::mean_prediction_error(samples, fitted) < 0.01, "fit must recover the linear teacher");
    expect(std::abs(fitted.weight_width - 3.0) < 0.01, "width weight must be recovered");

    bool threw = false;
    try {
        (void)kadoka::tobiuo::fit_self_complexity_weights({}, kadoka::tobiuo::TobiuoConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "too few samples must be rejected");

    const auto start = kadoka::shogi::Position::startpos();
    const auto move = kadoka::shogi::generate_legal_moves(start).front();
    const auto teacher = kadoka::tobiuo::make_teacher_sample(start, move, kadoka::tobiuo::TobiuoConfig{}, 1);
    expect(teacher.future_compute > 0.0 && teacher.features.replies > 0, "teacher sample must measure future cost");
}

// {
//   責務: [has_failure: 失敗類型の一覧に指定の類型があるかを返す],
//   引数: [failures: 一覧] [failure: 類型],
//   戻り値: [含まれれば true],
//   処理: [1: 一覧を探す]
// }
bool has_failure(const std::vector<kadoka::tobiuo::TobiuoFailure>& failures, kadoka::tobiuo::TobiuoFailure failure) {
    return std::find(failures.begin(), failures.end(), failure) != failures.end();
}

// {
//   責務: [test_classifier: 失敗類型の自動分類と消費の集計を検証する],
//   処理: [1: 類型ごとの記録を作り分類する] [2: 正常な勝ちに失敗が付かないことを確認する] [3: 消費の集計を確認する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば std::runtime_error]
// }
void test_classifier() {
    using kadoka::tobiuo::MoveTrace;
    using kadoka::tobiuo::SelfOutcome;
    using kadoka::tobiuo::TobiuoFailure;
    MoveTrace calm;
    calm.nodes = 900;
    calm.normal_budget = 1000;
    calm.searched = true;
    calm.expected_width = 2.0;
    expect(kadoka::tobiuo::classify_tobiuo_failures({calm}, SelfOutcome::Win).empty(), "a clean win has no failure");

    MoveTrace hit;
    hit.normal_budget = 1000;
    hit.prepared_hit = true;
    MoveTrace collapse = calm;
    collapse.nodes = 0;
    collapse.value = -900;
    collapse.best_value = -700;
    collapse.expected_width = 20.0;
    collapse.shock = true;
    collapse.critical = true;
    collapse.bank_available = 500;
    collapse.bank_balance = 5000;
    const auto lost = kadoka::tobiuo::classify_tobiuo_failures({calm, hit, collapse, collapse}, SelfOutcome::Loss);
    for (const auto failure : {TobiuoFailure::FastLoss, TobiuoFailure::FalseSimple, TobiuoFailure::FutureComplexityBomb,
                               TobiuoFailure::OverSimplification, TobiuoFailure::ClockHoarding,
                               TobiuoFailure::BankUnused, TobiuoFailure::MazeCaptured, TobiuoFailure::CacheTrap}) {
        expect(has_failure(lost, failure), "expected loss failure is missing");
    }

    MoveTrace winning = calm;
    winning.value = 900;
    winning.gap = 900;
    winning.bank_withdrawn = 100;
    const auto drawn = kadoka::tobiuo::classify_tobiuo_failures({winning}, SelfOutcome::Draw, {}, {}, 30.0);
    expect(has_failure(drawn, TobiuoFailure::DrawSimplification), "draw from a winning value");
    expect(has_failure(drawn, TobiuoFailure::BadInvestment), "investment in a clear position");
    expect(has_failure(drawn, TobiuoFailure::EngineSpecificOverfit), "simple only for its own search");

    const auto metrics = kadoka::tobiuo::summarize_self_compute({{100, 10, 3, false}, {300, 30, 4, true}}, {calm, hit});
    expect(metrics.moves == 2 && metrics.average_nodes == 200.0, "average nodes");
    expect(metrics.average_micros == 20.0 && metrics.p95_micros == 30, "think time");
    expect(metrics.timeouts == 1 && metrics.fast_exit_rate == 0.5, "timeouts and fast exits");
    expect(kadoka::tobiuo::strength_per_cpu_second(1.0, metrics) == 25000.0, "strength per compute");
}

} // namespace

int main() {
    try {
        test_registry();
        test_selection();
        test_fast_and_critical();
        test_bank_and_cache();
        test_failure_names();
        test_engine_legal();
        test_time_limit();
        test_prepared_line();
        test_refinement();
        test_league();
        test_future_cost();
        test_cached_fallback();
        test_learning();
        test_classifier();
    } catch (const std::exception& error) {
        std::cerr << "shinkansen_tobiuo_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "shinkansen_tobiuo_test passed\n";
    return 0;
}
