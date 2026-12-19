#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/population/analysis_records.hpp"
#include "kadoka/population/engine.hpp"
#include "kadoka/population/learned_evaluator.hpp"
#include "kadoka/population/population.hpp"

#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::population::compute_league_metrics;
using kadoka::population::count_side_population;
using kadoka::population::GameRecord;
using kadoka::population::SakeyoiConfig;
using kadoka::population::SakeyoiEngine;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// 事前登録の値（#325）。対局の上限手数・両陣営の 1 手のノード上限・引き分けの扱いはこの値で固定する。
constexpr int kMaxPlies = 120;
constexpr int kBaselineDepth = 2;
constexpr std::int64_t kBaselineNodeLimit = 20000;
constexpr int kAheadMargin = 2;
// 実時間の A/B でノード上限を外すための値（時間の上限だけで止める。#325 仮の値）。
constexpr std::int64_t kUnlimitedNodes = std::int64_t{1} << 40;

/* {
  "責務": "Player: 対局で指す側の名前と着手の関数を保持する",
  "フィールド": {"name": "表示名と identity", "choose": "局面から着手を選ぶ関数"}
} */
struct Player {
    std::string name;
    std::function<std::optional<Move>(const Position&)> choose;
};

/* {
  "責務": "material_baseline: 通常の駒価値評価（既存の MaterialEvaluator）で指す比較の相手を作る",
  "処理": ["1: 駒価値評価と深さ2の探索を用意する", "2: 時間の上限があればノード上限を外して時間で止める（実時間の A/B）", "3: 最善手を返す関数を作る"],
  "引数": {"time_ms": "1手の時間の上限（ミリ秒）。なければノード上限で止める"},
  "戻り値": "比較の相手",
  "副作用": "なし",
  "エラー": "なし"
} */
Player material_baseline(std::optional<std::int64_t> time_ms) {
    static const MaterialEvaluator evaluator{};
    const std::string label = time_ms ? "material_d2_timed" : "material_d2";
    return Player{label, [time_ms](const Position& position) -> std::optional<Move> {
                      kadoka::alpha_beta::SearchOptions options;
                      options.max_depth = kBaselineDepth;
                      options.node_limit = time_ms ? kUnlimitedNodes : kBaselineNodeLimit;
                      options.time_limit_ms = time_ms;
                      return kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(position, options).best_move;
                  }};
}

/* {
  "責務": "sakeyoi_player: 公式AIの設定から対局の相手を作る",
  "処理": ["1: 設定の identity を名前にする", "2: 公式AIで手を選ぶ関数を作る"],
  "引数": {"config": "設定", "model": "学習型のモデル（学習型のときだけ使う）"},
  "戻り値": "対局の相手",
  "副作用": "なし",
  "エラー": "なし"
} */
Player sakeyoi_player(const std::string& label, SakeyoiConfig config,
                      const std::optional<kadoka::population::ForecastModel>& model) {
    const auto engine = std::make_shared<SakeyoiEngine>(config, model);
    return Player{label + ":" + engine->identity(),
                  [engine](const Position& position) { return engine->choose_move(position); }};
}

/* {
  "責務": "play_match_game: 1局を指し、対象の参加者の視点で対局記録を作る",
  "処理": ["1: 指定した陣営で対局する", "2: 手ごとに個体数の差（対象の視点）を記録する", "3: 手が無い側の負け、上限到達は駒価値の差で判定する"],
  "引数": {"subject": "対象の相手", "opponent": "比較の相手", "subject_is_black": "対象が先手か"},
  "戻り値": "対局記録",
  "副作用": "なし",
  "エラー": "着手が合法でなければ例外（choose_move は合法手を返す）"
} */
GameRecord play_match_game(const Player& subject, const Player& opponent, bool subject_is_black) {
    const Color subject_color = subject_is_black ? Color::Black : Color::White;
    Position position = Position::startpos();
    GameRecord record;
    record.participant = subject.name;
    record.opponent = opponent.name;
    double advantage_sum = 0.0;
    int plies = 0;
    int last_advantage = 0;
    int outcome = 0;
    bool decided = false;
    while (plies < kMaxPlies) {
        const Color mover = position.side_to_move();
        const Player& side = mover == subject_color ? subject : opponent;
        const auto legal = kadoka::shogi::generate_legal_moves(position);
        if (legal.empty()) {
            outcome = mover == subject_color ? -1 : 1;
            decided = true;
            break;
        }
        const auto move = side.choose(position);
        if (!move)
            break;
        // 手を指す前の局面で記録する（指した手数と、対象の手番数を一致させる）
        if (mover == subject_color) {
            const int advantage = count_side_population(position, mover).total -
                                  count_side_population(position, kadoka::shogi::opposite(mover)).total;
            advantage_sum += advantage;
            last_advantage = advantage;
            if (advantage >= kAheadMargin)
                record.ever_ahead = true;
        }
        position = position.after_move(*move);
        ++plies;
    }
    if (!decided) {
        const int material = MaterialEvaluator{}.evaluate(position);
        const int subject_material = subject_color == position.side_to_move() ? material : -material;
        outcome = subject_material > 0 ? 1 : (subject_material < 0 ? -1 : 0);
    }
    record.outcome = outcome;
    // 平均は対象の手番数で割る（先手は (plies+1)/2、後手は plies/2）。手番が無ければ 0
    const int subject_turns = kadoka::population::subject_turn_count(plies, subject_is_black);
    record.average_advantage = subject_turns > 0 ? advantage_sum / static_cast<double>(subject_turns) : 0.0;
    record.last_advantage = last_advantage;
    return record;
}

} // namespace

/* {
  "責務": "main: 公式AIの変種と比較の相手（駒価値の深さ2）を、色を入れ替えて対局させ、指標を出す",
  "処理": ["1: 局数（既定 20）、学習型のモデル（任意）、--time-ms（任意、実時間の A/B）を読む", "2: 変種ごとに局数だけ対局する（先後を交互にする）。--time-ms のときは調整した時間方針の変種だけを測る", "3: 指標（勝率・先行からの勝ち転換・先行しての敗北）を表示する"],
  "引数": {"argv[1]": "変種ごとの局数", "argv[2]": "学習型のモデルのファイル（任意、--で始まらない場合）", "--time-ms T": "1手の時間の上限（ミリ秒、任意）"},
  "戻り値": "0 で成功",
  "副作用": "標準出力へ結果を書く",
  "エラー": "モデルの読み込みに失敗すれば例外を捕捉して 1"
} */
int main(int argc, char** argv) {
    try {
        const int games = argc > 1 ? std::atoi(argv[1]) : 20;
        std::optional<std::int64_t> time_ms;
        std::optional<std::string> model_path;
        bool only_learned = false;
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--time-ms" && i + 1 < argc)
                time_ms = std::atoll(argv[++i]);
            else if (arg == "--only-learned")
                only_learned = true;
            else if (!arg.starts_with("--"))
                model_path = arg;
        }
        std::optional<kadoka::population::ForecastModel> model;
        if (model_path)
            model = kadoka::population::ForecastModel::load(*model_path);

        std::vector<std::pair<std::string, SakeyoiConfig>> variants;
        if (time_ms) {
            // 実時間の A/B: 調整した時間方針（段階ごとの時間と適応リスク）の変種だけを測る。
            SakeyoiConfig timed;
            timed.search = kadoka::population::SearchKind::Pvs;
            timed.base_depth = 3;
            timed.risk = kadoka::population::RiskMode::Adaptive;
            timed.node_limit = kUnlimitedNodes;
            timed.time_budget_ms = time_ms;
            variants.push_back({"timed_adaptive_pvs_d3", timed});
        }
        SakeyoiConfig greedy;
        greedy.search = kadoka::population::SearchKind::PureCountGreedy;
        greedy.base_depth = 1;
        greedy.phase_depth = false;
        const bool standard = !time_ms && !only_learned;
        if (standard)
            variants.push_back({"greedy", greedy});
        SakeyoiConfig ab;
        ab.search = kadoka::population::SearchKind::AlphaBeta;
        ab.base_depth = 2;
        ab.node_limit = 20000;
        if (standard)
            variants.push_back({"ab_d2", ab});
        SakeyoiConfig pvs;
        pvs.search = kadoka::population::SearchKind::Pvs;
        pvs.base_depth = 3;
        pvs.node_limit = 20000;
        if (standard)
            variants.push_back({"pvs_d3", pvs});
        SakeyoiConfig adaptive = pvs;
        adaptive.risk = kadoka::population::RiskMode::Adaptive;
        if (standard)
            variants.push_back({"adaptive_pvs_d3", adaptive});
        if (model && !time_ms) {
            SakeyoiConfig learned = pvs;
            learned.base_depth = 2;
            learned.evaluator = kadoka::population::EvaluatorKind::Learned;
            variants.push_back({"learned_pvs_d2", learned});
        }

        const Player baseline = material_baseline(time_ms);
        for (const auto& [label, config] : variants) {
            const Player subject = sakeyoi_player(label, config, model);
            std::vector<GameRecord> records;
            for (int game = 0; game < games; ++game)
                records.push_back(play_match_game(subject, baseline, game % 2 == 0));
            const auto metrics = compute_league_metrics(records);
            std::cout << label << " games=" << metrics.games << " wins=" << metrics.wins << " draws=" << metrics.draws
                      << " losses=" << metrics.losses << " win_rate=" << metrics.win_rate
                      << " avg_advantage=" << metrics.average_advantage << " ahead_games=" << metrics.ahead_games
                      << " lost_while_ahead=" << metrics.lost_while_ahead
                      << " lead_conversion=" << (metrics.lead_conversion ? *metrics.lead_conversion : -1.0) << '\n';
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
