#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/full_engine/full_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveEvaluator;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move::RuleBasedBadMoveEvaluator;
using kadoka::full_engine::DecisionStatus;
using kadoka::full_engine::FullEngine;
using kadoka::full_engine::FullEngineConfig;
using kadoka::full_engine::FullEngineDecision;
using kadoka::full_engine::SearchBudget;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

/*
{
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "1: 条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "副作用": [
    "なし"
  ],
  "エラー": {
    "期待条件が偽ならruntime_error": ""
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "index_of": "合法手の列の中での指し手の位置を返す"
  },
  "処理": [
    "1: 先頭から同じ着手を探す"
  ],
  "引数": {
    "legal": "合法手の列",
    "move": "探す指し手"
  },
  "戻り値": {
    "index": "見つかった位置。無ければ列の件数"
  },
  "副作用": [
    "なし"
  ],
  "エラー": {
    "なし": ""
  }
}
*/
std::size_t index_of(const std::vector<Move>& legal, const Move& move) {
    for (std::size_t i = 0; i < legal.size(); ++i) {
        if (kadoka::bad_move::same_move(legal[i], move))
            return i;
    }
    return legal.size();
}

/*
{
  "責務": {
    "TableEvaluator": "指し手ごとの評価を表で与える試験用の悪手評価器"
  },
  "処理": [
    "1: 評価の対象の手ごとに表の値を返す",
    "2: 評価した件数を数える"
  ],
  "フィールド": {
    "table_": "指し手から評価を返す関数",
    "calls_": "評価した手の件数"
  }
}
*/
class TableEvaluator final : public BadMoveEvaluator {
  public:
    /*
{
  "責務": {
    "TableEvaluator": "評価の表と件数の計数先を指定して作る"
  },
  "処理": [
    "1: 表と計数先を保持する"
  ],
  "引数": {
    "table": "指し手から評価を返す関数",
    "calls": "評価した手の件数の計数先"
  },
  "戻り値": {
    "evaluator": "作った評価器"
  },
  "副作用": [
    "なし"
  ],
  "エラー": {
    "なし": ""
  }
}
*/
    TableEvaluator(std::function<BadMoveScore(const Move&)> table, std::shared_ptr<int> calls)
        : table_(std::move(table)), calls_(std::move(calls)) {}

    /*
{
  "責務": {
    "name": "評価器の表示名を返す"
  },
  "戻り値": {
    "name": "試験用の名前"
  },
  "副作用": [
    "なし"
  ],
  "エラー": {
    "なし": ""
  }
}
*/
    [[nodiscard]] std::string_view name() const noexcept override {
        return "table_test";
    }

    /*
{
  "責務": {
    "evaluate": "入力の各手を表から評価する"
  },
  "処理": [
    "1: 入力順に表の値を並べる",
    "2: 評価件数を加える"
  ],
  "引数": {
    "position": "局面（使わない）",
    "legal_moves": "評価対象の手"
  },
  "戻り値": {
    "evaluation": "入力と同じ順序の評価"
  },
  "副作用": [
    "計数先を増やす"
  ],
  "エラー": {
    "なし": ""
  }
}
*/
    [[nodiscard]] BadMoveEvaluation evaluate(const Position& position,
                                             std::span<const Move> legal_moves) const override {
        static_cast<void>(position);
        BadMoveEvaluation out{};
        for (const Move& move : legal_moves) {
            ++*calls_;
            out.moves.push_back(table_(move));
        }
        return out;
    }

  private:
    std::function<BadMoveScore(const Move&)> table_;
    std::shared_ptr<int> calls_;
};

/*
{
  "責務": {
    "make_score": "指定の評価値を持つ悪手評価を作る"
  },
  "処理": [
    "1: 手と値を組にする"
  ],
  "引数": {
    "move": "評価する手",
    "badness": "悪さ",
    "risk": "危険度（未計算ならnullopt）",
    "confidence": "信頼度"
  },
  "戻り値": {
    "score": "作った評価"
  },
  "副作用": [
    "なし"
  ],
  "エラー": {
    "なし": ""
  }
}
*/
BadMoveScore make_score(const Move& move, const double badness, std::optional<double> risk = std::nullopt,
                        const double confidence = 1.0) {
    BadMoveScore score{};
    score.move = move;
    score.badness = badness;
    score.risk = risk;
    score.confidence = confidence;
    return score;
}

/*
{
  "責務": {
    "make_engine": "評価の表と設定から Full Engine を作る"
  },
  "処理": [
    "1: 表の評価器を所有させて設定でエンジンを作る"
  ],
  "引数": {
    "table": "指し手から評価を返す関数",
    "config": "設定",
    "calls": "件数の計数先"
  },
  "戻り値": {
    "engine": "作ったエンジン"
  },
  "副作用": [
    "なし"
  ],
  "エラー": {
    "設定が不正なら invalid_argument": ""
  }
}
*/
FullEngine make_engine(std::function<BadMoveScore(const Move&)> table, const FullEngineConfig& config,
                       const std::shared_ptr<int>& calls) {
    return FullEngine(std::make_unique<TableEvaluator>(std::move(table), calls), config);
}

/*
{
  "責務": {
    "test_config_validation": "不正な設定と空の評価器を拒否することを検証する"
  },
  "処理": [
    "1: 空の評価器を拒否する",
    "2: 範囲外・非有限の閾値・重みを拒否する",
    "3: badness の重みが0なら拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [
    "なし"
  ],
  "エラー": {
    "期待と違えば runtime_error": ""
  }
}
*/
void test_config_validation() {
    const std::shared_ptr<int> calls = std::make_shared<int>(0);
    bool threw = false;
    try {
        static_cast<void>(FullEngine(nullptr, FullEngineConfig{}));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "空の評価器は拒否されるべきです");

    const auto rejected = [&calls](const FullEngineConfig& config) {
        try {
            make_engine([](const Move&) { return BadMoveScore{}; }, config, calls);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    FullEngineConfig config{};
    config.unsafe_threshold = 1.5;
    require(rejected(config), "閾値が1を超える設定は拒否されるべきです");
    config = FullEngineConfig{};
    config.min_confidence = std::numeric_limits<double>::quiet_NaN();
    require(rejected(config), "非有限の信頼度下限は拒否されるべきです");
    config = FullEngineConfig{};
    config.badness_weight = 0.0;
    require(rejected(config), "badness の重みが0の設定は拒否されるべきです");
    config = FullEngineConfig{};
    config.risk_weight = -1.0;
    require(rejected(config), "負の重みは拒否されるべきです");
}

/*
{
  "責務": {
    "test_safe_selection": "閾値未満の手の中で最小の危険度を選び、結果の状態と件数を検証する"
  },
  "処理": [
    "1: 1手だけ低い危険度の局面で、その手を kSafe で選ぶ",
    "2: 全手が閾値以上なら最小の手を kLeastBad で選ぶ",
    "3: 同点は合法手の順で先を選ぶ"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [
    "なし"
  ],
  "エラー": {
    "期待と違えば runtime_error": ""
  }
}
*/
void test_safe_selection() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(legal.size() > 5, "startpos の合法手は5件より多いはずです");
    const SearchBudget budget(legal.size());

    {
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine =
            make_engine([&legal](const Move& move) { return make_score(move, index_of(legal, move) == 3 ? 0.1 : 0.9); },
                        FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, budget);
        require(decision.status == DecisionStatus::kSafe, "低危険の手があれば kSafe のはずです");
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[3]),
                "危険度最小の手 legal[3] を選ぶはずです");
        require(decision.evaluated_count == legal.size(), "全手を評価するはずです");
        require(*calls == static_cast<int>(legal.size()), "評価器は合法手ごとに1回ずつ呼ばれるはずです");
        require(!decision.budget_exhausted, "予算切れではないはずです");
        require(decision.danger.has_value() && *decision.danger == 0.1, "選んだ手の危険度は 0.1 のはずです");
    }
    {
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine = make_engine(
            [&legal](const Move& move) {
                return make_score(move, 0.6 + 0.001 * static_cast<double>(index_of(legal, move)));
            },
            FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, budget);
        require(decision.status == DecisionStatus::kLeastBad, "全手が危険なら kLeastBad のはずです");
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[0]),
                "全手危険では最小の危険度の legal[0] を返すはずです");
    }
    {
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine =
            make_engine([](const Move& move) { return make_score(move, 0.2); }, FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, budget);
        require(decision.status == DecisionStatus::kSafe, "同点でも閾値未満なら kSafe のはずです");
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[0]),
                "同点は合法手の順で先の legal[0] を選ぶはずです");
    }
}

/*
{
  "責務": {
    "test_confidence_and_fusion": "信頼度の下限と risk の統合・重み0の扱いを検証する"
  },
  "処理": [
    "1: 信頼度が下限未満の手を選ばない",
    "2: risk を統合危険度に加えて閾値と比べる",
    "3: risk の重みが0なら risk を無視する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [
    "なし"
  ],
  "エラー": {
    "期待と違えば runtime_error": ""
  }
}
*/
void test_confidence_and_fusion() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const SearchBudget budget(legal.size());

    {
        FullEngineConfig config{};
        config.min_confidence = 0.5;
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine = make_engine(
            [&legal](const Move& move) {
                const std::size_t index = index_of(legal, move);
                return make_score(move, index == 0 ? 0.0 : 0.3, std::nullopt, index == 0 ? 0.0 : 1.0);
            },
            config, calls);
        const FullEngineDecision decision = engine.decide(position, budget);
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[1]),
                "信頼度が下限未満の legal[0] は選ばれないはずです");
        require(decision.status == DecisionStatus::kSafe, "有効な安全手が残るなら kSafe のはずです");
    }
    {
        // legal[0] は badness 0.2 だが risk 0.9 で統合危険度 0.55 となり閾値 0.5 以上。
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine = make_engine(
            [&legal](const Move& move) {
                const std::size_t index = index_of(legal, move);
                return make_score(move, index == 0 ? 0.2 : 0.4, index == 0 ? std::optional<double>(0.9) : std::nullopt);
            },
            FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, budget);
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[1]),
                "risk を統合した legal[0] は危険とみなされ、legal[1] を選ぶはずです");
        require(decision.danger.has_value() && *decision.danger == 0.4, "選んだ手の統合危険度は 0.4 のはずです");
    }
    {
        // risk の重みを0にすると legal[0] は badness 0.2 のみで安全になる。
        FullEngineConfig config{};
        config.risk_weight = 0.0;
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine = make_engine(
            [&legal](const Move& move) {
                const std::size_t index = index_of(legal, move);
                return make_score(move, index == 0 ? 0.2 : 0.4, index == 0 ? std::optional<double>(0.9) : std::nullopt);
            },
            config, calls);
        const FullEngineDecision decision = engine.decide(position, budget);
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[0]),
                "risk の重みが0なら legal[0] を選ぶはずです");
    }
}

/*
{
  "責務": {
    "test_budget": "評価数の上限と中断判定の扱いを検証する"
  },
  "処理": [
    "1: 上限で打ち切ると、打ち切り後の安全な手は選ばれない",
    "2: 中断判定が真になった時点で評価を止める",
    "3: 上限0なら評価せず先頭の合法手を返す"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [
    "なし"
  ],
  "エラー": {
    "期待と違えば runtime_error": ""
  }
}
*/
void test_budget() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const auto table = [&legal](const Move& move) { return make_score(move, index_of(legal, move) == 5 ? 0.1 : 0.9); };
    {
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine = make_engine(table, FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, SearchBudget(3));
        require(decision.evaluated_count == 3, "上限3なら3手だけ評価するはずです");
        require(decision.budget_exhausted, "上限で打ち切ったことを記録するはずです");
        require(decision.status == DecisionStatus::kLeastBad, "打ち切り後の安全手は選ばないはずです");
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[0]),
                "打ち切った範囲の最小危険の legal[0] を選ぶはずです");
    }
    {
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine = make_engine(table, FullEngineConfig{}, calls);
        int checks = 0;
        const SearchBudget budget(legal.size(), [&checks]() {
            ++checks;
            return checks > 2;
        });
        const FullEngineDecision decision = engine.decide(position, budget);
        require(decision.evaluated_count == 2, "中断判定が真になるまでの2手だけ評価するはずです");
        require(decision.budget_exhausted, "中断で打ち切ったことを記録するはずです");
        require(*calls == 2, "評価器は2回だけ呼ばれるはずです");
    }
    {
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine = make_engine(table, FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, SearchBudget(0));
        require(decision.status == DecisionStatus::kFallbackFirstLegal,
                "評価0件なら先頭の合法手に fallback するはずです");
        require(decision.evaluated_count == 0 && *calls == 0, "上限0では評価器を呼ばないはずです");
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[0]),
                "fallback は入力順の先頭の合法手のはずです");
    }
}

/*
{
  "責務": {
    "test_reference_deterministic": "参照評価器での決定性と、実局面での合法性を検証する"
  },
  "処理": [
    "1: startpos で参照評価器を使い、手が合法で kSafe になることを確かめる",
    "2: 同じ入力を2回決めて結果が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [
    "なし"
  ],
  "エラー": {
    "期待と違えば runtime_error": ""
  }
}
*/
void test_reference_deterministic() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const FullEngine engine(std::make_unique<RuleBasedBadMoveEvaluator>(), FullEngineConfig{});
    const SearchBudget budget(legal.size());
    const FullEngineDecision first = engine.decide(position, budget);
    const FullEngineDecision second = engine.decide(position, budget);
    require(first.move.has_value(), "startpos では手を返すはずです");
    require(index_of(legal, *first.move) < legal.size(), "返す手は合法手のはずです");
    require(first.status == DecisionStatus::kSafe, "startpos には駒損のない手があるはずです");
    require(first.move.has_value() && second.move.has_value() &&
                kadoka::bad_move::same_move(*first.move, *second.move) && first.status == second.status,
            "同じ入力では同じ手と状態を返すはずです");
    require(engine.name() == "full_engine_v1(rule_based_material_loss)", "表示名が想定と違います");
}

/*
{
  "責務": {
    "test_unique_and_no_legal_move": "唯一応手は評価せず返し、合法手が無い局面では手を返さないことを検証する"
  },
  "処理": [
    "1: 合法手が1件の局面で評価器を呼ばずにその手を kOnlyMove で返す",
    "2: 合法手が0件の局面では手を返さず kNoLegalMove とする"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [
    "なし"
  ],
  "エラー": {
    "期待と違えば runtime_error": ""
  }
}
*/
void test_unique_and_no_legal_move() {
    {
        // 黒玉1i。合法手は1件だけ（唯一応手）。
        const Position position = Position::from_sfen("9/9/9/9/7l1/9/9/2p3k2/8K b - 1");
        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        require(legal.size() == 1, "試験局面の合法手は1件のはずです");
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine =
            make_engine([](const Move& move) { return make_score(move, 0.9); }, FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, SearchBudget(0));
        require(decision.status == DecisionStatus::kOnlyMove, "合法手が1件なら kOnlyMove のはずです");
        require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, legal[0]),
                "唯一の合法手を返すはずです");
        require(*calls == 0, "唯一応手では評価器を呼ばないはずです");
        require(decision.legal_count == 1 && decision.evaluated_count == 0, "件数の記録が想定と違います");
    }
    {
        // 黒玉9i。合法手が無い局面（手を返せない）。
        const Position position = Position::from_sfen("9/9/9/9/9/1n7/5k3/rp7/K8 b - 1");
        require(kadoka::shogi::generate_legal_moves(position).empty(), "試験局面の合法手は0件のはずです");
        const std::shared_ptr<int> calls = std::make_shared<int>(0);
        const FullEngine engine =
            make_engine([](const Move& move) { return make_score(move, 0.9); }, FullEngineConfig{}, calls);
        const FullEngineDecision decision = engine.decide(position, SearchBudget(10));
        require(decision.status == DecisionStatus::kNoLegalMove, "合法手が無ければ kNoLegalMove のはずです");
        require(!decision.move.has_value(), "合法手が無ければ手を返さないはずです");
        require(*calls == 0 && decision.legal_count == 0, "合法手が無ければ評価しないはずです");
    }
}

} // namespace

int main() {
    try {
        test_config_validation();
        test_safe_selection();
        test_confidence_and_fusion();
        test_budget();
        test_unique_and_no_legal_move();
        test_reference_deterministic();
    } catch (const std::exception& error) {
        std::cerr << "full_engine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "full_engine_test passed\n";
    return 0;
}
