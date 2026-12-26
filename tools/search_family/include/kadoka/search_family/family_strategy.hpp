#pragma once

/* {
  "責務": {"family_strategy": "探索ファミリを ai_technique の StrategyLike として包み、共通の停止条件で反復させる"},
  "依存": ["kadoka/ai_technique/contract.hpp", "kadoka/search_family/search_family.hpp"]
}
*/

#include "kadoka/ai_technique/contract.hpp"
#include "kadoka/search_family/search_family.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::search_family {

/* {
  "責務": {"IterationOutcome": "探索の1反復の結果（最善手・評価・信頼度・使ったノード数・到達深さ）を表す"},
  "フィールド": {
    "best": "この反復での最善手。legal_moves の要素である",
    "score": "最善手の評価。有限値",
    "confidence": "この反復での信頼度。0以上1以下の有限値",
    "nodes": "この反復で使ったノード数。1以上",
    "depth": "この反復で到達した深さ",
    "info": "診断の短い説明"
  },
  "補足": ["ファミリ固有の中身（αβ の窓、MCTS の展開、chance node の期待値）は反復関数の中に残す（設計書 SEARCH_FAMILY_V1）"]
}
*/
template <class Move> struct IterationOutcome {
    Move best{};
    double score{0.0};
    double confidence{0.0};
    std::uint64_t nodes{0};
    unsigned depth{0};
    std::string info{};
};

/* {
  "責務": {"IterationFunction": "1反復分の探索を行う関数の型"},
  "引数": {
    "request": "1手の決定の入力（局面と合法手）",
    "iteration": "0 から始まる反復番号",
    "remaining_nodes": "この反復で使ってよい残りのノード数。1以上"
  },
  "戻り値": {"outcome": "この反復の結果"},
  "補足": ["remaining_nodes を超えて使わないことは反復関数の責任。FamilyStrategy は超過を検出して拒否する"]
}
*/
template <class State, class Move>
using IterationFunction = std::function<IterationOutcome<Move>(
    const ai_technique::DecisionRequest<State, Move>& request, std::uint64_t iteration, std::uint64_t remaining_nodes)>;

/* {
  "責務": {"FamilyStrategy": "探索ファミリの反復関数を、共通設定と停止条件で回す Strategy を表す"},
  "処理": [
    "コンストラクタで識別子・設定・反復関数を検査して保持する",
    "decide で要求の制限（node_limit・depth_limit）を設定に取り込み、run_until_stop で反復する",
    "最後の反復の最善手を Decision として返す"
  ],
  "フィールド": {
    "name_": "family_technique_id が作った識別子",
    "config_": "探索ファミリの共通設定（計算予算・停止条件）",
    "iterate_": "1反復分の探索を行う関数"
  },
  "エラー": {
    "invalid_argument": "設定が不正、min_confidence が 0、反復関数が空、版の形式が不正、time_limit が 1ms 未満、合法手が空、反復が0ノードを使う",
    "logic_error": "反復の最善手が合法手に無い、残りノード数を超えた、評価が有限でない"
  },
  "補足": [
    "time_limit は反復の境界で時計を読んで判定する。反復の途中では止まらない（#210）",
    "予算は反復の前に判定するため、反復関数が remaining_nodes を守れば総ノード数は max_nodes を超えない"
  ]
}
*/
template <class State, class Move>
    requires std::equality_comparable<Move>
class FamilyStrategy {
  public:
    using Request = ai_technique::DecisionRequest<State, Move>;
    using Iteration = IterationFunction<State, Move>;

    /* {
      "責務": {"FamilyStrategy": "探索ファミリの Strategy を作る"},
      "処理": ["1: 版から識別子を作る", "2: 設定を検査し、min_confidence が 0 でないことを確かめる", "3: 反復関数が空でないことを確かめる"],
      "引数": {"family": "探索ファミリ", "config": "共通設定", "version": "手法の版", "iterate": "1反復分の探索を行う関数"},
      "戻り値": {},
      "副作用": "なし",
      "エラー": {"invalid_argument": "設定・版・反復関数が不正"},
      "補足": ["min_confidence が 0 だと最初の反復の前に止まるため拒否する"]
    }
    */
    FamilyStrategy(const SearchFamily family, const FamilyConfig& config, const std::string_view version,
                   Iteration iterate)
        : name_(family_technique_id(family, version)), config_(config), iterate_(std::move(iterate)) {
        if (config_.family != family)
            throw std::invalid_argument("config.family must match the family argument");
        validate_config(config_);
        if (config_.min_confidence.has_value() && *config_.min_confidence <= 0.0)
            throw std::invalid_argument("min_confidence must be greater than 0");
        if (!iterate_)
            throw std::invalid_argument("iterate must be callable");
    }

    /* {
      "責務": {"name": "Strategy の識別子（family.technique@version）を返す"},
      "処理": ["1: 構築時に作った識別子を返す"],
      "引数": {},
      "戻り値": {"name": "例: search.alpha_beta@1"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] std::string name() const {
        return name_;
    }

    /* {
      "責務": {"decide": "合法手の中から1手を、共通の停止条件で反復して決める"},
      "処理": [
        "1: 合法手が空でないことを確かめる",
        "2: node_limit・depth_limit・time_limit を設定に取り込み、検査する（time_limit は max_time の上限になる）",
        "3: 開始時刻を記録し、run_until_stop で反復する。各反復の後に経過時間を計測して Progress に入れる",
        "4: 最後の反復の最善手と累計値を Decision にする"
      ],
      "引数": {"request": "1手の決定の入力"},
      "戻り値": {"decision": "最後の反復の最善手と、累計のノード数・深さ・信頼度"},
      "副作用": "反復関数を停止条件に達するまで呼び出す。時計（steady_clock）を読む",
      "エラー": {"invalid_argument": "合法手が空、time_limit が 1ms 未満、設定や反復結果が不正", "logic_error": "反復結果が合法手外・残り予算超過・評価が有限でない"},
      "補足": ["info には探索ファミリと停止理由を入れる", "経過時間は反復の境界でのみ計測するため、時間の上限は反復1回分だけ超えうる"]
    }
    */
    [[nodiscard]] ai_technique::Decision<Move> decide(const Request& request) {
        if (request.legal_moves.empty())
            throw std::invalid_argument("legal_moves must not be empty");

        FamilyConfig effective = config_;
        if (request.limits.node_limit.has_value())
            effective.max_nodes = std::min(effective.max_nodes, *request.limits.node_limit);
        if (request.limits.depth_limit.has_value()) {
            const unsigned limit = *request.limits.depth_limit;
            effective.max_depth = effective.max_depth.has_value() ? std::min(*effective.max_depth, limit) : limit;
        }
        if (request.limits.time_limit.has_value()) {
            const std::chrono::milliseconds limit = *request.limits.time_limit;
            effective.max_time = effective.max_time.has_value() ? std::min(*effective.max_time, limit) : limit;
        }
        validate_config(effective);

        /* 経過時間は decide の開始から測る。steady_clock は単調増加のため、経過時間は減らない */
        const auto started = std::chrono::steady_clock::now();
        std::optional<IterationOutcome<Move>> last;
        std::uint64_t total_nodes = 0;
        unsigned max_depth = 0;
        double confidence = 0.0;

        const StepFunction step = [&](const std::uint64_t iteration) -> Progress {
            /* run_until_stop は予算未満のときだけ呼ぶため、残りは正の値になる */
            const std::uint64_t remaining = effective.max_nodes - total_nodes;
            IterationOutcome<Move> outcome = iterate_(request, iteration, remaining);
            if (outcome.nodes == 0)
                throw std::invalid_argument("iteration must use at least one node");
            if (outcome.nodes > remaining)
                throw std::logic_error("iteration exceeded the remaining node budget");
            if (!std::isfinite(outcome.score))
                throw std::logic_error("score must be finite");
            if (std::find(request.legal_moves.begin(), request.legal_moves.end(), outcome.best) ==
                request.legal_moves.end())
                throw std::logic_error("best move must be one of legal_moves");
            total_nodes += outcome.nodes;
            max_depth = std::max(max_depth, outcome.depth);
            confidence = outcome.confidence;
            last = std::move(outcome);
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
            return Progress{total_nodes, max_depth, confidence, elapsed};
        };

        const StopResult result = run_until_stop(effective, step);
        if (!last.has_value())
            throw std::logic_error("no iteration ran");

        ai_technique::Decision<Move> decision;
        decision.move = last->best;
        decision.score = last->score;
        decision.confidence = confidence;
        decision.nodes = total_nodes;
        decision.depth = max_depth;
        decision.info = family_name(config_.family) + ": stop=" + stop_reason_name(result.reason);
        if (!last->info.empty())
            decision.info += " " + last->info;
        return decision;
    }

  private:
    std::string name_;
    FamilyConfig config_;
    Iteration iterate_;
};

} // namespace kadoka::search_family
