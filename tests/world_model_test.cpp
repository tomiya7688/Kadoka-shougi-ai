#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/world_model/world_model.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::world_model;
using kadoka::shogi::EngineAction;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;

namespace {

template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// 重みを0以外の値で埋めた、往復確認用の重み
ModelWeights nonzero_weights() {
    ModelWeights weights{};
    for (std::size_t index = 0; index < weights.dynamics.size(); ++index) {
        weights.dynamics[index] = 0.001 * static_cast<double>(index + 1) - 0.05;
    }
    for (std::size_t index = 0; index < kJointDim; ++index) {
        weights.reward[index] = 0.01 * static_cast<double>(index) + 0.003;
        weights.policy[index] = -0.02 * static_cast<double>(index);
    }
    for (std::size_t index = 0; index < kLatentDim; ++index) {
        weights.value[index] = 0.07 - 0.01 * static_cast<double>(index);
    }
    weights.reward_bias = 0.125;
    weights.value_bias = -0.3333333333333333;
    return weights;
}

// 割引0.9・方策なしの計画設定を段数と予算から作る
PlanOptions plan_options(unsigned horizon, std::optional<std::uint64_t> node_limit) {
    PlanOptions options{};
    options.horizon = horizon;
    options.discount = 0.9;
    options.node_limit = node_limit;
    return options;
}

// 同じ盤面を2回数えて手を探すための薄い補助
bool contains_move(const std::vector<Move>& moves, const std::string& usi) {
    for (const Move& move : moves) {
        if (kadoka::shogi::move_to_usi(move) == usi) {
            return true;
        }
    }
    return false;
}

} // namespace

int main() {
    // 重みの保存形式は往復しても同じ値に戻る
    {
        const ModelWeights original = nonzero_weights();
        const ModelWeights restored = ModelWeights::from_text(original.to_text());
        assert(restored.dynamics == original.dynamics);
        assert(restored.reward == original.reward);
        assert(restored.reward_bias == original.reward_bias);
        assert(restored.value == original.value);
        assert(restored.value_bias == original.value_bias);
        assert(restored.policy == original.policy);
        assert(!original.is_untrained());
    }

    // 既定の重みは未学習で、保存形式の欠けや余分は拒否する
    {
        assert(ModelWeights{}.is_untrained());
        const std::string good = ModelWeights{}.to_text();
        expect_invalid([&] { static_cast<void>(ModelWeights::from_text(good.substr(0, good.size() - 1))); });
        expect_invalid([&] { static_cast<void>(ModelWeights::from_text("wrong header\n")); });
        expect_invalid(
            [&] { static_cast<void>(ModelWeights::from_text(good + "policy 12 0 0 0 0 0 0 0 0 0 0 0 0\n")); });
        std::string broken = good;
        broken.replace(broken.find("reward_bias 1 ") + 14, 1, "x");
        expect_invalid([&] { static_cast<void>(ModelWeights::from_text(broken)); });
    }

    // 表現: 平手は駒得0・手番先手・合法手30・両玉が初期位置
    {
        const LatentWorldModel model(ModelWeights{});
        const Latent start = model.encode(Position::startpos());
        assert(start[0] == 0.0);
        assert(start[1] == 0.0);
        assert(start[6] == 1.0);
        assert(std::abs(start[7] - 0.3) < 1e-12);
        // 先手玉は5九、後手玉は5一。筋と段を0から1へ正規化した値
        assert(std::abs(start[2] - 0.5) < 1e-12);
        assert(std::abs(start[3] - 1.0) < 1e-12);
        assert(std::abs(start[4] - 0.5) < 1e-12);
        assert(std::abs(start[5] - 0.0) < 1e-12);
    }

    // 手番の反転: 遷移の予測は、実際の次局面の手番の符号と一致する（構造的な事前知識）
    {
        const LatentWorldModel model(ModelWeights{});
        const Position start = Position::startpos();
        const Move move = *kadoka::shogi::move_from_usi(start, "7g7f");
        const ActionFeatures action = LatentWorldModel::action_features(start, move);
        const Latent predicted = model.transition(model.encode(start), action);
        const Latent actual = model.encode(start.after_move(move));
        assert(predicted[6] == actual[6]);
        assert(predicted[6] == -1.0);
    }

    // 指し手の特徴量: 取る駒の点と、打ち・成りを数える
    {
        // 先手の飛車（5九）が後手の歩（5八）を取る
        const Position capture = Position::from_sfen("4k4/9/9/9/9/9/9/4p4/4R3K b - 1");
        const Move rook_takes = *kadoka::shogi::move_from_usi(capture, "5i5h");
        const ActionFeatures features = LatentWorldModel::action_features(capture, rook_takes);
        assert(features[0] == 0.0);
        assert(std::abs(features[2] - 1.0 / kMaterialScale) < 1e-12);
        assert(std::abs(features[3] - 10.0 / kMaterialScale) < 1e-12);

        // 持ち駒の歩を打つ（打ち=1、取る駒=0）
        const Position drop = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
        const auto moves = kadoka::shogi::generate_legal_moves(drop);
        bool found_drop = false;
        for (const Move& move : moves) {
            if (move.is_drop()) {
                const ActionFeatures drop_features = LatentWorldModel::action_features(drop, move);
                assert(drop_features[0] == 1.0);
                assert(drop_features[2] == 0.0);
                found_drop = true;
                break;
            }
        }
        assert(found_drop);
    }

    // 計画: 取れる駒を取る手を選ぶ（未学習でも構造的な事前知識で働く）
    {
        const LatentWorldModel model(ModelWeights{});
        const Position capture = Position::from_sfen("4k4/9/9/9/9/9/9/4p4/4R3K b - 1");
        const PlanResult plan = plan_root(model, capture, plan_options(1, std::nullopt));
        assert(plan.best.has_value());
        assert(kadoka::shogi::move_to_usi(*plan.best) == "5i5h");
        assert(plan.trace.stop_reason == "completed");
        assert(plan.trace.evaluated == plan.trace.legal_moves);
    }

    // 同点は先に列挙された合法手を選ぶ（平手は全手が同点）
    {
        const LatentWorldModel model(ModelWeights{});
        const Position start = Position::startpos();
        const auto legal = kadoka::shogi::generate_legal_moves(start);
        const PlanResult plan = plan_root(model, start, plan_options(1, std::nullopt));
        assert(plan.best.has_value());
        assert(kadoka::shogi::move_to_usi(*plan.best) == kadoka::shogi::move_to_usi(legal.front()));
    }

    // 予算: 評価する根手数を制限すると、その範囲の中だけで選び、停止理由を残す。0 は1手評価として扱う
    {
        const LatentWorldModel model(ModelWeights{});
        const Position start = Position::startpos();
        const auto legal = kadoka::shogi::generate_legal_moves(start);
        const PlanResult limited = plan_root(model, start, plan_options(1, 3));
        assert(limited.trace.stop_reason == "node_limit");
        assert(limited.trace.evaluated == 3);
        assert(limited.best.has_value());
        assert(contains_move(legal, kadoka::shogi::move_to_usi(*limited.best)));

        const PlanResult zero = plan_root(model, start, plan_options(1, 0));
        assert(zero.trace.evaluated == 1);
        assert(zero.best.has_value());
    }

    // 終局: 根が詰んでいれば計画せず、候補なしとして返す
    {
        const LatentWorldModel model(ModelWeights{});
        // 後手玉1一、先手の金1二と玉2三、先手の飛9一で、後手は詰んでいる（SFEN は段ごとに9筋から1筋へ並ぶ）
        const Position mated = Position::from_sfen("R7k/8G/7K1/9/9/9/9/9/9 w - 1");
        assert(kadoka::shogi::adjudicate_terminal_position(mated).status !=
               kadoka::shogi::TerminalPositionStatus::Ongoing);
        const PlanResult plan = plan_root(model, mated, plan_options(1, std::nullopt));
        assert(!plan.best.has_value());
        assert(plan.trace.stop_reason == "terminal_root");
    }

    // 終局: 1手で詰ませる手を、規則の判定で最善として選ぶ
    {
        const LatentWorldModel model(ModelWeights{});
        // 後手玉1一、先手の金2三、先手の飛9九。9九から9一へ飛ぶと詰み
        const Position mate_in_one = Position::from_sfen("8k/9/7G1/9/9/9/9/9/R3K4 b - 1");
        const PlanResult plan = plan_root(model, mate_in_one, plan_options(1, std::nullopt));
        assert(plan.best.has_value());
        const Position after = mate_in_one.after_move(*plan.best);
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(after);
        assert(terminal.status != kadoka::shogi::TerminalPositionStatus::Ongoing);
        assert(terminal.winner.has_value() && *terminal.winner == kadoka::shogi::Color::Black);
    }

    // エンジン: 公式AI定義から作ると、合法手を返し、traceを info に入れる
    {
        const LatentWorldModel model(ModelWeights{});
        const OfficialAiDefinition definition = make_definition(model);
        assert(validate_definition(definition).empty());
        WorldModelEngine engine(definition, model);
        assert(engine.name() == "まだない世界");
        const Position start = Position::startpos();
        SearchLimits limits{};
        const auto result = engine.search(start, limits);
        assert(result.action == EngineAction::Move);
        assert(kadoka::shogi::move_from_usi(start, kadoka::shogi::move_to_usi(result.best_move)).has_value());
        assert(result.info.find("\"stop\":\"completed\"") != std::string::npos);
        assert(result.info.find(definition_identity(definition)) != std::string::npos);
        assert(result.nodes == 30);

        // 投了は候補がない局面だけ返す
        const Position mated = Position::from_sfen("R7k/8G/7K1/9/9/9/9/9/9 w - 1");
        const auto resigned = engine.search(mated, limits);
        assert(resigned.action == EngineAction::Resign);
    }

    // 定義の検査: 未実装の構成、多段の計画、汎用 preset への依存を拒否する
    {
        const LatentWorldModel model(ModelWeights{});
        OfficialAiDefinition definition = make_definition(model);
        // strong は2手先までの構成として有効になる
        definition.profile = ModelProfile::strong;
        assert(validate_definition(definition).empty());
        definition.horizon = 3;
        assert(!validate_definition(definition).empty());
        definition = make_definition(model);
        definition.horizon = 2;
        assert(!validate_definition(definition).empty());
        definition = make_definition(model);
        definition.preset_dependency = "generic_world_model";
        assert(!validate_definition(definition).empty());
        definition = make_definition(model);
        definition.id = "bad id";
        assert(!validate_definition(definition).empty());
        expect_invalid([&] { static_cast<void>(definition_identity(definition)); });
    }

    // 版管理: 版・重み・設定のどれかが変わると識別子が変わる。同じなら同じ
    {
        const LatentWorldModel model(ModelWeights{});
        const OfficialAiDefinition base = make_definition(model);
        const std::string identity = definition_identity(base);
        assert(identity == definition_identity(make_definition(model)));
        assert(identity.rfind("sha256:", 0) == 0);

        OfficialAiDefinition version_changed = base;
        version_changed.version = "v2";
        assert(definition_identity(version_changed) != identity);

        OfficialAiDefinition discount_changed = base;
        discount_changed.discount = 0.5;
        assert(definition_identity(discount_changed) != identity);

        const LatentWorldModel trained(nonzero_weights());
        const OfficialAiDefinition trained_definition = make_definition(trained);
        assert(trained_definition.training_state == "loaded");
        assert(trained_definition.weights_hash != base.weights_hash);
        assert(definition_identity(trained_definition) != identity);
    }

    // 取り違え防止: 定義の重み hash と違うモデルでは Engine を作れない
    {
        const LatentWorldModel untrained(ModelWeights{});
        const LatentWorldModel trained(nonzero_weights());
        expect_invalid([&] { WorldModelEngine(make_definition(untrained), trained); });
    }

    // 誤差計測: 実棋譜の各手で1手誤差と連鎖誤差を返す。合法でない手は拒否する
    {
        const LatentWorldModel model(ModelWeights{});
        const Position start = Position::startpos();
        const std::vector<std::string> moves = {"7g7f", "3c3d"};
        const auto steps = measure_drift(model, start, std::span<const std::string>(moves));
        assert(steps.size() == 2);
        for (const DriftStep& step : steps) {
            assert(std::isfinite(step.one_step_error) && step.one_step_error >= 0.0);
            assert(std::isfinite(step.k_step_error) && step.k_step_error >= 0.0);
        }
        assert(steps[0].step == 1 && steps[1].step == 2);

        const std::vector<std::string> illegal = {"7g7e"};
        expect_invalid([&] { static_cast<void>(measure_drift(model, start, std::span<const std::string>(illegal))); });
    }

    // 学習残差: 重みを変えると、予測と点数が変わる（重みが推論に効くことの確認）
    {
        const LatentWorldModel untrained(ModelWeights{});
        ModelWeights tuned{};
        tuned.reward_bias = 0.5;
        const LatentWorldModel trained(tuned);
        const Position start = Position::startpos();
        const Move move = *kadoka::shogi::move_from_usi(start, "7g7f");
        const ActionFeatures action = LatentWorldModel::action_features(start, move);
        const Latent latent = untrained.encode(start);
        assert(trained.reward(latent, action) - untrained.reward(latent, action) == 0.5);
    }

    // League登録: 公式AIを個体として登録でき、同じ定義は同じIDになる
    {
        const LatentWorldModel model(ModelWeights{});
        const OfficialAiDefinition definition = make_definition(model);
        kadoka::best::ParticipantRegistry registry;
        const kadoka::best::ParticipantId id = register_official_ai(registry, definition);
        assert(registry.find(id) != nullptr);
        assert(registry.find(id)->family == "world_model");
        kadoka::best::ParticipantRegistry other;
        assert(register_official_ai(other, definition) == id);
    }

    // 多段の計画: 2手先まで読むと、取った直後に取り返される手を避ける（1手先では取る）
    {
        const Position trade = Position::from_sfen("4k4/9/9/9/9/9/9/4pg3/4R3K b - 1");
        const LatentWorldModel model(ModelWeights{});
        const PlanResult one = plan_root(model, trade, plan_options(1, std::nullopt));
        assert(one.best.has_value() && kadoka::shogi::move_to_usi(*one.best) == "5i5h");
        assert(one.trace.horizon == 1);
        const PlanResult two = plan_root(model, trade, plan_options(2, std::nullopt));
        assert(two.best.has_value() && kadoka::shogi::move_to_usi(*two.best) != "5i5h");
        assert(two.trace.horizon == 2);
        assert(two.trace.stop_reason == "completed");
        assert(two.trace.nodes > two.trace.legal_moves);
    }

    // 時間予算: 0 の時間では完了した根手が無く、最初の合法手を点数0で返し、理由を残す
    {
        const LatentWorldModel model(ModelWeights{});
        const Position start = Position::startpos();
        const auto legal = kadoka::shogi::generate_legal_moves(start);
        PlanOptions options = plan_options(2, std::nullopt);
        options.time_limit = std::chrono::milliseconds(0);
        const PlanResult timed = plan_root(model, start, options);
        assert(timed.trace.stop_reason == "time_limit");
        assert(timed.trace.evaluated == 0);
        assert(timed.best.has_value() &&
               kadoka::shogi::move_to_usi(*timed.best) == kadoka::shogi::move_to_usi(legal.front()));
    }

    // 取消: 取消フラグが立っていれば止まり、理由に cancelled を残す。立っていなければ完了する
    {
        const LatentWorldModel model(ModelWeights{});
        const Position start = Position::startpos();
        std::atomic<bool> cancel{true};
        PlanOptions options = plan_options(1, std::nullopt);
        options.cancel = &cancel;
        const PlanResult cancelled = plan_root(model, start, options);
        assert(cancelled.trace.stop_reason == "cancelled");
        assert(cancelled.trace.evaluated == 0);
        assert(cancelled.best.has_value());

        cancel.store(false);
        const PlanResult running = plan_root(model, start, options);
        assert(running.trace.stop_reason == "completed");
        assert(running.trace.evaluated == running.trace.legal_moves);
    }

    // 段数と予算の要求: 構成の上限で抑え、標準は1手先のまま
    {
        const LatentWorldModel model(ModelWeights{});
        WorldModelEngine standard(make_definition(model), model);
        const Position start = Position::startpos();
        SearchLimits limits{};
        limits.depth_limit = 2;
        const auto capped = standard.search(start, limits);
        assert(capped.depth == 1);
        assert(capped.info.find("\"horizon\":1") != std::string::npos);

        WorldModelEngine strong(make_definition(model, ModelProfile::strong), model);
        const auto deeper = strong.search(start, limits);
        assert(deeper.depth == 2);
        assert(deeper.info.find("\"horizon\":2") != std::string::npos);

        // 取消要求は開始前に出しても、探索の開始時に下ろされる
        strong.request_cancel();
        SearchLimits plain{};
        const auto after = strong.search(start, plain);
        assert(after.info.find("\"stop\":\"completed\"") != std::string::npos);

        // 時間予算 0 は、探索の結果の理由に time_limit を残す
        SearchLimits timed{};
        timed.time_limit = std::chrono::milliseconds(0);
        const auto out_of_time = strong.search(start, timed);
        assert(out_of_time.info.find("\"stop\":\"time_limit\"") != std::string::npos);
        assert(out_of_time.action == EngineAction::Move);
    }

    // 段階: strong と experimental の既定の段数・方策の重みと、構成ごとの上限
    {
        assert(profile_max_horizon(ModelProfile::standard) == 1);
        assert(profile_max_horizon(ModelProfile::strong) == 2);
        assert(profile_max_horizon(ModelProfile::experimental) == 3);
        assert(profile_default_horizon(ModelProfile::experimental) == 3);
        assert(profile_policy_weight(ModelProfile::standard) == 0.0);
        assert(profile_policy_weight(ModelProfile::strong) > 0.0);

        const LatentWorldModel model(ModelWeights{});
        const OfficialAiDefinition experimental = make_definition(model, ModelProfile::experimental);
        assert(experimental.horizon == 3);
        assert(validate_definition(experimental).empty());
        assert(definition_identity(experimental) != definition_identity(make_definition(model)));
        OfficialAiDefinition too_deep = experimental;
        too_deep.horizon = 4;
        assert(!validate_definition(too_deep).empty());
    }

    // 方策の利用: 方策の重みを入れると、その分だけ点数が変わる（取る手の方策 1 × 取った駒の点）
    {
        ModelWeights weights{};
        // 方策の重み: 結合ベクトルの取った駒の点（添字 8 + 2）
        weights.policy[kLatentDim + 2] = 1.0;
        const LatentWorldModel model(weights);
        const Position capture = Position::from_sfen("4k4/9/9/9/9/9/9/4p4/4R3K b - 1");
        PlanOptions without = plan_options(1, std::nullopt);
        PlanOptions with = without;
        with.policy_weight = 1.0;
        const PlanResult base = plan_root(model, capture, without);
        const PlanResult weighted = plan_root(model, capture, with);
        assert(base.best.has_value() && weighted.best.has_value());
        assert(kadoka::shogi::move_to_usi(*weighted.best) == "5i5h");
        assert(std::abs((weighted.score - base.score) - 1.0 / kMaterialScale) < 1e-12);
    }

    return 0;
}
