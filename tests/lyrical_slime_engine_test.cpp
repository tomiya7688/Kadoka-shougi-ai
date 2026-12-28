#include "kadoka/lyrical_slime/distillation.hpp"
#include "kadoka/lyrical_slime/lyrical_engine.hpp"

#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

using namespace kadoka::lyrical_slime;
namespace shogi = kadoka::shogi;

namespace {

int failures = 0;

// { "責務": { "check": "条件が偽なら失敗を数える" }, "引数": { "ok": "条件", "message": "失敗の内容" } }
void check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << "FAIL: " << message << "\n";
        ++failures;
    }
}

// { "責務": { "tiny_model": "試験用の小さいモデルを作る" }, "戻り値": "共有モデル" }
std::shared_ptr<const BoardMobileNet> tiny_model() {
    BoardMobileNetConfig config = engine_config(LyricalScale::XS);
    config.width = 4;
    config.block_count = 1;
    config.expansion = 2;
    return std::make_shared<const BoardMobileNet>(config, 7);
}

// { "責務": { "is_legal": "着手が局面の合法手か調べる" }, "引数": { "position": "局面", "move": "着手" }, "戻り値": "合法なら true" }
bool is_legal(const shogi::Position& position, const shogi::Move& move) {
    for (const shogi::Move& legal : shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// { "責務": { "FirstMoveTeacher": "最初の合法手を正解にする試験用の教師" } }
class FirstMoveTeacher final : public DistillationTeacher {
  public:
    // { "責務": { "teach": "最初の手に確率1、評価値0.5を返す" }, "引数": { "position": "未使用", "legal": "合法手" }, "戻り値": "教師出力" }
    TeacherTarget teach(const shogi::Position&, const std::vector<shogi::Move>& legal) const override {
        TeacherTarget target;
        target.policy.assign(legal.size(), 0.0f);
        target.policy.front() = 1.0f;
        target.value = 0.5f;
        return target;
    }
};

} // namespace

// { "責務": { "main": "Core adapter・探索・取消・終局・同点・先後反転・Registry・参照版・蒸留・量子化を検査する" }, "戻り値": "失敗があれば 1" }
int main() {
    const shogi::Position start = shogi::Position::startpos();
    const shogi::Position black = shogi::Position::from_sfen("4k4/9/9/9/9/9/2P6/9/4K4 b P 1");
    const shogi::Position white = shogi::Position::from_sfen("4k4/9/6p2/9/9/9/9/9/4K4 w p 1");
    check(encode_planes(black) == encode_planes(white), "先後反転で特徴面が一致する");

    const shogi::Position busy = shogi::Position::from_sfen("4k4/1+R5B1/9/9/4N4/9/9/1+B5R1/4K4 b GSNLPgsnlp 1");
    std::set<std::size_t> indices;
    const auto legal = shogi::generate_legal_moves(busy);
    for (const shogi::Move& move : legal) {
        indices.insert(action_index(move, busy.side_to_move()));
    }
    check(indices.size() == legal.size(), "合法手の添字が重ならない");
    check(*indices.rbegin() < static_cast<std::size_t>(kActionChannels) * kBoardArea, "添字が範囲内");

    const auto model = tiny_model();
    shogi::SearchLimits limits;
    for (const EvaluationTier tier : {EvaluationTier::Raw, EvaluationTier::Integrated, EvaluationTier::Full}) {
        for (const SearchMode mode : {SearchMode::AlphaBeta, SearchMode::Puct}) {
            LyricalConfig config;
            config.tier = tier;
            config.search = mode;
            config.max_depth = 2;
            config.simulations = 40;
            config.eval_limit = 60;
            LyricalSlimeEngine engine(model, config);
            const auto result = engine.search(start, limits);
            check(is_legal(start, result.best_move), "合法手を返す");
            const auto again = engine.search(start, limits);
            check(action_index(again.best_move, shogi::Color::Black) ==
                      action_index(result.best_move, shogi::Color::Black),
                  "同じ seed は同じ手（同点を含む）");
            check(engine.trace().neural_evals <= config.eval_limit + 1, "評価回数の上限を守る");
            check(engine.trace().root_legal == 30, "根の合法手数");
        }
    }

    LyricalConfig wide;
    wide.max_depth = 1;
    wide.root_width = 2;
    wide.eval_limit = 100000;
    LyricalSlimeEngine widening(model, wide);
    check(is_legal(start, widening.search(start, limits).best_move), "widening の手");
    check(widening.trace().root_candidates == 30, "余った予算で根を全合法手まで広げる");
    wide.dynamic_widening = false;
    LyricalSlimeEngine narrow(model, wide);
    check(is_legal(start, narrow.search(start, limits).best_move), "固定幅の手");
    check(narrow.trace().root_candidates == 2, "固定幅は広げない");

    std::atomic<bool> cancel{true};
    for (const SearchMode mode : {SearchMode::AlphaBeta, SearchMode::Puct}) {
        LyricalConfig config;
        config.search = mode;
        LyricalSlimeEngine engine(model, config);
        engine.set_cancel_flag(&cancel);
        check(is_legal(start, engine.search(start, limits).best_move), "取消でも合法手");
        check(engine.trace().stop == StopReason::Cancelled, "取消の停止理由");
    }

    // 後手玉が詰んでいる局面（合法手なし）。
    const shogi::Position mated = shogi::Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    check(shogi::generate_legal_moves(mated).empty(), "詰みの fixture");
    LyricalSlimeEngine engine(model, LyricalConfig{});
    check(engine.search(mated, limits).action == shogi::EngineAction::Resign, "合法手なしは投了");
    check(engine.trace().stop == StopReason::NoLegalMoves, "空候補の停止理由");

    // 頭金の1手詰めは、重みに依らず終局判定で選ぶ。
    const shogi::Position mate_in_one = shogi::Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    LyricalConfig exact;
    exact.max_depth = 1;
    exact.root_width = 0;
    exact.eval_limit = 100000;
    exact.dynamic_widening = false;
    LyricalSlimeEngine solver(model, exact);
    const auto mate = solver.search(mate_in_one, limits);
    check(shogi::generate_legal_moves(mate_in_one.after_move(mate.best_move)).empty(), "1手詰めを選ぶ");

    bool threw = false;
    try {
        const std::vector<shogi::Position> other{mated};
        (void)engine.search(shogi::SearchRequest{start, limits, {other}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "末尾が違う履歴を拒否");

    const auto participant = make_registry_participant(LyricalConfig{}, model->config(), "seed7");
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    check(registry.find(participant.id) != nullptr, "Registry へ登録できる");

    check(pure_entries().size() == 5, "参照版は5件");
    threw = false;
    try {
        (void)make_pure_engine("pure_mobilenet_distilled_v1", 1);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "蒸留版は重みが必須");
    check(is_legal(start, make_pure_engine("pure_mobilenet_policy_v1", 1)->search(start, limits).best_move),
          "policy 参照版");

    BoardMobileNet student = *model;
    const std::vector<shogi::Position> positions{start};
    const auto losses = distill_heads(student, positions, FirstMoveTeacher{}, 20, 0.01f);
    check(std::isfinite(losses.back()) && losses.back() < losses.front(), "蒸留で損失が下がる");

    const auto planes = encode_planes(start);
    const float value = model->forward(planes).value;
    check(model->quantized(QuantizationMode::FP32).forward(planes).value == value, "FP32 は無変換");
    check(std::fabs(model->quantized(QuantizationMode::FP16).forward(planes).value - value) < 0.01f, "FP16 の誤差");
    check(std::isfinite(model->quantized(QuantizationMode::INT8).forward(planes).value), "INT8 の出力");

    SearchTrace trace;
    trace.neural_evals = 10;
    trace.elapsed_seconds = 2.0;
    const std::string json = dashboard_json("XS", *model, LyricalConfig{}, trace, QuantizationMode::INT8, "none");
    check(json.find("\"evals_per_second\":5,") != std::string::npos, "dashboard の eval/s");

    return failures == 0 ? 0 : 1;
}
