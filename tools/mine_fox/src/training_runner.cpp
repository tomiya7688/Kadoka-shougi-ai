#include "kadoka/mine_fox/training_runner.hpp"

#include <stdexcept>

namespace kadoka::shogi::mine_fox {

TrainingRunnerResult run_training_via_runner(const std::shared_ptr<ExperienceStore>& store,
                                             const TrainingRunnerRequest& request, const Position& opening) {
    // #504: 学習は 1 コア指定の runner 経由に限る。並列化は未対応なので他の値は拒否する。
    if (request.cores != 1) {
        throw std::invalid_argument("training runner accepts exactly one core (#504)");
    }
    if (!store) {
        throw std::invalid_argument("training runner needs an experience store");
    }
    TrainingRunnerResult result;
    result.report = run_self_play(store, request.self_play, opening);
    result.checkpoint = serialize_checkpoint(*store);
    return result;
}

} // namespace kadoka::shogi::mine_fox
