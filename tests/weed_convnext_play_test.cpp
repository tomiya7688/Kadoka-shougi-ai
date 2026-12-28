#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/weed/comparison.hpp"
#include "kadoka/weed/shared_schema.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::weed;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

namespace {

// 失敗した確認の数
int failures = 0;

/*
{
  "責務": {"expect": "条件が偽なら失敗を数える"},
  "処理": ["1: 失敗の内容を表示する"],
  "引数": {"ok": "条件", "what": "確認の内容"},
  "戻り値": []
}
*/
void expect(const bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

/*
{
  "責務": {"UniformModel": "事前確率が一様で価値0の試験用モデル"},
  "処理": ["1: 合法手の数で割った確率を返す"],
  "引数": {},
  "戻り値": []
}
*/
class UniformModel final : public PolicyValueModel {
  public:
    /*
    {
      "責務": {"evaluate": "一様な評価を返す"},
      "処理": ["1: 一様な確率と0を返す"],
      "引数": {"position": "未使用", "legal_moves": "合法手"},
      "戻り値": "評価"
    }
    */
    Evaluation evaluate(const Position&, std::span<const Move> legal_moves) const override {
        return {std::vector<float>(legal_moves.size(), 1.0f / static_cast<float>(legal_moves.size())), 0.0};
    }
};

/*
{
  "責務": {"test_schema": "共有の特徴量と行動符号化を #397 の値と照合する"},
  "処理": ["1: 番号の固定値を確認する", "2: 初手の番号が重複しないことと特徴量の固定値を確認する"],
  "引数": {},
  "戻り値": []
}
*/
void test_schema() {
    const Position start = Position::startpos();
    const auto move = kadoka::shogi::move_from_usi(start, "7g7f");
    // 7g は (7-1)*9+2=56、7f は 47。(56*81+47)*2 = 9166
    expect(move && action_index(*move) == 9166, "7g7f の番号");
    Move drop;
    drop.to = {5, 5};
    drop.drop_piece = kadoka::shogi::PieceType::Pawn;
    expect(action_index(drop) == 13122 + 40, "P*5e の番号");
    std::set<uint32_t> indices;
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    for (const Move& m : legal)
        indices.insert(action_index(m));
    expect(indices.size() == legal.size() && *indices.rbegin() < kPolicyActions, "番号の一意性");
    const auto planes = encode_position(start);
    expect(planes.size() == kFeaturePlanes * kBoardSquares, "特徴量の大きさ");
    // 先手の玉（面13）は 5i = 8*9+4、後手の玉（面27）は 5a = 4
    expect(planes[13 * 81 + 76] == 1.0f && planes[27 * 81 + 4] == 1.0f, "玉の面");
    expect(planes[42 * 81] == 1.0f, "手番の面");
    const auto hand = encode_position(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2P 1"));
    expect(std::fabs(hand[28 * 81] - 2.0f / 18.0f) < 1e-6f && hand[42 * 81] == 0.0f, "持ち駒の面");
}

/*
{
  "責務": {"test_players": "Raw・Integrated・Full の合法手・同点・終局・先後・取消を確認する"},
  "処理": ["1: 小さな Weed と一様モデルで着手させる", "2: 停止理由を確認する"],
  "引数": {},
  "戻り値": []
}
*/
void test_players() {
    BoardConvNeXtSpec spec;
    spec.input_planes = kFeaturePlanes;
    spec.policy_size = kPolicyActions;
    spec.channels = 4;
    spec.blocks = 1;
    spec.kernel_size = 3;
    const BoardConvNeXtModel net(spec, 7);
    const WeedModel weed(net);
    const UniformModel uniform;
    const std::vector<Position> start{Position::startpos()};
    const auto legal = kadoka::shogi::generate_legal_moves(start.back());

    SearchBudget budget;
    budget.max_simulations = 40;
    const auto raw = choose_move(weed, start, PlayMode::kRaw, budget);
    expect(raw.move && raw.stop_reason == StopReason::kRawPolicy, "Raw の着手");
    const auto integrated = choose_move(weed, start, PlayMode::kIntegrated, budget);
    expect(integrated.move && integrated.simulations == 40 && integrated.stop_reason == StopReason::kNodeBudget,
           "Integrated の回数予算");
    const auto again = choose_move(weed, start, PlayMode::kIntegrated, budget);
    expect(kadoka::shogi::move_to_usi(*again.move) == kadoka::shogi::move_to_usi(*integrated.move), "決定性");
    const auto tie = choose_move(uniform, start, PlayMode::kRaw, budget);
    expect(kadoka::shogi::move_to_usi(*tie.move) == kadoka::shogi::move_to_usi(legal.front()), "同点は生成順");

    double clock = 0.0;
    SearchBudget timed;
    timed.time_ms = 10.0;
    timed.now_ms = [&clock] { return clock += 1.0; };
    const auto full = choose_move(uniform, start, PlayMode::kFull, timed);
    expect(full.stop_reason == StopReason::kTimeBudget && full.simulations == 9, "Full の時間予算");

    std::atomic<bool> cancel{true};
    SearchBudget cancelled;
    cancelled.cancel = &cancel;
    const auto stopped = choose_move(uniform, start, PlayMode::kFull, cancelled);
    expect(stopped.move && stopped.stop_reason == StopReason::kCancelled, "取消でも合法手を返す");

    // 先後それぞれの頭金の詰み。探索は詰ます手を選び、詰まされた側は終局になる
    for (const std::string sfen : {"4k4/9/4P4/9/9/9/9/9/4K4 b G 1", "4k4/9/9/9/9/9/4p4/9/4K4 w g 1"}) {
        std::vector<Position> history{Position::from_sfen(sfen)};
        SearchBudget wide;
        wide.max_simulations = 2000;
        for (const PlayMode mode : {PlayMode::kValueOnly, PlayMode::kIntegrated}) {
            const auto mate = choose_move(uniform, history, mode, wide);
            expect(mate.move.has_value() &&
                       kadoka::shogi::generate_legal_moves(history.back().after_move(*mate.move)).empty(),
                   "詰ます手を選ぶ");
        }
        const auto mate = choose_move(uniform, history, PlayMode::kValueOnly, wide);
        history.push_back(history.back().after_move(*mate.move));
        const auto end = choose_move(uniform, history, PlayMode::kRaw, wide);
        expect(!end.move && end.stop_reason == StopReason::kTerminal && end.value == -1.0, "空候補は終局");
    }
    // 千日手は引き分けの終局
    std::vector<Position> history{Position::startpos()};
    for (int i = 0; i < 3; ++i) {
        for (const char* text : {"2h3h", "8b7b", "3h2h", "7b8b"}) {
            const auto move = kadoka::shogi::move_from_usi(history.back(), text);
            history.push_back(history.back().after_move(*move));
        }
    }
    const auto repeated = choose_move(uniform, history, PlayMode::kRaw, budget);
    expect(!repeated.move && repeated.value == 0.0, "千日手");
    expect(time_budget_ms(30000, 1000, 0) == 1800.0 && time_budget_ms(0, 0, 1000) == 800.0, "time manager");
}

/*
{
  "責務": {"test_comparison": "対局・Elo・遅延・matched の組・登録・Dashboard を確認する"},
  "処理": ["1: 短い対局と固定の時計で値を確認する"],
  "引数": {},
  "戻り値": []
}
*/
void test_comparison() {
    const UniformModel uniform;
    const MatchSide side{&uniform, PlayMode::kRaw, {}};
    const std::vector<std::string> openings{"4k4/9/4P4/9/9/9/9/9/4K4 b G 1"};
    const auto draw = run_paired_match(side, side, openings, 0);
    expect(draw.draws == 2 && draw.elo_delta && *draw.elo_delta == 0.0, "上限手数は引き分け");
    const MatchSide strong{&uniform, PlayMode::kValueOnly, {}};
    const auto score = run_paired_match(strong, side, openings, 1);
    expect(score.wins >= 1 && score.wins + score.draws + score.losses == 2, "先後を入れ替えた2局");
    expect(!elo_from_score(2, 0, 0) && std::fabs(*elo_from_score(3, 0, 1) - 190.848) < 0.01, "Elo");

    BoardConvNeXtSpec spec;
    spec.input_planes = kFeaturePlanes;
    spec.policy_size = 8;
    const BoardConvNeXtModel model(spec, 1);
    double clock = 0.0;
    const auto latency = measure_latency(model, 4, [&clock] { return clock += 2.0; });
    expect(latency.median_ms == 2.0 && latency.evals_per_second == 500.0, "遅延の集計");
    const auto measure = [](const BoardConvNeXtSpec& s) { return static_cast<double>(s.channels) * 0.5; };
    expect(find_channels_for_latency_budget(spec, 10.0, measure, 64) == 20, "matched-latency");
    bool rejected = false;
    try {
        find_channels_for_latency_budget(spec, 100.0, measure, 64);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "届かない遅延は拒否");
    // #397 の model.py の構成（幅64・6 block）を別に計算した値
    expect(crystal_parameter_count(64, 6) == 9374736, "泉のパラメータ数");
    const auto kernels = kernel_ablation_specs(spec);
    expect(kernels.size() == 3 && kernels[0].kernel_size == 3 && kernels[2].kernel_size == 7, "kernel 3/5/7");
    expect(pure_entries().size() == 6 && find_pure_entry("pure_board_convnext_grn_v1").use_grn, "登録");
    DashboardEntry entry;
    entry.name = "a\"b";
    entry.spec = spec;
    entry.crystal_delta = 12.5;
    const std::string json = dashboard_json(entry);
    expect(json.find("\"name\":\"a\\\"b\"") != std::string::npos &&
               json.find("\"weed_minus_crystal_elo\":12.5") != std::string::npos &&
               json.find("\"vram_mb\":null") != std::string::npos,
           "Dashboard の JSON");
}

} // namespace

/*
{
  "責務": {"main": "着手と比較の試験を実行する"},
  "処理": ["1: 各試験を呼ぶ", "2: 失敗があれば非0を返す"],
  "引数": {},
  "戻り値": "成功は0"
}
*/
int main() {
    test_schema();
    test_players();
    test_comparison();
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
