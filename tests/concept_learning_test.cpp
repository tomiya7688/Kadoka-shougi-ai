#include "kadoka/representation_transfer/concept_learning.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {

using namespace kadoka::representation_transfer;

/*
{ "責務": { "require": "条件が偽なら失敗にする" }, "引数": { "ok": "条件", "what": "説明" } }
*/
void require(bool ok, const char* what) {
    if (!ok)
        throw std::runtime_error(what);
}

/*
{
  "責務": { "make_samples": "特徴の先頭2要素から決まる合成データを作る" },
  "引数": { "sign": "value の向き。-1で転移元と逆の関係になる" },
  "戻り値": { "samples": "8件" }
}
*/
std::vector<TrainingSample> make_samples(double sign) {
    std::vector<TrainingSample> samples;
    for (int i = 0; i < 8; ++i) {
        TrainingSample sample;
        sample.features[0] = (i % 2 == 0) ? 1.0 : -1.0;
        sample.features[1] = (i % 4 < 2) ? 0.5 : -0.5;
        sample.value = sign * 0.5 * sample.features[0];
        ConceptWeights target{};
        target[i % 2 == 0 ? 2 : 7] = 1.0;
        sample.concepts = target;
        samples.push_back(sample);
    }
    return samples;
}

/*
{ "責務": { "test_training": "各手法で損失が下がり、同じseedで同じ結果になることを確かめる" } }
*/
void test_training() {
    const auto samples = make_samples(1.0);
    for (const auto method : {TransferMethod::SharedLatentHeads, TransferMethod::AuxiliaryHead,
                              TransferMethod::Contrastive, TransferMethod::Distillation}) {
        TrainingConfig short_config;
        short_config.epochs = 1;
        ConceptModel early(3);
        early.train("shogi", samples, method, short_config);
        ConceptModel model(3);
        model.train("shogi", samples, method, TrainingConfig{}, &early);
        ConceptModel again(3);
        again.train("shogi", samples, method, TrainingConfig{}, &early);
        require(model.evaluate("shogi", samples) < early.evaluate("shogi", samples), "loss must decrease");
        require(model.evaluate("shogi", samples) == again.evaluate("shogi", samples), "must be deterministic");
        if (method == TransferMethod::AuxiliaryHead)
            require(model.predict_concepts(samples[0].features)[2] > 0.5, "concept head must learn");
    }
}

/*
{ "責務": { "test_records": "悪化の判定、全手法の比較、記録の出力と不正入力の拒否を確かめる" } }
*/
void test_records() {
    require(classify_transfer(0.1, 0.2, 0.01) == TransferOutcome::Negative, "worse is negative");
    require(classify_transfer(0.2, 0.1, 0.01) == TransferOutcome::Positive, "better is positive");
    require(classify_transfer(0.1, 0.105, 0.01) == TransferOutcome::Neutral, "small gap is neutral");

    TransferExperiment experiment;
    experiment.source_game = "othello";
    experiment.target_game = "shogi";
    experiment.source_train = make_samples(-1.0);
    experiment.target_train = make_samples(1.0);
    experiment.target_eval = make_samples(1.0);
    experiment.seeds = {1, 2};
    experiment.config.epochs = 3;
    std::ostringstream ledger;
    for (const auto method : {TransferMethod::SharedLatentHeads, TransferMethod::AuxiliaryHead,
                              TransferMethod::Contrastive, TransferMethod::Distillation}) {
        const auto record = run_transfer_experiment(experiment, method);
        require(record.outcome == classify_transfer(record.baseline_loss, record.transfer_loss, record.margin),
                "outcome must match losses");
        require(record.seed_count == 2 && record.negative_seed_count <= 2, "seed counts");
        write_transfer_record(ledger, record);
    }
    TransferRecord negative{"a\"b", "shogi", TransferMethod::Distillation};
    negative.outcome = TransferOutcome::Negative;
    write_transfer_record(ledger, negative);
    require(ledger.str().find("\"source_game\":\"a\\\"b\"") != std::string::npos, "string must be escaped");
    require(ledger.str().find("\"outcome\":\"negative\"") != std::string::npos, "negative must be recorded");

    experiment.seeds.clear();
    bool rejected = false;
    try {
        (void)run_transfer_experiment(experiment, TransferMethod::AuxiliaryHead);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty seeds must be rejected");

    auto broken = make_samples(1.0);
    broken[0].value = std::numeric_limits<double>::quiet_NaN();
    rejected = false;
    try {
        ConceptModel(1).train("shogi", broken, TransferMethod::AuxiliaryHead, TrainingConfig{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN must be rejected");
}

/*
{ "責務": { "test_default_mapping": "5ゲームと8概念が初期の対応表に含まれることを確かめる" } }
*/
void test_default_mapping() {
    const auto table = make_default_concept_mapping();
    require(table.size() == 15, "rule count");
    std::vector<ConceptWeights> all;
    for (const auto& [game, action] :
         {std::pair{"shogi", "drop"}, std::pair{"othello", "x_square"}, std::pair{"mahjong", "riichi"},
          std::pair{"chess", "castle"}, std::pair{"tetris", "hold"}}) {
        const auto found = table.lookup(game, action);
        require(found.has_value(), "game rule must exist");
        all.push_back(*found);
    }
    require(compose_concept_weights(all).has_value(), "rules must compose");
}

} // namespace

/*
{ "責務": { "main": "全試験を実行する" }, "戻り値": { "code": "成功は0、失敗は1" } }
*/
int main() {
    try {
        test_training();
        test_records();
        test_default_mapping();
    } catch (const std::exception& error) {
        std::cerr << "concept_learning_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
