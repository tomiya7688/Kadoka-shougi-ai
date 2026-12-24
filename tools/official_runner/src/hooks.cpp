#include "kadoka/official/hooks.hpp"

#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training/checkpoint_manager.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::official {

/*
{
  "責務": {
    "make_trainer_v1_train_hook": "既存の trainer_v1 を使い、データセット参照から学習して checkpoint の識別子を返す train フックを作る"
  },
  "処理": [
    "dataset_ref を JSON Lines のパスとして trainer_v1 へ取り込む",
    "取り込みが0件なら失敗として例外を送出する",
    "統計を checkpoint_dir の CheckpointManager で latest として保存する"
  ],
  "引数": {
    "checkpoint_dir": "checkpoint の保存先directory"
  },
  "戻り値": {
    "hook": "RunnerHooks::train に渡せる関数"
  }
}
*/
std::function<std::string(const GenerationContext&, const std::string&)>
make_trainer_v1_train_hook(const std::filesystem::path& checkpoint_dir) {
    return [checkpoint_dir](const GenerationContext&, const std::string& dataset_ref) -> std::string {
        if (dataset_ref.empty()) {
            throw std::invalid_argument("dataset reference must not be empty");
        }
        // 学習器は history-aware の既定の keyモードで作る（経路の違いを区別する）
        kadoka::trainer_v1::TrainerV1 trainer(kadoka::trainer_v1::KeyMode::history_aware);
        kadoka::trainer_v1::add_json_lines(trainer, std::filesystem::path(dataset_ref));
        if (trainer.accepted_count() == 0) {
            throw std::runtime_error("training dataset has no accepted samples: " + dataset_ref);
        }
        // checkpoint 保存器は呼び出しごとに作り、保存先の latest を更新する
        kadoka::training::CheckpointManager manager(checkpoint_dir, kTrainerPeriodicKeep);
        const std::filesystem::path saved = kadoka::trainer_v1::save_trainer_checkpoint(manager, trainer, dataset_ref);
        return saved.string();
    };
}

/*
{
  "責務": {
    "make_unconnected_selfplay_hook": "実対局の selfplay 本体が未接続であることを明示する selfplay フックを作る（Issue #69）"
  },
  "処理": [
    "呼び出されると、未接続である旨の例外を送出する"
  ],
  "戻り値": {
    "hook": "RunnerHooks::selfplay に渡せる関数"
  }
}
*/
std::function<std::string(const GenerationContext&)> make_unconnected_selfplay_hook() {
    return [](const GenerationContext&) -> std::string {
        throw std::runtime_error("selfplay hook is not connected to a real match runner (Issue #69)");
    };
}

/*
{
  "責務": {
    "make_unconnected_evaluate_hook": "候補と公式の実対局評価が未接続であることを明示する evaluate フックを作る（Issue #69）"
  },
  "処理": [
    "呼び出されると、未接続である旨の例外を送出する"
  ],
  "戻り値": {
    "hook": "RunnerHooks::evaluate に渡せる関数"
  }
}
*/
std::function<EvaluationPair(const GenerationContext&, const best::ArtifactReference&)>
make_unconnected_evaluate_hook() {
    return [](const GenerationContext&, const best::ArtifactReference&) -> EvaluationPair {
        throw std::runtime_error("evaluate hook is not connected to a real match evaluation (Issue #69)");
    };
}

} // namespace kadoka::official
