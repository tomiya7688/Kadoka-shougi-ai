#include "kadoka/tsumeru/tsumeru_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/root_scoring.hpp"
#include "kadoka/tsumeru/search_contract.hpp"

#include <algorithm>
#include <chrono>
#include <optional>
#include <stdexcept>

namespace kadoka::tsumeru {

/* {
  "責務": { "TsumeruEngine": "設定を受け取ってエンジンを作る" },
  "引数": { "config": "設定" },
  "戻り値": { "engine": "作ったエンジン" },
  "副作用": "なし",
  "エラー": "なし"
} */
TsumeruEngine::TsumeruEngine(TsumeruEngineConfig config) : config_(std::move(config)) {}

/* {
  "責務": { "name": "エンジンの名前を返す" },
  "戻り値": { "name": "つめるやつ" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string TsumeruEngine::name() const {
    return "つめるやつ";
}

/* {
  "責務": { "search": "局面の根の合法手を走査し、最善手と停止理由を返す" },
  "処理": [
    "予算を SearchLimits から作る。時間制限は証明探索の実時間の期限にも渡す（#196）",
    "search_root を呼び、停止理由・ノード数・seed・version を info に書く",
    "最善手が無ければ先頭の合法手を返す。合法手が無ければ投了を返す"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限（node_limit・time_limit を使う）"
  },
  "戻り値": { "result": "着手・評価値・ノード数・停止理由つきの情報" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定が不正（版が空、N が 0 など）" }
} */
shogi::SearchResult TsumeruEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    SearchInput input;
    input.position = position;
    input.seed = config_.seed;
    input.version = config_.version;
    input.budget.node_limit = config_.node_limit;
    if (limits.node_limit) {
        input.budget.node_limit = std::min(config_.node_limit, *limits.node_limit);
    }
    if (limits.time_limit) {
        input.budget.time_limit = std::max(*limits.time_limit, std::chrono::milliseconds(1));
    }

    ScoringConfig scoring;
    scoring.mate_moves = config_.mate_moves;
    scoring.budget = config_.proof_budget;
    if (input.budget.time_limit) {
        // 詰み証明の中でも実時間の期限を確かめ、1手の証明が時間を超えないようにする（#196）
        scoring.budget.deadline = std::chrono::steady_clock::now() + *input.budget.time_limit;
    }
    const SearchOutput output = search_root(input, make_tsumeru_scorer(scoring, evaluator_));

    shogi::SearchResult result;
    result.nodes = output.nodes;
    result.depth = config_.mate_moves;
    result.info = "tsumeru stop=" + std::string(to_string(output.stop_reason)) +
                  " nodes=" + std::to_string(output.nodes) + " seed=" + std::to_string(output.seed) +
                  " version=" + output.version;
    if (output.best_move) {
        result.best_move = *output.best_move;
        result.score_cp = output.best_score.value_or(0);
        return result;
    }

    // 最善手が無い場合は、合法手の先頭を返す（fallback。仮 #196）。合法手が無ければ投了
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.info += " fallback=resign";
        return result;
    }
    result.best_move = legal.front();
    result.info += " fallback=first_legal";
    return result;
}

} // namespace kadoka::tsumeru
