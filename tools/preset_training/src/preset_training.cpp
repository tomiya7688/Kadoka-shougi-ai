#include "kadoka/preset_training/preset_training.hpp"

#include <optional>
#include <stdexcept>

namespace kadoka::shogi::preset_training {

// {
//   責務: [run_preset_training: trainable な Preset の学習テンプレートを、Trainer v1 の入口で1回実行し保存する]
// }
PresetTrainingResult run_preset_training(const kadoka::shogi::ai_package::PresetManifest& manifest,
                                         kadoka::shogi::preset_checkpoint::PresetCheckpointStore& store,
                                         const std::filesystem::path& samples, kadoka::trainer_v1::KeyMode mode,
                                         const std::string& dataset_version) {
    // none と fixed は未学習から学習を始められないため、ここで拒否する
    if (manifest.learning != kadoka::shogi::ai_package::LearningMode::trainable)
        throw std::invalid_argument("preset is not trainable: " + manifest.id);
    if (dataset_version.empty())
        throw std::invalid_argument("dataset version must not be empty");

    // 前回の checkpoint があれば続きから学習する。無ければ未学習の学習器から始める
    kadoka::trainer_v1::TrainerV1 trainer(mode);
    const std::optional<std::filesystem::path> previous = store.load();
    if (previous.has_value())
        trainer = kadoka::trainer_v1::load_trainer_checkpoint(*previous, mode, dataset_version);

    // add_json_lines は全件を検査してから取り込むため、不正な行があれば学習器は変わらない
    const std::size_t added = kadoka::trainer_v1::add_json_lines(trainer, samples);
    if (added == 0)
        throw std::invalid_argument("no samples to train: " + samples.string());

    const auto state = kadoka::trainer_v1::build_trainer_checkpoint_state(trainer, dataset_version);
    PresetTrainingResult result;
    result.checkpoint = store.save(state, trainer.accepted_count());
    result.added = added;
    result.total = trainer.accepted_count();
    return result;
}

} // namespace kadoka::shogi::preset_training
