#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/memo/archive.hpp"
#include "kadoka/memo/policy.hpp"

#include <functional>
#include <optional>

namespace kadoka::memo {

/* {"責務": "相手役。名前と版を持ち、合法手から1手を返す。実戦リーグの相手（#428）もこの口に接続する", "フィールド": {"name": "相手の名前と版", "choose": "局面・合法手・乱数から添字を返す"}} */
struct Opponent {
    std::string name;
    std::function<std::size_t(const shogi::Position&, const std::vector<shogi::Move>&, std::mt19937_64&)> choose;
};

/* {"責務": "一様ランダムの相手を作る", "戻り値": "Opponent"} */
[[nodiscard]] Opponent random_opponent();

/* {"責務": "駒得を最大化する1手読みの相手を作る", "戻り値": "Opponent"} */
[[nodiscard]] Opponent material_opponent();

/* {"責務": "共通Engineを相手役にする", "引数": {"engine": "呼び出し中ずっと有効なEngine", "limits": "探索制限"}, "戻り値": "Opponent", "エラー": {"runtime_error": "Engineが非合法手を返した"}} */
[[nodiscard]] Opponent engine_opponent(shogi::Engine& engine, shogi::SearchLimits limits);

/* {"責務": "探索の循環の設定。比較実験（ablation）は各スイッチで切り替える", "フィールド": {"initial_sfen": "開始局面", "learner": "学習側の手番", "step_budget": "環境手数の総予算", "explore_length": "1回の探索の手数", "seed": "乱数seed", "keep_archive": "falseで直近の発見以外を捨てる", "use_return": "falseで常に開始局面から探索", "novelty_only": "再訪選択を新規度だけにする", "joint": "相手役を使わず両側を探索側が決める"}} */
struct ExploreConfig {
    std::string initial_sfen = shogi::Position::startpos().to_sfen();
    shogi::Color learner = shogi::Color::Black;
    std::uint64_t step_budget = 2000;  // 仮の値 (#441)
    std::uint64_t explore_length = 12; // 仮の値 (#441)
    std::uint64_t seed = 1;
    bool keep_archive = true;
    bool use_return = true;
    bool novelty_only = false;
    bool joint = false;
};

/* {"責務": "探索の計測値", "フィールド": {"steps": "使った環境手数", "iterations": "循環回数", "discovered": "保持した記録数", "duplicates": "捨てた記録数", "return_attempts": "再訪試行", "return_successes": "再訪成功"}} */
struct ExploreStats {
    std::uint64_t steps = 0;
    std::uint64_t iterations = 0;
    std::uint64_t discovered = 0;
    std::uint64_t duplicates = 0;
    std::uint64_t return_attempts = 0;
    std::uint64_t return_successes = 0;
};

/* {"責務": "再開できる探索の状態", "フィールド": {"archive": "archive", "stats": "計測値", "random": "乱数状態"}} */
struct ExplorerState {
    MemoArchive archive;
    ExploreStats stats;
    std::mt19937_64 random;
};

/* {"責務": "開始状態を作る", "引数": {"config": "設定", "limits": "容量上限"}, "戻り値": "ExplorerState"} */
[[nodiscard]] ExplorerState make_explorer_state(const ExploreConfig& config, ArchiveLimits limits = {});

/* {"責務": "archive→return→explore→updateの循環を予算まで回す", "処理": ["再訪先を選び棋譜再生で復元して照合する", "相手役の合法応答を挟んで探索する", "各到達局面を記録する"], "引数": {"state": "更新する状態", "config": "設定", "opponent": "相手役", "max_iterations": "この呼び出しで回す最大回数"}, "副作用": {"state": "archive・計測値・乱数を更新する"}} */
void explore(ExplorerState& state, const ExploreConfig& config, const Opponent& opponent,
             std::uint64_t max_iterations = UINT64_MAX);

/* {"責務": "探索状態を既存のcheckpoint形式で保存する", "引数": {"path": "保存先", "state": "状態", "config": "設定"}, "副作用": {"path": "原子的に置き換える"}} */
void save_explorer(const std::filesystem::path& path, const ExplorerState& state, const ExploreConfig& config);

/* {"責務": "checkpointから探索状態を復元する", "引数": {"path": "保存先", "config": "保存時と同じ設定"}, "戻り値": "状態", "エラー": {"runtime_error": "破損・設定の不一致"}} */
[[nodiscard]] ExplorerState load_explorer(const std::filesystem::path& path, const ExploreConfig& config);

/* {"責務": "データ区分。経路の先頭系列が同じ記録は同じ区分になる"} */
enum class Split { train, selection, holdout };

/* {"責務": "経路系列の区分を決める", "引数": {"trajectory": "着手列"}, "戻り値": "先頭4手の要約で8:1:1に分けた区分"} */
[[nodiscard]] Split split_of(const std::vector<std::string>& trajectory);

/* {"責務": "相手1種に対する実戦到達の測定", "フィールド": {"opponent": "相手名", "attempts": "開始局面からの試行", "successes": "目標cell到達", "deviations": "相手が記録と違う手を指した試行", "recoveries": "逸脱後も到達した試行", "lower": "Wilson 95%下限", "upper": "同上限"}} */
struct ReachRate {
    std::string opponent;
    std::uint64_t attempts = 0;
    std::uint64_t successes = 0;
    std::uint64_t deviations = 0;
    std::uint64_t recoveries = 0;
    double lower = 0.0;
    double upper = 1.0;
};

/* {"責務": "snapshotを使わず開始局面から経路の目標cellへ到達できる率を相手ごとに測る", "引数": {"record": "対象経路", "learner": "学習側", "opponents": "相手一覧", "trials": "相手ごとの試行数", "random": "乱数"}, "戻り値": "相手ごとのReachRate。試行0は到達不能とせず区間[0,1]"} */
[[nodiscard]] std::vector<ReachRate> measure_reach(const CellRecord& record, shogi::Color learner,
                                                   const std::vector<Opponent>& opponents, std::uint64_t trials,
                                                   std::mt19937_64& random);

/* {"責務": "方策学習の設定", "フィールド": {"trials": "到達測定の試行数", "fine_tune_games": "自己対局fine-tuningの局数（0でbehavior cloningのみ）", "max_records": "学習に使う経路数の上限"}} */
struct RobustifyConfig {
    std::uint64_t trials = 4; // 仮の値 (#441)
    std::uint64_t fine_tune_games = 0;
    std::size_t max_records = 64; // 仮の値 (#441)
};

/* {"責務": "train区分の経路を相手分岐で試し、頑健さで重み付けした方策を学習する", "処理": ["最も弱い相手への到達率を重みにしてbehavior cloningする", "指定局数の対局で勝った手を強め負けた手を弱める"], "引数": {"archive": "archive", "learner": "学習側", "opponents": "相手一覧", "config": "設定", "random": "乱数"}, "戻り値": "固定して使う方策"} */
[[nodiscard]] MemoPolicy robustify(const MemoArchive& archive, shogi::Color learner,
                                   const std::vector<Opponent>& opponents, const RobustifyConfig& config,
                                   std::mt19937_64& random);

/* {"責務": "対局成績", "フィールド": {"wins": "勝ち", "losses": "負け", "draws": "引分（手数上限を含む）"}} */
struct MatchTally {
    std::uint64_t wins = 0;
    std::uint64_t losses = 0;
    std::uint64_t draws = 0;
};

/* {"責務": "固定方策で相手と対局する（巻戻しなし）", "引数": {"policy": "固定方策", "learner": "方策側の手番", "opponent": "相手", "games": "局数", "max_plies": "手数上限", "random": "乱数"}, "戻り値": "成績"} */
[[nodiscard]] MatchTally play_matches(const MemoPolicy& policy, shogi::Color learner, const Opponent& opponent,
                                      std::uint64_t games, std::uint64_t max_plies, std::mt19937_64& random);

/* {"責務": "比較条件1件の結果", "フィールド": {"name": "条件名", "stats": "探索の計測値", "cells": "cell数（同じ抽象化版）", "strategies": "玉と飛車の配置の組の数", "archive_bytes": "保存容量", "reach_rate": "発見経路の実戦到達率の平均", "tally": "対局成績"}} */
struct AblationResult {
    std::string name;
    ExploreStats stats;
    std::size_t cells = 0;
    std::size_t strategies = 0;
    std::size_t archive_bytes = 0;
    double reach_rate = 0.0;
    MatchTally tally;
};

/* {"責務": "full・self_play・random_search・novelty_only・no_archive・no_return・no_robustificationを同じ予算とseedで比べる", "引数": {"base": "共通の探索設定", "robust": "学習設定", "opponent": "相手", "games": "評価局数", "max_plies": "手数上限"}, "戻り値": "条件ごとの結果"} */
[[nodiscard]] std::vector<AblationResult> run_ablation(const ExploreConfig& base, const RobustifyConfig& robust,
                                                       const Opponent& opponent, std::uint64_t games,
                                                       std::uint64_t max_plies);

} // namespace kadoka::memo
