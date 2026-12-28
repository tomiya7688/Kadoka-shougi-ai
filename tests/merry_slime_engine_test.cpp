#include "kadoka/merry_slime/merry_slime_engine.hpp"
#include "kadoka/movegen.hpp"

#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka;
using merry_slime::DeterminismLevel;
using merry_slime::MerrySlimeConfig;
using merry_slime::MerrySlimeEngine;

/*
{
  "責務": { "require": "条件が偽なら例外で失敗を報告する" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "条件が偽の場合" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "same_move": "2つの指し手が同じかを判定する" },
  "引数": { "a": "比較する手", "b": "比較する手" },
  "戻り値": { "same": "同じ手ならtrue" },
  "副作用": { "なし": "" }
}
*/
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/*
{
  "責務": { "FuncScorer": "手の添字から値を決める差替え確認用のRootScorer" },
  "フィールド": {
    "fn_": "合法手の列挙順の添字から値を返す関数",
    "label_": "部品名"
  }
}
*/
class FuncScorer final : public merry_slime::RootScorer {
  public:
    /*
    {
      "責務": { "FuncScorer": "関数と名前を受けて作る" },
      "引数": {
        "label": "部品名",
        "fn": "添字から値を返す関数"
      }
    }
    */
    FuncScorer(std::string label, std::function<double(std::size_t)> fn)
        : fn_(std::move(fn)), label_(std::move(label)) {}

    /*
    {
      "責務": { "name": "部品名を返す" },
      "戻り値": { "name": "作成時の名前" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return label_;
    }

    /*
    {
      "責務": { "score": "候補手の列挙順の添字から値を作る" },
      "引数": {
        "position": "根の局面",
        "move": "候補手",
        "depth": "未使用",
        "node_limit": "未使用"
      },
      "戻り値": { "input": "scale=1・weight=1の入力" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move, int,
                                                  std::int64_t) const override {
        const auto moves = shogi::generate_legal_moves(position);
        for (std::size_t i = 0; i < moves.size(); ++i)
            if (same_move(moves[i], move)) {
                score_fusion::FusionInput input;
                input.value = fn_(i);
                return input;
            }
        return {};
    }

  private:
    std::function<double(std::size_t)> fn_;
    std::string label_;
};

/*
{
  "責務": { "make_engine": "1つの関数scorerでEngineを作る" },
  "引数": {
    "config": "設定",
    "label": "部品名",
    "fn": "添字から値を返す関数"
  },
  "戻り値": { "engine": "作ったEngine" },
  "副作用": { "なし": "" }
}
*/
std::unique_ptr<MerrySlimeEngine> make_engine(const MerrySlimeConfig& config, const std::string& label,
                                              std::function<double(std::size_t)> fn) {
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
        std::make_shared<FuncScorer>(label, std::move(fn))};
    return std::make_unique<MerrySlimeEngine>(config, std::move(scorers));
}

/*
{
  "責務": { "test_component_swap": "部品を差し替えると選ぶ手と設定hashが変わることを確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_component_swap() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto a = make_engine({}, "a", [](std::size_t i) { return i == 3 ? 10.0 : 0.0; });
    auto b = make_engine({}, "b", [](std::size_t i) { return i == 5 ? 10.0 : 0.0; });
    require(same_move(a->search(pos, {}).best_move, moves[3]), "scorer a should pick move 3");
    require(same_move(b->search(pos, {}).best_move, moves[5]), "scorer b should pick move 5");
    require(a->config_hash() != b->config_hash(), "swapping a component must change the config hash");
}

/*
{
  "責務": { "test_aggregation": "複数部品がweight付きで統合されることを確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_aggregation() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto make = [](std::size_t i, double w) {
        return std::make_shared<FuncScorer>("s" + std::to_string(i),
                                            [i, w](std::size_t k) { return k == i ? w : 0.0; });
    };
    MerrySlimeEngine engine({}, {make(1, 1.0), make(2, 3.0)});
    const auto result = engine.search(pos, {});
    require(same_move(result.best_move, moves[2]), "aggregated best should be move 2");
    require(engine.telemetry().candidates == moves.size(), "all candidates should be aggregated");
}

/*
{
  "責務": { "test_randomizer_zero": "randomizer=0で同じ入力から同じ出力になることを確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_randomizer_zero() {
    const auto pos = shogi::Position::startpos();
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    std::vector<shogi::Move> picked;
    for (int run = 0; run < 3; ++run) {
        std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
            std::make_shared<merry_slime::AlphaBetaScorer>(evaluator, 100.0, 1.0)};
        MerrySlimeConfig config;
        config.seed = 100 + run; // seedを変えてもrandomizer=0なら結果は同じ
        MerrySlimeEngine engine(config, std::move(scorers));
        const auto result = engine.search(pos, {});
        picked.push_back(result.best_move);
        require(!engine.telemetry().randomized, "randomizer=0 must never randomize");
        if (run > 0)
            require(result.info.find("randomized=0") != std::string::npos, "info should record no randomization");
    }
    require(same_move(picked[0], picked[1]) && same_move(picked[1], picked[2]), "randomizer=0 must be reproducible");
}

/*
{
  "責務": { "test_fixed_seed": "randomizer>0でも固定seedなら再現し、同等候補内だけで選ぶことを確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_fixed_seed() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    MerrySlimeConfig config;
    config.randomizer = 1.0;
    config.near_best_threshold = 0.5;
    config.seed = 42;
    // 添字0〜3が同等（差0.1以内）、残りは明確に劣る。
    auto fn = [](std::size_t i) { return i < 4 ? 1.0 - 0.1 * static_cast<double>(i) : -5.0; };
    auto first = make_engine(config, "x", fn)->search(pos, {});
    auto second = make_engine(config, "x", fn)->search(pos, {});
    require(same_move(first.best_move, second.best_move), "fixed seed must reproduce");
    bool inside = false;
    for (std::size_t i = 0; i < 4; ++i)
        inside = inside || same_move(first.best_move, moves[i]);
    require(inside, "randomizer must stay within the near-best set");
    // seedを振ると同等集合内で複数の手が現れる。
    std::vector<bool> seen(4, false);
    for (std::uint64_t s = 1; s <= 64; ++s) {
        config.seed = s;
        const auto r = make_engine(config, "x", fn)->search(pos, {});
        for (std::size_t i = 0; i < 4; ++i)
            if (same_move(r.best_move, moves[i]))
                seen[i] = true;
    }
    int distinct = 0;
    for (const bool s : seen)
        distinct += s ? 1 : 0;
    require(distinct >= 2, "different seeds should spread across the near-best set");
}

/*
{
  "責務": { "test_clear_gap": "明確な評価差ではrandomizerが不発になることを確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_clear_gap() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    MerrySlimeConfig config;
    config.randomizer = 1.0;
    config.near_best_threshold = 0.3;
    for (std::uint64_t s = 1; s <= 32; ++s) {
        config.seed = s;
        auto engine = make_engine(config, "gap", [](std::size_t i) { return i == 7 ? 5.0 : 0.0; });
        const auto r = engine->search(pos, {});
        require(same_move(r.best_move, moves[7]), "clear gap must keep the best move");
        require(!engine->telemetry().randomized, "randomizer must not fire on a clear gap");
    }
}

/*
{
  "責務": { "test_cancel_and_strict": "中断・時間上限・Strictでの時間上限の無視・合法手先頭への戻りを確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_cancel_and_strict() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto engine = make_engine({}, "c", [](std::size_t) { return 1.0; });
    engine->request_cancel();
    const auto cancelled = engine->search(pos, {});
    require(engine->telemetry().stop_reason == "cancel", "cancel should be recorded");
    require(same_move(cancelled.best_move, moves.front()), "cancel before any candidate falls back to first legal");
    engine->clear_cancel();
    shogi::SearchLimits zero;
    zero.time_limit = std::chrono::milliseconds{0};
    (void)engine->search(pos, zero);
    require(engine->telemetry().stop_reason == "time_limit", "logical mode honors the time limit");
    MerrySlimeConfig strict;
    strict.determinism = DeterminismLevel::Strict;
    auto strict_engine = make_engine(strict, "c", [](std::size_t) { return 1.0; });
    (void)strict_engine->search(pos, zero);
    require(strict_engine->telemetry().stop_reason == "complete", "strict mode ignores the time limit");
}

/*
{
  "責務": { "test_decision_confidence": "確信度の算出・最低深さ・2位なし・不正設定を確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_decision_confidence() {
    const merry_slime::DecisionConfidenceConfig config;
    // 差が飽和差以上で最低深さ以上なら停止を許可する。
    const auto wide = merry_slime::estimate_decision_confidence(3.0, 1.0, 3, config);
    require(wide.value == 1.0 && wide.stop_allowed, "wide gap at min depth should allow stop");
    // 差が小さい時は停止を許可しない。
    const auto narrow = merry_slime::estimate_decision_confidence(1.0, 0.9, 3, config);
    require(narrow.value < config.stop_threshold && !narrow.stop_allowed, "narrow gap must not allow stop");
    // 最低深さ未満では差が大きくても停止を許可しない。
    const auto shallow = merry_slime::estimate_decision_confidence(3.0, 1.0, config.min_depth - 1, config);
    require(!shallow.stop_allowed && shallow.value == 1.0, "depth below min must not allow stop");
    // 2位が無い時は確信度0・停止不可。
    const auto single = merry_slime::estimate_decision_confidence(3.0, std::nullopt, 5, config);
    require(single.value == 0.0 && !single.stop_allowed, "single candidate must not allow stop");
    // 不正な設定は例外にする。
    merry_slime::DecisionConfidenceConfig bad_gap;
    bad_gap.saturation_gap = 0.0;
    bool thrown = false;
    try {
        merry_slime::validate_decision_confidence_config(bad_gap);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-positive saturation gap must throw");
    merry_slime::DecisionConfidenceConfig bad_threshold;
    bad_threshold.stop_threshold = 1.5;
    thrown = false;
    try {
        merry_slime::validate_decision_confidence_config(bad_threshold);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "stop threshold out of range must throw");
    // Engine の記録に確信度の版と停止可否が入る。
    MerrySlimeConfig engine_config;
    engine_config.depth = 3;
    auto engine = make_engine(engine_config, "c", [](std::size_t i) { return i == 0 ? 5.0 : 0.0; });
    const shogi::SearchResult searched = engine->search(shogi::Position::startpos(), shogi::SearchLimits{});
    require(searched.action == shogi::EngineAction::Move, "search should return a move action");
    const auto telemetry = engine->telemetry();
    require(telemetry.confidence_version == config.version, "telemetry must record confidence version");
    require(telemetry.decision_confidence == 1.0 && telemetry.confidence_stop_allowed,
            "clear gap at min depth should be recorded as stop-allowed");
}

/*
{
  "責務": { "test_version_hash": "部品版と確信度設定を個別に変えると設定hashが変わることを確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_version_hash() {
    const MerrySlimeConfig base;
    const auto hash_of = [&](const MerrySlimeConfig& config) {
        return make_engine(config, "h", [](std::size_t) { return 0.0; })->config_hash();
    };
    const std::string base_hash = hash_of(base);
    MerrySlimeConfig policy = base;
    policy.policy_version = "v2";
    MerrySlimeConfig value = base;
    value.value_version = "v2";
    MerrySlimeConfig opening = base;
    opening.opening_version = "v2";
    MerrySlimeConfig search = base;
    search.search_version = "v2";
    MerrySlimeConfig confidence = base;
    confidence.confidence.min_depth = 4;
    require(hash_of(policy) != base_hash, "policy_version must change the hash");
    require(hash_of(value) != base_hash, "value_version must change the hash");
    require(hash_of(opening) != base_hash, "opening_version must change the hash");
    require(hash_of(search) != base_hash, "search_version must change the hash");
    require(hash_of(confidence) != base_hash, "confidence min_depth must change the hash");
    require(hash_of(base) == base_hash, "same config must give the same hash");
}

/*
{
  "責務": { "test_invalid": "不正設定とSearchLimitsの予算反映を確かめる" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "確かめた内容が成り立たない場合" }
}
*/
void test_invalid() {
    MerrySlimeConfig bad;
    bad.randomizer = 1.5;
    bool thrown = false;
    try {
        make_engine(bad, "x", [](std::size_t) { return 0.0; });
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "randomizer out of range must throw");
    thrown = false;
    try {
        MerrySlimeEngine({}, {});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty scorers must throw");
    shogi::SearchLimits limits;
    limits.depth_limit = 1;
    auto engine = make_engine({}, "d", [](std::size_t) { return 0.0; });
    require(engine->search(shogi::Position::startpos(), limits).depth == 1, "depth_limit should cap depth");
}

} // namespace

/*
{
  "責務": { "main": "全テストを実行し、失敗があれば非0で終了する" },
  "処理": ["各テストを順に実行する", "例外があれば FAIL を標準エラーへ出して1を返す", "全て通れば OK を出して0を返す"],
  "引数": {},
  "戻り値": { "code": "成功0・失敗1" },
  "副作用": { "標準出力・標準エラー": "結果を書く" }
}
*/
int main() {
    try {
        test_component_swap();
        test_aggregation();
        test_randomizer_zero();
        test_fixed_seed();
        test_clear_gap();
        test_cancel_and_strict();
        test_invalid();
        test_decision_confidence();
        test_version_hash();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_engine_test OK\n";
    return 0;
}
