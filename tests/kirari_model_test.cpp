#undef NDEBUG
#include "kadoka/kirari_policy/kirari_metrics.hpp"
#include "kadoka/kirari_policy/kirari_model.hpp"
#include "kadoka/kirari_policy/kirari_policy.hpp"
#include "kadoka/kirari_policy/kirari_training.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::kirari;

namespace {

// {
//   責務: [legal_chain: 合法手を先頭から 1 手ずつ進めた局面列を作る（決定的）],
//   引数: [plies: 進める手数],
//   戻り値: [初期局面から始まる局面列]
// }
std::vector<Position> legal_chain(std::size_t plies) {
    std::vector<Position> chain{Position::startpos()};
    for (std::size_t i = 0; i < plies; ++i) {
        const std::vector<Move> moves = generate_legal_moves(chain.back());
        chain.push_back(chain.back().after_move(moves.front()));
    }
    return chain;
}

// {
//   責務: [config_for_test: 試験用の小さな設定を作る],
//   引数: [history_length: 使う遷移数 H],
//   戻り値: [H と隠れ層 8、seed 3、初期重み 0.1 の設定]
// }
KirariPolicyConfig config_for_test(std::uint32_t history_length) {
    KirariPolicyConfig config;
    config.seed = 3;
    config.history_length = history_length;
    config.hidden_dim = 8;
    config.init_scale = 0.1;
    return config;
}

// {
//   責務: [same_logits: 同じ局面・同じ合法手で、2 つの方策の logit が完全に一致するかを判定する],
//   引数: [lhs: 一方の方策] [rhs: もう一方の方策] [position: 現局面] [history: 履歴],
//   戻り値: [全ての logit が一致すれば true]
// }
bool same_logits(const KirariPolicyNetwork& lhs, const KirariPolicyNetwork& rhs, const Position& position,
                 const std::vector<Position>& history) {
    const std::vector<Move> moves = generate_legal_moves(position);
    const std::span<const Position> view(history);
    return lhs.score_moves(position, view, moves) == rhs.score_moves(position, view, moves);
}

// {
//   責務: [scratch_path: 試験用の一時ファイルの場所を作る],
//   引数: [name: ファイル名],
//   戻り値: [TMPDIR 配下の絶対パス]
// }
std::string scratch_path(const std::string& name) {
    return (std::filesystem::temp_directory_path() / ("kirari_model_test_" + name)).string();
}

// {
//   責務: [write_text: 指定の内容をファイルへ書く],
//   引数: [path: 書き込み先] [text: 内容],
//   副作用: [path のファイルを作るか置き換える]
// }
void write_text(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

// {
//   責務: [replace_first: 文字列の最初の一致を別の文字列へ置き換える],
//   引数: [text: 対象の文字列] [from: 探す語] [to: 置き換える語],
//   戻り値: [置き換えた文字列。一致が無ければ例外]
// }
std::string replace_first(std::string text, const std::string& from, const std::string& to) {
    const std::size_t at = text.find(from);
    if (at == std::string::npos) {
        throw std::logic_error("fixture text not found");
    }
    text.replace(at, from.size(), to);
    return text;
}

} // namespace

int main() {
    const Position start = Position::startpos();
    const std::vector<Position> start_history{start};

    // 重みは書式へ書いて読み戻すと、値も推論結果も完全に一致する
    {
        const KirariPolicyConfig config = config_for_test(2);
        const KirariPolicyNetwork network(config);
        const KirariModelFile model{"v1", network.export_weights()};
        const KirariModelFile parsed = parse_model(serialize_model(model));
        assert(parsed.model_version == "v1");
        assert(parsed.weights.history_length == 2U);
        assert(parsed.weights.hidden_dim == 8U);
        assert(parsed.weights.input_dim == input_dimension(2));
        assert(parsed.weights.w_input == model.weights.w_input);
        assert(parsed.weights.w_move == model.weights.w_move);
        assert(parsed.weights.bias == model.weights.bias);
        assert(parsed.weights.out == model.weights.out);

        KirariPolicyConfig other = config;
        other.seed = 99;
        KirariPolicyNetwork different(other);
        assert(!same_logits(network, different, start, start_history));
        different.import_weights(parsed.weights);
        assert(same_logits(network, different, start, start_history));
    }

    // 保存したファイルは読込で版と重みを取り戻し、設定が違えば fallback する
    {
        const KirariPolicyConfig config = config_for_test(2);
        KirariPolicyNetwork trained(config);
        const std::vector<Position> chain = legal_chain(2);
        std::vector<KirariTrainingExample> examples;
        for (std::size_t i = 0; i < chain.size(); ++i) {
            KirariTrainingExample example;
            example.position = chain[i];
            example.history.assign(chain.begin(), chain.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            example.moves = generate_legal_moves(chain[i]);
            example.target = (i * 3U) % example.moves.size();
            examples.push_back(example);
        }
        static_cast<void>(train_cross_entropy(trained, examples, 3, 0.05));

        const std::string path = scratch_path("saved.kirari");
        save_model_file(path, KirariModelFile{"v2", trained.export_weights()});
        const KirariModelLoad loaded = load_model_or_fallback(path, config);
        assert(loaded.loaded);
        assert(loaded.model_version == "v2");
        assert(loaded.reason.empty());
        assert(same_logits(trained, loaded.network, start, start_history));
        assert(!std::filesystem::exists(path + ".tmp"));

        // 保存済みの重みを読み、設定の H が違う時は fallback して理由を残す
        const KirariModelLoad wrong_history = load_model_or_fallback(path, config_for_test(3));
        assert(!wrong_history.loaded);
        assert(wrong_history.model_version.empty());
        assert(wrong_history.reason.find("history_length") != std::string::npos);
        assert(same_logits(KirariPolicyNetwork(config_for_test(3)), wrong_history.network, start, start_history));

        // ファイルが無い時は fallback し、理由を残す
        const KirariModelLoad missing = load_model_or_fallback(scratch_path("missing.kirari"), config);
        assert(!missing.loaded);
        assert(!missing.reason.empty());
        assert(same_logits(KirariPolicyNetwork(config), missing.network, start, start_history));

        // 書式が壊れていれば fallback し、理由を残す
        const std::string corrupt = scratch_path("corrupt.kirari");
        write_text(corrupt, "not a model");
        const KirariModelLoad broken = load_model_or_fallback(corrupt, config);
        assert(!broken.loaded);
        assert(!broken.reason.empty());
        assert(same_logits(KirariPolicyNetwork(config), broken.network, start, start_history));

        // 数値が有限でない、件数が違う、末尾に余分な語がある書式は読まない
        const std::string text = serialize_model(KirariModelFile{"v3", KirariPolicyNetwork(config).export_weights()});
        const auto rejects = [](const std::string& broken_text) {
            bool threw = false;
            try {
                static_cast<void>(parse_model(broken_text));
            } catch (const std::runtime_error&) {
                threw = true;
            }
            return threw;
        };
        assert(rejects(replace_first(text, "model_version v3", "model_version v3 extra")));
        assert(rejects(replace_first(text, "bias 8", "bias 9")));
        assert(rejects(text + "extra\n"));
        assert(rejects(replace_first(text, "kirari_model 1", "kirari_model 2")));
        std::string with_nan = text;
        const std::size_t bias_at = with_nan.find("bias ");
        const std::size_t value_at = with_nan.find('\n', bias_at) + 1U;
        with_nan.replace(value_at, with_nan.find(' ', value_at) - value_at, "nan");
        assert(rejects(with_nan));

        std::remove(path.c_str());
        std::remove(corrupt.c_str());
    }

    // 取り込みは形と値を検査し、失敗した時は重みを変えない
    {
        const KirariPolicyConfig config = config_for_test(1);
        KirariPolicyNetwork network(config);
        const KirariWeights before = network.export_weights();

        KirariWeights bad_shape = before;
        bad_shape.bias.pop_back();
        bool threw = false;
        try {
            network.import_weights(bad_shape);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);

        KirariWeights bad_value = before;
        bad_value.out[0] = std::nan("");
        threw = false;
        try {
            network.import_weights(bad_value);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
        assert(network.export_weights().out == before.out);
        assert(network.export_weights().w_input == before.w_input);
    }

    // 版の追加・ロールバック・記録
    {
        KirariModelVersions versions;
        bool threw = false;
        try {
            static_cast<void>(versions.active_version());
        } catch (const std::logic_error&) {
            threw = true;
        }
        assert(threw);

        const KirariPolicyConfig config = config_for_test(0);
        const KirariWeights first = KirariPolicyNetwork(config).export_weights();
        KirariPolicyConfig next_config = config;
        next_config.seed = 42;
        const KirariWeights second = KirariPolicyNetwork(next_config).export_weights();
        versions.publish("v1", first);
        versions.publish("v2", second);
        assert(versions.active_version() == "v2");
        assert(versions.active_weights().w_input == second.w_input);

        threw = false;
        try {
            versions.publish("v2", first);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);

        assert(versions.rollback());
        assert(versions.active_version() == "v1");
        assert(versions.active_weights().w_input == first.w_input);
        assert(!versions.rollback());
        assert(versions.active_version() == "v1");

        const std::vector<KirariModelEvent>& events = versions.events();
        assert(events.size() == 4U);
        assert(events[0].action == "publish" && events[0].model_version == "v1");
        assert(events[1].action == "publish" && events[1].model_version == "v2");
        assert(events[2].action == "rollback" && events[2].model_version == "v1");
        assert(events[3].action == "rollback_refused" && events[3].model_version == "v1");
    }

    // 推論時間の p50 と p95、計測の回数
    {
        std::vector<double> millis;
        for (int i = 1; i <= 20; ++i) {
            millis.push_back(static_cast<double>(i));
        }
        const KirariLatencySummary summary = summarize_latency(millis);
        assert(summary.samples == 20U);
        assert(summary.p50_ms == 10.0);
        assert(summary.p95_ms == 19.0);

        bool threw = false;
        try {
            static_cast<void>(summarize_latency({}));
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);

        std::size_t calls = 0;
        const std::vector<double> measured = measure_latency_ms([&calls]() { ++calls; }, 5);
        assert(calls == 5U);
        assert(measured.size() == 5U);
        for (const double value : measured) {
            assert(std::isfinite(value) && value >= 0.0);
        }
    }

    // モデルサイズとメモリは形から求まり、保存形式の大きさと一致する
    {
        const KirariPolicyConfig config = config_for_test(0);
        const KirariModelFile model{"v1", KirariPolicyNetwork(config).export_weights()};
        assert(model_size_bytes(model) == serialize_model(model).size());
        assert(model_size_bytes(model) > 0U);
        const std::size_t input = input_dimension(0);
        const std::size_t expected = (8U * input + 8U * kMoveInputDim + 8U + 8U) * sizeof(double);
        assert(weights_memory_bytes(model.weights) == expected);
        const std::optional<std::size_t> resident = process_resident_bytes();
        if (resident.has_value()) {
            assert(*resident > 0U);
        }
    }

    // 対局結果からの集計（対局の実行はしない）
    {
        const std::vector<KirariGameRecord> games{
            {KirariGameResult::Win, 10, 1, 0},
            {KirariGameResult::Draw, 10, 0, 0},
            {KirariGameResult::Loss, 10, 2, 0},
            {KirariGameResult::Win, 10, 0, 0},
        };
        const KirariMatchMetrics metrics = summarize_match(games);
        assert(metrics.games == 4U);
        assert(std::abs(metrics.win_rate - 0.625) < 1e-12);
        assert(std::abs(metrics.serious_blunder_rate - 0.075) < 1e-12);
        assert(metrics.illegal_move_rate == 0.0);

        bool threw = false;
        try {
            static_cast<void>(summarize_match({{KirariGameResult::Win, 3, 4, 0}}));
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
    }

    // 小さな合成データで教師 CE の損失が下がり、同じ条件なら同じ結果になる
    {
        const KirariPolicyConfig config = config_for_test(2);
        const std::vector<Position> chain = legal_chain(4);
        std::vector<KirariTrainingExample> examples;
        for (std::size_t i = 0; i < 4; ++i) {
            KirariTrainingExample example;
            example.position = chain[i];
            example.history.assign(chain.begin(), chain.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            example.moves = generate_legal_moves(chain[i]);
            example.target = (i * 7U) % example.moves.size();
            examples.push_back(example);
        }

        KirariPolicyNetwork first(config);
        const std::vector<double> losses = train_cross_entropy(first, examples, 40, 0.5);
        assert(losses.size() == 40U);
        for (const double loss : losses) {
            assert(std::isfinite(loss) && loss >= 0.0);
        }
        assert(losses.back() < losses.front());

        KirariPolicyNetwork second(config);
        const std::vector<double> repeat = train_cross_entropy(second, examples, 40, 0.5);
        assert(repeat == losses);
        assert(same_logits(first, second, chain[0], {chain[0]}));

        // 不正な入力は学習前に拒否し、重みを変えない
        const KirariWeights before = first.export_weights();
        bool threw = false;
        try {
            static_cast<void>(train_cross_entropy(first, examples, 0, 0.5));
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
        threw = false;
        try {
            const std::vector<Position> start_only{chain[0]};
            static_cast<void>(first.train_ce_step(chain[0], start_only, generate_legal_moves(chain[0]), 0, 0.0));
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
        assert(first.export_weights().w_move == before.w_move);

        // 設定と合わない局面の重みで、エンジンを作ると拒否する
        threw = false;
        try {
            KirariPolicyEngine rejected(config_for_test(3), KirariPolicyNetwork(config));
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
        KirariPolicyEngine engine(config, first);
        const SearchResult result = engine.search(chain[0], SearchLimits{});
        bool legal = false;
        for (const Move& move : generate_legal_moves(chain[0])) {
            legal =
                legal || (move.to == result.best_move.to && move.from == result.best_move.from &&
                          move.drop_piece == result.best_move.drop_piece && move.promote == result.best_move.promote);
        }
        assert(legal);
    }

    return 0;
}
