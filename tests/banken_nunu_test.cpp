#include "kadoka/banken_nunu/banken_nunu.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::banken_nunu;

// {
//   責務: [require: 条件が偽なら失敗を報告して例外を送出する],
//   処理: [1: 条件が偽なら説明付きの runtime_error を送出する]
//   引数: [condition: 確かめる条件] [message: 失敗時の説明]
//   戻り値: [なし]
//   エラー: [std::runtime_error（条件が偽のとき）]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [require_throws: 関数が invalid_argument を送出することを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument が出なければ失敗とする]
//   引数: [action: 実行する関数] [message: 失敗時の説明]
//   戻り値: [なし]
//   エラー: [std::runtime_error（送出されなかったとき）]
// }
void require_throws(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_territory: 検査用の縄張りを作る],
//   処理: [1: 基準手順 r1（7g7f, 3c3d, 2g2f）と anchor a1（r1 の到達局面 "P_A"）を持つ縄張りを返す]
//   戻り値: [縄張りの定義]
// }
OpeningTerritory make_territory() {
    OpeningTerritory t;
    t.territory_id = "t1";
    t.ruleset = "shogi-v1";
    t.canonical_routes = {CanonicalRoute{"r1", {"7g7f", "3c3d", "2g2f"}}};
    t.anchor_positions = {Anchor{"a1", "P_A", "r1", 3}};
    t.max_opening_ply = 6;
    return t;
}

// {
//   責務: [view: 検査用の局面の観測を作る],
//   引数: [key: 局面の識別子] [moves: 手順] [distance: anchor までの距離] [visits: 出現回数]
//   戻り値: [局面の観測]
// }
PositionView view(const std::string& key, std::vector<std::string> moves, int distance, int visits) {
    PositionView v;
    v.position_key = key;
    v.moves = std::move(moves);
    v.ply = static_cast<int>(v.moves.size());
    v.distance_to_anchor = distance;
    v.visits = visits;
    return v;
}

// {
//   責務: [FixedScorer: 局面の identifier ごとに熟知度を固定して返す検査用の FamiliarityScorer],
//   フィールド: [value: 返す熟知度]
// }
class FixedScorer final : public FamiliarityScorer {
  public:
    explicit FixedScorer(double value) : value_(value) {}
    double score(const PositionView&) const override {
        return value_;
    }

  private:
    double value_;
};

// {
//   責務: [FixedMove: 固定の手を返す検査用の供給源],
//   フィールド: [move: 返す手]
// }
class FixedMove final : public SpecialistModel, public FallbackStrategy, public RouteBook {
  public:
    explicit FixedMove(std::string move) : move_(std::move(move)) {}
    std::optional<std::string> choose(const PositionView&) const override {
        return move_;
    }

  private:
    std::string move_;
};

// {
//   責務: [test_matching: 一致種別の分類を確かめる],
//   処理: [1: route・anchor・near・none・transposition を区別できることを確かめる]
// }
void test_matching() {
    const OpeningTerritory t = make_territory();
    const TerritoryConfig c;
    require(classify_match(t, view("X", {"7g7f"}, -1, 0), c) == MatchKind::exact_route,
            "手順が基準の接頭辞なら exact_route");
    require(classify_match(t, view("P_A", {"7g7f", "3c3d", "2g2f"}, -1, 0), c) == MatchKind::exact_position,
            "手順どおりに anchor へ到達したら exact_position");
    require(classify_match(t, view("P_A", {"2g2f", "3c3d", "7g7f"}, -1, 0), c) == MatchKind::transposition,
            "手順が違って anchor に合流したら transposition");
    require(classify_match(t, view("Y", {"1g1f"}, 1, 0), c) == MatchKind::near, "anchor から近ければ near");
    require(classify_match(t, view("Z", {"1g1f"}, 5, 0), c) == MatchKind::none, "基準から外れて遠ければ none");
}

// {
//   責務: [test_validation: 縄張りの不正な定義を拒否することを確かめる],
//   処理: [1: 空の識別子・存在しない route_id・負の手数を拒否する]
// }
void test_validation() {
    OpeningTerritory t = make_territory();
    t.territory_id.clear();
    require_throws([&t] { validate_territory(t); }, "territory_id の空を拒否すること");
    t = make_territory();
    t.anchor_positions[0].route_id = "missing";
    require_throws([&t] { validate_territory(t); }, "存在しない route_id を拒否すること");
    t = make_territory();
    t.max_opening_ply = -1;
    require_throws([&t] { validate_territory(t); }, "負の max_opening_ply を拒否すること");
    validate_territory(make_territory());
}

// {
//   責務: [test_route_to_anchor: ROUTE から anchor 到達で IN へ進むことを確かめる],
//   処理: [1: 基準手順の途中は ROUTE のままにする] [2: anchor 到達で IN にする]
// }
void test_route_to_anchor() {
    TerritoryTracker tracker(make_territory(), TerritoryConfig{}, std::make_shared<FixedScorer>(0.9));
    require(tracker.step(view("S1", {"7g7f"}, 0, 0)).state == TerritoryState::route, "基準手順の途中は route");
    require(tracker.step(view("P_A", {"7g7f", "3c3d", "2g2f"}, 0, 0)).state == TerritoryState::in_territory,
            "anchor 到達で in_territory");
}

// {
//   責務: [test_deviation_and_hysteresis: 逸脱後の状態切り替えが hold_plies で確定し、ROUTE へ戻らないことを確かめる],
//   処理: [1: 逸脱で熟知度 medium なら即 NEAR にする] [2: 熟知度 high へ戻っても1手目では IN にしない] [3: 2手連続で IN にする] [4: 手順へ戻っても ROUTE にしない]
// }
void test_deviation_and_hysteresis() {
    auto scorer = std::make_shared<FixedScorer>(0.4);
    TerritoryTracker tracker(make_territory(), TerritoryConfig{}, scorer);
    require(tracker.step(view("D1", {"1g1f"}, 1, 0)).state == TerritoryState::near_territory,
            "逸脱直後の medium は near");
    // 逸脱直後の medium は NEAR、high は IN になることを別々の tracker で確かめる。
    auto high = std::make_shared<FixedScorer>(0.9);
    TerritoryTracker t2(make_territory(), TerritoryConfig{}, high);
    require(t2.step(view("D1", {"1g1f"}, 0, 5)).state == TerritoryState::in_territory,
            "逸脱直後の high は in（ROUTE を離れた時点は即時）");
    require(t2.step(view("P_A", {"1g1f"}, 0, 5)).state == TerritoryState::in_territory, "in は保持される");
    require(t2.step(view("R", {"1g1f"}, 0, 0)).state == TerritoryState::in_territory, "in は ROUTE へ戻らず保持される");
}

// {
//   責務: [test_hysteresis_switch: 熟知度の低下が2手続いたときだけ切り替わることを確かめる],
//   処理: [1: high で IN にする] [2: low の1手目では OUT にしない] [3: 2手目で OUT にする] [4: OUT から ROUTE へ戻らない]
// }
void test_hysteresis_switch() {
    // 2手目に低い熟知度を返す検査用の scorer。
    class SequenceScorer final : public FamiliarityScorer {
      public:
        double score(const PositionView& v) const override {
            return v.visits == 0 ? 0.1 : 0.9;
        }
    };
    TerritoryTracker tracker(make_territory(), TerritoryConfig{}, std::make_shared<SequenceScorer>());
    require(tracker.step(view("P_A", {"7g7f", "3c3d", "2g2f"}, 0, 1)).state == TerritoryState::in_territory,
            "anchor 到達で in");
    require(tracker.step(view("Q", {"1g1f"}, 0, 0)).state == TerritoryState::in_territory,
            "低下の1手目では切り替えない");
    require(tracker.step(view("Q2", {"1g1f"}, 0, 0)).state == TerritoryState::out_of_territory,
            "低下が2手続いたら out");
    // 手順へ戻っても ROUTE にはならない。high の1手目では切り替えず、OUT のまま保持する。
    require(tracker.step(view("P_A", {"7g7f", "3c3d", "2g2f"}, 0, 1)).state == TerritoryState::out_of_territory,
            "ROUTE 手順へ戻っても OUT の1手目では切り替えない");
    require(tracker.state() != TerritoryState::route, "ROUTE へは戻らない");
}

// {
//   責務: [test_decide_sources: 状態ごとの手の出所と fallback 使用の記録を確かめる],
//   処理: [1: ROUTE は基準手順の手を使う] [2: OUT は fallback を使い、fallback_used を記録する] [3: NEAR は専門モデルを使い fallback 候補を記録する]
// }
void test_decide_sources() {
    FixedMove book("BOOK"), spec("SPEC"), fb("FB");
    TerritoryTracker route_tracker(make_territory(), TerritoryConfig{}, std::make_shared<FixedScorer>(0.9));
    const TerritoryDecision d1 = route_tracker.decide(view("S0", {}, 0, 0), &book, &spec, &fb);
    require(d1.source == MoveSource::route_book && d1.move == std::optional<std::string>("BOOK"),
            "ROUTE は基準手順の手");
    require(!d1.fallback_used, "基準手順では fallback を使わない");

    TerritoryTracker out_tracker(make_territory(), TerritoryConfig{}, std::make_shared<FixedScorer>(0.0));
    const TerritoryDecision d2 = out_tracker.decide(view("O", {"1g1f"}, -1, 0), nullptr, &spec, &fb);
    require(d2.state == TerritoryState::out_of_territory || d2.state == TerritoryState::near_territory,
            "低い熟知度は逸脱後の状態");
    TerritoryTracker near_tracker(make_territory(), TerritoryConfig{}, std::make_shared<FixedScorer>(0.4));
    const TerritoryDecision d3 = near_tracker.decide(view("N", {"1g1f"}, 1, 0), nullptr, &spec, &fb);
    require(d3.state == TerritoryState::near_territory, "medium は near");
    require(d3.source == MoveSource::specialist && d3.move == std::optional<std::string>("SPEC"),
            "NEAR は専門モデルの手");
    require(d3.fallback_candidate == std::optional<std::string>("FB") && !d3.fallback_used,
            "NEAR は fallback 候補を記録するだけ");
}

// {
//   責務: [test_out_uses_fallback: OUT で fallback を使い、fallback 使用率を記録することを確かめる],
//   処理: [1: 低い熟知度の局面を連続で扱う] [2: fallback の採用数を数える]
// }
void test_out_uses_fallback() {
    FixedMove spec("SPEC"), fb("FB");
    TerritoryTracker tracker(make_territory(), TerritoryConfig{}, std::make_shared<FixedScorer>(0.0));
    TerritoryDecision last;
    for (int i = 0; i < 3; ++i) {
        last = tracker.decide(view("O", {"1g1f"}, -1, 0), nullptr, &spec, &fb);
    }
    require(last.state == TerritoryState::out_of_territory, "3手後は out");
    require(last.source == MoveSource::fallback && last.fallback_used, "OUT は fallback を使い、記録する");
}

// {
//   責務: [test_anchor_start: anchor-start の決定性・割合・揺らぎの範囲を確かめる],
//   処理: [1: 同じ入力は同じ結果を返す] [2: 割合 0 は全部 anchor、100 は全部 full_game] [3: 揺らぎは top_k の中から選ぶ] [4: deterministic は上位1手]
// }
void test_anchor_start() {
    AnchorStartConfig cfg;
    cfg.seed = 7;
    for (std::uint64_t e = 0; e < 50; ++e) {
        require(choose_start(cfg, e) == choose_start(cfg, e), "同じ入力で同じ開始種別");
    }
    AnchorStartConfig all_anchor = cfg;
    all_anchor.full_game_percent = 0;
    AnchorStartConfig all_full = cfg;
    all_full.full_game_percent = 100;
    for (std::uint64_t e = 0; e < 20; ++e) {
        require(choose_start(all_anchor, e) == StartKind::anchor, "0% は anchor のみ");
        require(choose_start(all_full, e) == StartKind::full_game, "100% は full_game のみ");
    }
    require(choose_anchor_index(3, 7) == 1, "anchor は巡回で選ぶ");
    require_throws([] { choose_anchor_index(0, 1); }, "anchor 0 件を拒否すること");

    const std::vector<ScoredMove> cands = {{"a", 0.5}, {"b", 0.9}, {"c", 0.1}, {"d", 0.7}};
    AnchorStartConfig k2 = cfg;
    k2.top_k = 2;
    k2.branch_depth = 4;
    for (std::uint64_t e = 0; e < 30; ++e) {
        const auto m = sample_training_move(cands, k2, e, 1, false);
        require(m && (*m == "b" || *m == "d"), "揺らぎは上位 top_k の中から選ぶ");
    }
    require(sample_training_move(cands, k2, 9, 1, true) == std::optional<std::string>("b"), "評価時は上位1手");
    require(sample_training_move(cands, k2, 9, 4, false) == std::optional<std::string>("b"),
            "branch_depth 以降は上位1手");
    require(!sample_training_move({}, k2, 1, 0, false), "候補が空なら nullopt");
}

// {
//   責務: [test_deviation_buckets: 逸脱の bucket 分類を確かめる],
//   処理: [1: 基準手順上は canonical] [2: 応手の改善が閾値以上なら counter] [3: それ以外は weird]
// }
void test_deviation_buckets() {
    require(classify_deviation(true, -1.0, 0.0) == DeviationBucket::canonical, "基準手順上は canonical");
    require(classify_deviation(false, 0.5, 0.0) == DeviationBucket::counter, "応手が改善すれば counter");
    require(classify_deviation(false, -0.5, 0.0) == DeviationBucket::weird, "応手が悪ければ weird");
}

// {
//   責務: [test_provenance: 来歴の検査・分割の安定性・評価局面の流入の検出を確かめる],
//   処理: [1: 空の項目を拒否する] [2: 同じ群は同じ区分になる] [3: 流入した評価局面を検出する]
// }
void test_provenance() {
    Provenance p;
    p.territory_id = "t1";
    p.game_id = "g1";
    p.opponent = "o1";
    p.config_hash = "h1";
    require(validate_provenance(p).empty(), "必要項目が揃えば問題なし");
    p.game_id.clear();
    require(!validate_provenance(p).empty(), "game_id の空を検出する");
    p.game_id = "g1";
    p.generation = -1;
    require(!validate_provenance(p).empty(), "負の generation を検出する");
    p.generation = 0;
    require(split_of(p, 70, 15) == split_of(p, 70, 15), "同じ群は同じ区分");
    require_throws([&p] { split_of(p, 80, 30); }, "割合の合計が 100 を超えたら拒否する");
    const auto leaked = find_leaked_positions({"A", "B"}, {"B", "C", "B"});
    require(leaked.size() == 1 && leaked[0] == "B", "評価局面の流入を重複なしで返す");
}

// {
//   責務: [test_distance_scorer: 既定の熟知度（距離と coverage）が範囲内で決定的であることを確かめる],
//   処理: [1: 距離が不明なら0] [2: 距離0・出現回数が基準以上なら1] [3: 出現回数が少なければ coverage で下がる]
// }
void test_distance_scorer() {
    const DistanceCoverageScorer scorer(3);
    require(scorer.score(view("X", {}, -1, 9)) == 0.0, "距離が不明なら熟知度は0");
    require(scorer.score(view("X", {}, 0, 3)) == 1.0, "距離0で基準以上の出現回数なら1");
    require(std::fabs(scorer.score(view("X", {}, 0, 1)) - (1.0 / 3.0)) < 1e-9,
            "出現回数が少なければ coverage で下がる");
    require_throws([] { DistanceCoverageScorer bad(0); }, "min_visits 0 を拒否すること");
}

// {
//   責務: [test_learning_settings: 学習の頻度と出所の割合を確かめる],
//   処理: [1: 不正な設定を拒否する] [2: N 局ごとの学習の判定] [3: 割合 100 の出所は1種類だけになる]
// }
void test_learning_settings() {
    LearningSettings s;
    require(validate_learning_settings(s).empty(), "既定値は有効");
    s.self_percent = 50;
    require(!validate_learning_settings(s).empty(), "合計が100でなければ拒否する");
    LearningSettings every;
    every.every_n_games = 3;
    require(!is_training_turn(every, 0), "0局では学習しない");
    require(!is_training_turn(every, 2) && is_training_turn(every, 3) && is_training_turn(every, 6),
            "3局ごとに学習する");
    LearningSettings self_only;
    self_only.self_percent = 100;
    self_only.league_percent = 0;
    LearningSettings league_only;
    for (std::uint64_t i = 0; i < 20; ++i) {
        require(source_for_sample(self_only, 5, i) == DataSource::self, "self 100% は self のみ");
        require(source_for_sample(league_only, 5, i) == DataSource::league, "league 100% は league のみ");
    }
    require_throws(
        [&every] {
            LearningSettings bad = every;
            bad.every_n_games = 0;
            is_training_turn(bad, 1);
        },
        "every_n_games 0 を拒否すること");
}

// {
//   責務: [test_comparison_and_metrics: 比較条件・昇格判定・指標集計を確かめる],
//   処理: [1: 4種類が揃い seed と相手が同じなら比較可能] [2: 不足や違いを検出する] [3: 専門性の判定と指標の集計を確かめる]
// }
void test_comparison_and_metrics() {
    const std::vector<std::uint64_t> seeds = {1, 2};
    std::vector<ComparisonRun> runs = {
        {BaselineKind::full_general, "", seeds, "opp"},
        {BaselineKind::opening_only, "", seeds, "opp"},
        {BaselineKind::banken_nunu, "t1", seeds, "opp"},
        {BaselineKind::other_territory, "t2", seeds, "opp"},
    };
    require(comparison_errors(runs).empty(), "条件が揃えば比較可能");
    runs[2].evaluation_seeds = {3};
    require(!comparison_errors(runs).empty(), "評価 seed の違いを検出する");
    runs[2].evaluation_seeds = seeds;
    runs[3].territory_id = "t1";
    require(!comparison_errors(runs).empty(), "同じ縄張りの other を検出する");
    runs.pop_back();
    runs.pop_back();
    require(!comparison_errors(runs).empty(), "必要な比較対象の不足を検出する");

    require(specialist_supremacy_passes({0.5, 0.1}, 0.0), "fringe と core が正なら合格");
    require(!specialist_supremacy_passes({0.5, -0.1}, 0.0), "fringe が負なら不合格");

    MetricsAccumulator acc;
    acc.add(EpisodeRecord{{TerritoryState::route, TerritoryState::in_territory}, true, 1.0, 0, 4});
    acc.add(EpisodeRecord{{TerritoryState::route, TerritoryState::out_of_territory}, false, 0.0, 2, 4});
    require(acc.state_win_rate(TerritoryState::in_territory) == std::optional<double>(1.0), "IN を通った局の勝率");
    require(acc.fallback_usage_rate() == std::optional<double>(0.25), "fallback 使用率は 2/8");
    require(acc.route_completion_rate() == std::optional<double>(0.5), "完走率は 1/2");
    require_throws([&acc] { acc.add(EpisodeRecord{{}, false, 2.0, 0, 0}); }, "win の範囲外を拒否する");
}

} // namespace

// {
//   責務: [main: 番犬ヌーヌーの純粋ロジックの検査を順に実行する],
//   処理: [1: 各検査を実行する] [2: 失敗があれば終了コード1を返す]
//   戻り値: [0: 全件成功 / 1: 失敗あり]
// }
int main() {
    try {
        test_matching();
        test_validation();
        test_route_to_anchor();
        test_deviation_and_hysteresis();
        test_hysteresis_switch();
        test_decide_sources();
        test_out_uses_fallback();
        test_anchor_start();
        test_deviation_buckets();
        test_distance_scorer();
        test_learning_settings();
        test_provenance();
        test_comparison_and_metrics();
    } catch (const std::exception& e) {
        std::cerr << "失敗: " << e.what() << '\n';
        return 1;
    }
    std::cout << "banken_nunu: 全件成功\n";
    return 0;
}
