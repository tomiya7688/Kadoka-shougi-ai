#include "kadoka/kirari_policy/kirari_training.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::shogi::kirari {

/*
{
  "責務": { "train_cross_entropy": "教師データの列で、交差エントロピー損失を指定の回数だけ学習する" },
  "処理": [
    "例の列・反復回数・学習率を先に確かめる。教師手の添字が合法手の範囲内かも確かめる",
    "各エポックで例を先頭から順に 1 件ずつ train_ce_step へ渡して重みを更新する",
    "エポックごとに、その間の損失の平均を記録する"
  ],
  "引数": {
    "network": "学習する方策。重みは更新される",
    "examples": "教師データの列。空でないこと",
    "epochs": "反復回数。1 以上",
    "learning_rate": "正の有限値"
  },
  "戻り値": { "epoch_loss": "エポックごとの平均損失の列（長さは epochs）" },
  "副作用": { "network": "重みが更新される" },
  "エラー": { "std::invalid_argument": "例が空、epochs が 0、学習率が不正、個々の例が不正" },
  "補足": [
    "履歴の不正は train_ce_step が検出するため、その時点までの更新は残る",
    "学習データの読込や長時間の反復は含めない。本体の実行は #469 で扱う"
  ]
}
*/
std::vector<double> train_cross_entropy(KirariPolicyNetwork& network,
                                        const std::vector<KirariTrainingExample>& examples, std::uint32_t epochs,
                                        double learning_rate) {
    if (examples.empty()) {
        throw std::invalid_argument("kirari training needs at least one example");
    }
    if (epochs == 0U) {
        throw std::invalid_argument("kirari training epochs must be at least 1");
    }
    if (!std::isfinite(learning_rate) || learning_rate <= 0.0) {
        throw std::invalid_argument("kirari learning_rate must be a positive finite value");
    }
    for (const KirariTrainingExample& example : examples) {
        if (example.moves.empty() || example.target >= example.moves.size()) {
            throw std::invalid_argument("kirari training example target must index a legal move");
        }
    }
    std::vector<double> epoch_loss;
    epoch_loss.reserve(epochs);
    for (std::uint32_t epoch = 0; epoch < epochs; ++epoch) {
        double total = 0.0;
        for (const KirariTrainingExample& example : examples) {
            total +=
                network.train_ce_step(example.position, example.history, example.moves, example.target, learning_rate);
        }
        epoch_loss.push_back(total / static_cast<double>(examples.size()));
    }
    return epoch_loss;
}

} // namespace kadoka::shogi::kirari
