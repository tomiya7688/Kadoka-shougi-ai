#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"

#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Engine;
using kadoka::shogi::EngineAction;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchResult;
using kadoka::shogi::runtime::MatchLimits;
using kadoka::shogi::runtime::MatchResult;
using kadoka::shogi::runtime::run_headless_match;
using kadoka::tsumeru::TsumeruEngine;
using kadoka::tsumeru::TsumeruEngineConfig;

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "FirstLegalEngine": "相手役。合法手の先頭を指すだけの Engine" },
  "処理": ["合法手を生成し、先頭を返す"],
  "フィールド": "なし",
  "補足": ["決定的なので、対局の再現性の確認に使える"]
} */
class FirstLegalEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "first-legal";
    }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        SearchResult result;
        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        if (legal.empty()) {
            result.action = EngineAction::Resign;
            return result;
        }
        result.best_move = legal.front();
        return result;
    }
};

/* {
  "責務": { "small_config": "対局テスト向けの小さな予算つき設定を作る" },
  "戻り値": { "config": "seed 固定・N=1・ノード上限 30・証明の予算 300 の設定" },
  "副作用": "なし",
  "エラー": "なし"
} */
TsumeruEngineConfig small_config() {
    TsumeruEngineConfig config;
    config.seed = 7;
    config.mate_moves = 1;
    config.node_limit = 30;
    config.proof_budget.node_limit = 300;
    return config;
}

/* {
  "責務": { "same_moves": "2つの対局の着手列が同じかを判定する" },
  "引数": { "a": "1つ目の着手列", "b": "2つ目の着手列" },
  "戻り値": { "same": "同じ列なら true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_moves(const std::vector<Move>& a, const std::vector<Move>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t index = 0; index < a.size(); ++index) {
        if (a[index].from != b[index].from || a[index].to != b[index].to || a[index].promote != b[index].promote ||
            a[index].drop_piece != b[index].drop_piece) {
            return false;
        }
    }
    return true;
}

void test_fixed_seed_match_is_legal_and_reproducible() {
    const Position start = Position::startpos();
    MatchLimits limits;
    limits.black_search.node_limit = 30;
    limits.white_search.node_limit = 30;
    limits.max_plies = 8;

    TsumeruEngine first_black(small_config());
    FirstLegalEngine white_one;
    const MatchResult one = run_headless_match(first_black, white_one, start, limits);
    require(one.black_illegal_outputs == 0, "つめるやつの着手は合法であるべき");
    require(!one.accepted_moves.empty(), "対局が1手以上進むべき");

    TsumeruEngine second_black(small_config());
    FirstLegalEngine white_two;
    const MatchResult two = run_headless_match(second_black, white_two, start, limits);
    require(same_moves(one.accepted_moves, two.accepted_moves), "同じ seed と予算なら対局は同じになるべき");
}

void test_search_reports_stop_reason_and_budget() {
    TsumeruEngine engine(small_config());
    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult budgeted = engine.search(Position::startpos(), tiny);
    require(budgeted.info.find("stop=node_budget_exhausted") != std::string::npos,
            "ノード上限での停止理由を info に出すべき");
    require(budgeted.best_move.to.valid(), "途中までの最善手を返すべき");

    SearchLimits timed;
    timed.time_limit = std::chrono::milliseconds(1);
    const SearchResult fast = engine.search(Position::startpos(), timed);
    require(!fast.info.empty(), "時間制限でも info を返すべき");
}

void test_mate_in_one_is_chosen_with_proof() {
    // 黒の合法手は30手を超えるため、全候補を走査できるように根の上限を広げる
    TsumeruEngineConfig config = small_config();
    config.node_limit = 2000;
    TsumeruEngine engine(config);
    const Position mate = Position::from_sfen("k8/8R/1G7/9/9/9/9/9/K8 b - 1");
    const SearchResult result = engine.search(mate, SearchLimits{});
    require(result.info.find("stop=found") != std::string::npos, "全候補を走査できれば found で止まるべき");
    require(kadoka::tsumeru::prove_after_move(mate, result.best_move, 1).status == kadoka::tsumeru::ProofStatus::Proved,
            "選んだ手は1手詰として証明できるべき");
}

void test_terminal_position_resigns_with_terminal_reason() {
    TsumeruEngine engine(small_config());
    const Position mated = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
    const SearchResult result = engine.search(mated, SearchLimits{});
    require(result.action == EngineAction::Resign, "合法手が無ければ投了を返すべき");
    require(result.info.find("stop=terminal") != std::string::npos, "終局の停止理由を info に出すべき");
}

} // namespace

int main() {
    test_fixed_seed_match_is_legal_and_reproducible();
    test_search_reports_stop_reason_and_budget();
    test_mate_in_one_is_chosen_with_proof();
    test_terminal_position_resigns_with_terminal_reason();
    return 0;
}
