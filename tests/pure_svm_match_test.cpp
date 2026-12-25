#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/svm/svm_engine.hpp"
#include "kadoka/svm/svm_features.hpp"
#include "kadoka/svm/svm_league.hpp"
#include "kadoka/svm/svm_model.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::svm;

namespace {

/*
{
  "責務": { "AlphaBetaBaseline": "同系統の標準評価器（固定の駒価値）で αβ 探索する比較用 Engine" },
  "フィールド": { "name": "比較用の Engine 名（固定）" }
}
*/
class AlphaBetaBaseline final : public Engine {
  public:
    /*
    {
      "責務": { "name": "比較用 Engine の名前を返す" },
      "戻り値": { "name": "baseline_alpha_beta" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "baseline_alpha_beta";
    }

    /*
    {
      "責務": { "search": "固定の駒価値評価で αβ 探索し、結果を Engine の形式へ詰める" },
      "処理": ["制限の node_limit と time_limit を αβ の上限へ写す"],
      "引数": { "position": "探索する局面", "limits": "探索の上限" },
      "戻り値": { "result": "最善手・評価値・ノード数" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = 2;
        options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : 100000;
        if (limits.time_limit) {
            options.time_limit_ms = limits.time_limit->count();
        }
        const kadoka::alpha_beta::SearchResult found = searcher.search(position, options);
        SearchResult result;
        result.best_move = found.best_move.value_or(Move{});
        result.score_cp = found.score;
        result.nodes = found.nodes;
        result.depth = static_cast<unsigned>(found.depth_reached);
        result.info = "baseline_alpha_beta depth=2";
        return result;
    }
};

/*
{
  "責務": { "make_baseline_participant": "比較用 αβ 基準の Registry 個体を作る（SVM とは別の ID）" },
  "戻り値": { "participant": "family と設定が αβ 基準を表す個体" }
}
*/
kadoka::best::Participant make_baseline_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "baseline_alpha_beta";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "baseline_alpha_beta";
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "2"}, {"evaluator", "material"}});
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "expect_throws": "関数が例外を投げることを確かめる" },
  "引数": { "action": "試す処理" },
  "副作用": { "状態": "例外が出なければ assert で停止する" }
}
*/
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": { "short_limits": "試験用の短い対局上限を作る" },
  "戻り値": { "limits": "両者 node 上限 6、最大 12 手" }
}
*/
runtime::MatchLimits short_limits() {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    return limits;
}

/*
{
  "責務": { "trained_model": "固定盤面特徴の小さな合成データで線形 SVR を学習し、重みの非零なモデルを作る" },
  "処理": [
    "startpos と零ベクトルの 2 行を作り、目的値 +1 と -1 を与える",
    "既定の preset（線形）で train_svr を呼ぶ"
  ],
  "戻り値": { "model": "学習済みモデル" }
}
*/
SvmModel trained_model() {
    const std::vector<double> start = extract_board_features(Position::startpos());
    const std::vector<double> zeros(kBoardFeatureDimension, 0.0);
    return train_svr({start, zeros}, {1.0, -1.0}, SvmPreset{});
}

/*
{
  "責務": { "test_registry_registration": "Registry への登録、ID の安定、モデルと設定による ID の変化、重複登録の拒否を確かめる" },
  "処理": [
    "登録して ID を検索し、family・model_id・検証結果を確かめる",
    "同じモデルと設定から作った ID が一致することを確かめる",
    "係数や評価設定を変えると ID が変わることを確かめる",
    "同じ個体の再登録が例外になることを確かめる"
  ]
}
*/
void test_registry_registration() {
    const SvmModel model = trained_model();
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_svm_participant(registry, model);
    assert(registered.family == "pure_svm");
    assert(registered.model_id == "pure_svm");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_svm_participant(model).id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());

    SvmModel changed = model;
    changed.bias += 0.5;
    assert(!(make_svm_participant(changed).id == registered.id));

    SvmEngineConfig other_config;
    other_config.score_scale_cp = 500;
    assert(!(make_svm_participant(model, other_config).id == registered.id));

    expect_throws([&] { (void)register_svm_participant(registry, model); });
}

/*
{
  "責務": { "test_league_harness": "ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる" },
  "処理": [
    "同じモデルで評価設定の違う 2 個体を登録する",
    "往復 2 局を短い上限で対局し、ログと不正手 0 を確かめる",
    "個体が 1 件なら拒否する"
  ]
}
*/
void test_league_harness() {
    const SvmModel model = trained_model();
    SvmEngine first(model);
    SvmEngineConfig second_config;
    second_config.score_scale_cp = 500;
    SvmEngine second(model, second_config);
    const std::vector<LeagueEntrant> entrants{{make_svm_participant(model), &first},
                                              {make_svm_participant(model, second_config), &second}};
    const LeagueRun run =
        run_svm_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_svm") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_svm_league({entrants.front()}, {}, short_limits(), Position::startpos()); });
}

/*
{
  "責務": { "test_fixed_seed_league_reproducible": "同じ計画の対局は同じ結果・手数・不正手になることを確かめる" },
  "処理": [
    "同じ個体と同じ計画で対局を 2 回行う",
    "結果・手数・不正手が一致することを確かめる"
  ]
}
*/
void test_fixed_seed_league_reproducible() {
    const SvmModel model = trained_model();
    SvmEngine first(model);
    SvmEngineConfig second_config;
    second_config.score_scale_cp = 500;
    SvmEngine second(model, second_config);
    const std::vector<LeagueEntrant> entrants{{make_svm_participant(model), &first},
                                              {make_svm_participant(model, second_config), &second}};
    const LeagueRun a =
        run_svm_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    const LeagueRun b =
        run_svm_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(a.games.size() == b.games.size());
    for (std::size_t index = 0; index < a.games.size(); ++index) {
        assert(a.games[index].result == b.games[index].result);
        assert(a.games[index].plies == b.games[index].plies);
        assert(a.games[index].black_illegal == b.games[index].black_illegal);
        assert(a.games[index].white_illegal == b.games[index].white_illegal);
    }
}

/*
{
  "責務": { "test_baseline_match": "同じ予算の固定評価 αβ 基準と対局し、両者の合法性と対局の完了を記録する" },
  "処理": [
    "SVM 個体と αβ 基準で往復 2 局を行う",
    "不正手 0 と手数を確かめる",
    "結果名が既知の名前であることを確かめる"
  ]
}
*/
void test_baseline_match() {
    const SvmModel model = trained_model();
    SvmEngine svm_engine(model);
    AlphaBetaBaseline baseline;
    const std::string model_id = make_svm_participant(model).id.value;
    const std::vector<LeagueEntrant> entrants{{make_svm_participant(model), &svm_engine},
                                              {make_baseline_participant(), &baseline}};
    const LeagueRun run =
        run_svm_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
        assert(game.result == "black_win" || game.result == "white_win" || game.result == "draw" ||
               game.result == "unresolved" || game.result == "replay_required");
    }
    const ParticipantSummary summary = summarize_participant(run.games, model_id);
    assert(summary.games == run.games.size());
    assert(summary.wins + summary.losses + summary.draws + summary.undecided == summary.games);
    assert(summary.illegal_moves == 0);
}

/*
{
  "責務": { "test_summary_counts_outcomes": "対局ログの集計が先後・結果・不正手を正しく数えることを確かめる（#479 の勝率・不正手の記録）" },
  "処理": [
    "勝ち・負け・引き分け・未決着・自己対局・出場しない対局を含む固定ログを作る",
    "集計結果の件数、勝率、不正手の合計を確かめる",
    "実際の league 対局の集計で、合法手違反ゼロと件数の整合を確かめる"
  ]
}
*/
void test_summary_counts_outcomes() {
    LeagueGameLog won;
    won.black_id = "a";
    won.white_id = "b";
    won.result = "black_win";
    LeagueGameLog lost = won;
    lost.black_id = "b";
    lost.white_id = "a";
    LeagueGameLog drawn = won;
    drawn.result = "draw";
    LeagueGameLog undecided = won;
    undecided.result = "unresolved";
    undecided.black_illegal = 2;
    LeagueGameLog self_play = won;
    self_play.black_id = "a";
    self_play.white_id = "a";
    self_play.black_illegal = 1;
    self_play.white_illegal = 1;
    LeagueGameLog other = won;
    other.black_id = "b";
    other.white_id = "c";
    other.result = "white_win";
    const std::vector<LeagueGameLog> games{won, lost, drawn, undecided, self_play, other};
    const ParticipantSummary summary = summarize_participant(games, "a");
    assert(summary.participant_id == "a");
    assert(summary.games == 5);
    assert(summary.wins == 1);
    assert(summary.losses == 1);
    assert(summary.draws == 1);
    assert(summary.undecided == 2);
    assert(summary.illegal_moves == 4);
    assert(summary.win_rate == 0.3);
    assert(summarize_participant({}, "a").games == 0);
    assert(summarize_participant({}, "a").win_rate == 0.0);
    expect_throws([&] { (void)summarize_participant(games, ""); });
}

} // namespace

int main() {
    test_registry_registration();
    test_league_harness();
    test_fixed_seed_league_reproducible();
    test_baseline_match();
    test_summary_counts_outcomes();
    return 0;
}
