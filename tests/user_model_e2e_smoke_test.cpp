// {
//   責務: [user_model_e2e_smoke_test: 作成→登録→読込したモデルが、不正手の後も対局を継続できることをCTestで確かめる],
//   依存: [kadoka_shogi_user_model_e2e（作成・登録・読込）, kadoka_shogi_runtime（TurnRunner）]
// }

#undef NDEBUG
#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/runtime/turn_runner.hpp"
#include "kadoka/user_model_e2e/linear_model_engine.hpp"
#include "kadoka/user_model_e2e/pipeline.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

namespace fs = std::filesystem;

// {
//   責務: [IllegalFirstEngine: 最初の1手だけ不正手を返し、以降は包んだEngineに委ねる],
//   処理: [1: 初回は盤上にない不正な手を返す] [2: 2回目以降は内側のEngineに探索を委ねる],
//   フィールド: [inner_: 作成済みモデルのEngine] [calls_: 探索回数],
//   副作用: [calls_ を増やす]
// }
class IllegalFirstEngine final : public Engine {
  public:
    // {
    //   責務: [IllegalFirstEngine: 内側のEngineを受け取って初期化する],
    //   引数: [inner: 包むEngine],
    //   戻り値: []
    // }
    explicit IllegalFirstEngine(std::unique_ptr<Engine> inner) : inner_(std::move(inner)) {}

    // {
    //   責務: [name: Engineの表示名を返す],
    //   戻り値: [name: 表示名]
    // }
    [[nodiscard]] std::string name() const override {
        return "illegal-first-user-model";
    }

    // {
    //   責務: [search: 初回は不正手、以降は内側のEngineの結果を返す],
    //   処理: [1: 探索回数を数える] [2: 初回は不正手を返す] [3: 以降は内側に委ねる],
    //   引数: [position: 現在の局面] [limits: 探索上限],
    //   戻り値: [result: 探索結果],
    //   副作用: [calls_ を増やす]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        ++calls_;
        if (calls_ == 1) {
            SearchResult result;
            result.best_move = Move{Square{7, 7}, Square{7, 5}, PieceType::None, false};
            result.info = "illegal-first";
            return result;
        }
        return inner_->search(position, limits);
    }

  private:
    std::unique_ptr<Engine> inner_;
    unsigned calls_{0};
};

// {
//   責務: [require: 条件が偽なら、検査項目名を標準エラーに出して終了させる],
//   引数: [condition: 満たすべき条件] [message: 検査項目名],
//   戻り値: []
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "user model e2e smoke check failed: " << message << '\n';
        std::exit(1);
    }
}

} // namespace

// {
//   責務: [main: 固定データで作成・登録・読込を行い、不正手の後も手番が継続できることを確かめる],
//   処理: [1: 学習して登録する] [2: 登録から読み直す] [3: 不正手は局面を変えず拒否される] [4: 以後4手を交互に指せる],
//   引数: [argv: 固定データのディレクトリと出力先ディレクトリ],
//   戻り値: [exit_code: 成功0、失敗1、引数誤り2]
// }
int main(const int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: user_model_e2e_smoke_test <fixture-dir> <work-dir>\n";
        return 2;
    }
    const fs::path work_dir = argv[2];
    fs::remove_all(work_dir);
    const fs::path fixture_dir = argv[1];

    // 1. 作成して登録し、登録から読み直す。
    kadoka::model_registry::LocalModelRegistry registry(work_dir / "registry");
    const kadoka::user_model_e2e::TrainedModelRecord record =
        kadoka::user_model_e2e::train_and_register(fixture_dir / "move_targets.csv", work_dir / "model", registry);
    require(record.last_loss < record.first_loss, "training loss must decrease");
    const kadoka::model_registry::LocalModelRegistry reopened(work_dir / "registry");
    auto model = kadoka::user_model_e2e::load_registered_engine(reopened, record.manifest.model_id,
                                                                record.manifest.model_version, record.checkpoint);
    require(model != nullptr, "registered model must load");

    // 2. 不正手は TurnStatus::IllegalMove で拒否され、局面は変わらない。
    IllegalFirstEngine black{std::move(model)};
    kadoka::user_model_e2e::FirstLegalEngine white;
    Position position = Position::startpos();
    const std::string before = position.to_sfen();
    const TurnResult rejected = run_engine_turn(black, position);
    require(rejected.status == TurnStatus::IllegalMove, "illegal move must be rejected");
    require(!rejected.next_position.has_value(), "rejected move must not produce a next position");
    require(position.to_sfen() == before, "rejected move must keep the position");

    // 3. 不正手の後も、作成モデルと参照相手が交互に4手指せる。
    for (int ply = 0; ply < 4; ++ply) {
        Engine& mover = (ply % 2 == 0) ? static_cast<Engine&>(black) : static_cast<Engine&>(white);
        const TurnResult turn = run_engine_turn(mover, position);
        require(turn.status == TurnStatus::MoveApplied && turn.next_position.has_value(),
                "play must continue after an illegal move");
        position = *turn.next_position;
    }

    std::cout << "user model e2e smoke: model=" << record.manifest.model_id << "@" << record.manifest.model_version
              << " continued_plies=4\n";
    return 0;
}
