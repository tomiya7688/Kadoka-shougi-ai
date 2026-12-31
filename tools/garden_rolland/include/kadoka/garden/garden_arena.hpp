#pragma once

#include "kadoka/garden/garden_analysis.hpp"
#include "kadoka/garden/garden_engine.hpp"

namespace kadoka::shogi::garden {

/* {"責務": {"OpponentPolicyEngine": "anti-specialist population の相手を、合法手の選び方の方針として実装する"}, "処理": ["終端は指さない", "方針に合う手を選び、無ければ駒得と USI 順で選ぶ"], "補足": ["SameSpecialist は GardenRollandEngine、強い汎用・外部 Engine は呼び出し側が渡す（未接続）"]} */
class OpponentPolicyEngine final : public Engine {
  public:
    /* {"責務": {"OpponentPolicyEngine": "方針を受けて作る"}, "引数": {"kind": "相手の種類", "seed": "新手生成の乱数の種", "book": "定跡から外す相手と新手生成が避ける定跡"}} */
    explicit OpponentPolicyEngine(OpponentKind kind, std::uint64_t seed = 0,
                                  std::shared_ptr<const TheoryBook> book = nullptr);
    /* {"責務": {"name": "相手の種類の名前を返す"}, "戻り値": "名前"} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": {"search": "方針に沿う合法手を返す"}, "引数": {"position": "局面", "limits": "1 手先なので未使用"}, "戻り値": "探索結果"} */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    OpponentKind kind_;
    std::uint64_t seed_;
    std::shared_ptr<const TheoryBook> book_;
};

/* {"責務": {"make_opponent": "相手の種類から Engine を作る"}, "引数": {"kind": "種類", "seed": "種", "book": "定跡"}, "戻り値": "Engine。外部の実体が要る 2 種（強い汎用・外部）は nullptr"} */
[[nodiscard]] std::unique_ptr<Engine> make_opponent(OpponentKind kind, std::uint64_t seed = 0,
                                                    std::shared_ptr<const TheoryBook> book = nullptr);

/* {"責務": {"MatchRecord": "1 局の結果"}, "フィールド": {"winner": "勝者。引き分けは空", "plies": "指した手数", "illegal_loser": "非合法手を返して負けた側"}} */
struct MatchRecord {
    std::optional<Color> winner{};
    std::size_t plies{0};
    std::optional<Color> illegal_loser{};
};

/* {"責務": {"play_match": "Core の合法手・終局・千日手で 1 局を指す"}, "処理": ["非合法手と投了は指した側の負け", "max_plies に達したら引き分け"], "引数": {"black": "先手", "white": "後手", "start": "開始局面", "max_plies": "手数の上限", "limits": "両者同じ探索の上限"}, "戻り値": "結果"} */
[[nodiscard]] MatchRecord play_match(Engine& black, Engine& white, const Position& start, std::size_t max_plies,
                                     const SearchLimits& limits);

/* {"責務": {"Tally": "候補側から見た勝敗"}, "フィールド": {"wins": "勝ち", "losses": "負け", "draws": "引き分け", "tactical_failures": "非合法手の数"}} */
struct Tally {
    std::uint64_t wins{0};
    std::uint64_t losses{0};
    std::uint64_t draws{0};
    std::uint64_t tactical_failures{0};
};

/* {"責務": {"elo_from_tally": "勝敗の得点率から Elo の差を求める"}, "処理": ["得点率は端の半局分で切り詰める。対局が無ければ 0"], "引数": {"tally": "勝敗"}, "戻り値": "Elo の差"} */
[[nodiscard]] double elo_from_tally(const Tally& tally);

/* {"責務": {"run_series": "各開始局面を先後を入れ替えて 2 局ずつ指す。同一の開始局面は 1 回だけ使う"}, "引数": {"candidate": "候補", "opponent": "相手", "starts": "開始局面", "max_plies": "手数の上限", "limits": "両者同じ上限"}, "戻り値": "候補側の勝敗"} */
[[nodiscard]] Tally run_series(Engine& candidate, Engine& opponent, const std::vector<Position>& starts,
                               std::size_t max_plies, const SearchLimits& limits);

/* {"責務": {"BenchmarkReport": "same-base benchmark と昇格判定の結果"}, "フィールド": {"head_to_head": "専門対汎用の勝敗", "delta": "Specialist Elo Delta", "population": "相手の種類ごとの専門の勝敗", "starts_used": "使った領域内の開始局面の数", "starts_rejected": "領域外で除いた数", "promoted": "昇格条件を満たす"}} */
struct BenchmarkReport {
    Tally head_to_head{};
    double delta{0.0};
    std::map<OpponentKind, Tally> population;
    std::size_t starts_used{0};
    std::size_t starts_rejected{0};
    bool promoted{false};
};

/* {"責務": {"run_same_base_benchmark": "同じ評価の土台を持つ汎用（全機能を切った Engine）と専門を領域内の局面で比べる"}, "処理": ["領域外の開始局面を除く", "専門と汎用を先後入れ替えで対局し、Elo の差を求める", "population を順に専門と対局させる", "差が正、対局数が min_games 以上、専門の非合法手が 0 なら昇格"], "引数": {"config": "専門の設定", "book": "定跡", "starts": "開始局面", "population": "対局させる相手の種類", "max_plies": "手数の上限", "min_games": "必要な対局数", "limits": "両者同じ上限"}, "戻り値": "報告"} */
[[nodiscard]] BenchmarkReport run_same_base_benchmark(const GardenEngineConfig& config,
                                                      std::shared_ptr<const TheoryBook> book,
                                                      const std::vector<Position>& starts,
                                                      const std::vector<OpponentKind>& population,
                                                      std::size_t max_plies, std::uint64_t min_games,
                                                      const SearchLimits& limits = {});

/* {"責務": {"garden_detail_json": "#323 の詳細表示の項目を JSON にする。GUI への接続は #323 側（未接続）"}, "引数": {"position": "局面", "history": "履歴", "book": "定跡（nullptr 可）", "observation": "相手の観測値", "benchmark": "測定結果（未測定は nullptr で null を出す）"}, "戻り値": "JSON の文字列"} */
[[nodiscard]] std::string garden_detail_json(const Position& position, std::span<const Position> history,
                                             const TheoryBook* book, const PreparationObservation& observation = {},
                                             const BenchmarkReport* benchmark = nullptr);

/* {"責務": {"ExpertOpinion": "#16 の Merry Slime が参照する専門家の意見。#16 側の接続は未接続"}, "フィールド": {"expert_id": "garden_rolland", "territory_confidence": "領域の信頼度", "prefer_over_general": "信頼度が優先の閾値以上", "move_usi": "推薦手（指せなければ空）", "state": "局面の段階"}} */
struct ExpertOpinion {
    std::string expert_id;
    double territory_confidence{0.0};
    bool prefer_over_general{false};
    std::string move_usi;
    GardenState state{GardenState::Outside};
};

/* {"責務": {"expert_opinion": "局面の意見を作る"}, "引数": {"engine": "専門の Engine", "position": "局面", "prefer_threshold": "汎用より優先する信頼度（#349 の既定値）"}, "戻り値": "意見"} */
[[nodiscard]] ExpertOpinion expert_opinion(GardenRollandEngine& engine, const Position& position,
                                           double prefer_threshold = 0.7);

} /* namespace kadoka::shogi::garden */
