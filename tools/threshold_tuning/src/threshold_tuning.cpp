#include "kadoka/tuning/threshold_tuning.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::tuning {

namespace {

using kadoka::shogi::training::BadMoveCandidateInput;
using kadoka::shogi::training::BadMoveThresholds;
using kadoka::shogi::training::generate_bad_move_labels;
using kadoka::shogi::training::validate_thresholds;

// {
//   責務: [is_known_threshold_name: 閾値の名前が3つの既知の名前のいずれかか判定する],
//   処理: [1: 既知の3名と比べる],
//   引数: [name: 判定する名前],
//   戻り値: [bool: 既知の名前ならtrue]
// }
bool is_known_threshold_name(const std::string_view name) {
    return name == kEvalDropThresholdName || name == kMaterialLossThresholdName || name == kKingSafetyDropThresholdName;
}

// {
//   責務: [filter_inputs: 指定した対局の入力だけを取り出す],
//   処理: [1: 対局識別子が games に含まれる入力を入力順に残す],
//   引数: [inputs: 入力一覧] [games: 昇順に並んだ対局識別子],
//   戻り値: [std::vector<BadMoveCandidateInput>: 絞り込んだ入力]
// }
std::vector<BadMoveCandidateInput> filter_inputs(const std::vector<BadMoveCandidateInput>& inputs,
                                                 const std::vector<std::string>& games) {
    std::vector<BadMoveCandidateInput> filtered;
    for (const auto& input : inputs) {
        if (std::binary_search(games.begin(), games.end(), input.game_id))
            filtered.push_back(input);
    }
    return filtered;
}

// {
//   責務: [filter_truth: 指定した対局の正解だけを取り出す],
//   処理: [1: 対局識別子が games に含まれる正解を残す],
//   引数: [truth: 正解の局面一覧] [games: 昇順に並んだ対局識別子],
//   戻り値: [std::vector<LabeledPosition>: 絞り込んだ正解]
// }
std::vector<LabeledPosition> filter_truth(const std::vector<LabeledPosition>& truth,
                                          const std::vector<std::string>& games) {
    std::vector<LabeledPosition> filtered;
    for (const auto& position : truth) {
        if (std::binary_search(games.begin(), games.end(), position.game_id))
            filtered.push_back(position);
    }
    return filtered;
}

// {
//   責務: [format_number: 有限な数を JSON の数値文字列にする],
//   処理: [1: 有限かを確認する] [2: 往復で同じ値に戻る %.17g で書く],
//   引数: [value: 書く数],
//   戻り値: [std::string: 数値の文字列],
//   エラー: [非有限ならstd::logic_error]
// }
std::string format_number(const double value) {
    if (!std::isfinite(value))
        throw std::logic_error("JSON number must be finite");
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

// {
//   責務: [quote_json: 文字列を JSON の文字列リテラルにする],
//   処理: [1: 引用符と制御文字をエスケープする] [2: 前後を引用符で囲む],
//   引数: [text: 書く文字列],
//   戻り値: [std::string: エスケープ済みの文字列リテラル]
// }
std::string quote_json(const std::string& text) {
    std::string quoted = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            quoted += "\\\"";
            break;
        case '\\':
            quoted += "\\\\";
            break;
        case '\n':
            quoted += "\\n";
            break;
        case '\r':
            quoted += "\\r";
            break;
        case '\t':
            quoted += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                quoted += buffer;
            } else {
                quoted += c;
            }
        }
    }
    quoted += '"';
    return quoted;
}

} // namespace

// {
//   責務: [make_bad_move_threshold_space: 既定閾値の周りに、閾値3つの探索空間を作る],
//   処理: [1: 相対幅と分割数を検査する] [2: 既定値の (1 - 幅) 倍から (1 + 幅) 倍を範囲にする（下限は0で打ち切る）] [3: 3つの閾値を順に並べる],
//   引数: [center: 既定の閾値] [options: 相対幅と分割数],
//   戻り値: [ParameterSpace: 閾値3パラメータの探索空間],
//   エラー: [不正な相対幅・分割数・閾値はinvalid_argument]
// }
ParameterSpace make_bad_move_threshold_space(const BadMoveThresholds& center, const ThresholdSpaceOptions& options) {
    const BadMoveThresholds checked = validate_thresholds(center);
    if (!std::isfinite(options.relative_width) || options.relative_width < 0.0 || options.relative_width >= 1.0)
        throw std::invalid_argument("relative_width must be finite and within [0, 1)");
    if (options.steps == 0)
        throw std::invalid_argument("steps must be at least 1");

    const auto make_spec = [&options](const std::string_view name, const double value) {
        ParameterSpec spec;
        spec.name = std::string(name);
        // 既定値が負にならないよう下限を0で打ち切る
        spec.min = std::max(0.0, value * (1.0 - options.relative_width));
        spec.max = value * (1.0 + options.relative_width);
        spec.steps = options.steps;
        return spec;
    };

    ParameterSpace space;
    space.parameters.push_back(make_spec(kEvalDropThresholdName, checked.eval_drop_threshold_cp));
    space.parameters.push_back(make_spec(kMaterialLossThresholdName, checked.material_loss_threshold));
    space.parameters.push_back(make_spec(kKingSafetyDropThresholdName, checked.king_safety_drop_threshold_cp));
    return space;
}

// {
//   責務: [validate_threshold_space: 探索空間が閾値3つだけで、範囲が非負か検査する],
//   処理: [1: validate_space で名前・範囲・分割数を検査する] [2: パラメータが3つで既知の名前だけか検査する] [3: 下限が0以上か検査する],
//   引数: [space: 検査する探索空間],
//   戻り値: [],
//   エラー: [不正ならinvalid_argument]
// }
void validate_threshold_space(const ParameterSpace& space) {
    validate_space(space);
    if (space.parameters.size() != 3)
        throw std::invalid_argument("threshold space must have exactly three parameters");
    for (const auto& spec : space.parameters) {
        if (!is_known_threshold_name(spec.name))
            throw std::invalid_argument("unknown threshold parameter: " + spec.name);
        if (spec.min < 0.0)
            throw std::invalid_argument("threshold lower bound must be non-negative: " + spec.name);
    }
}

// {
//   責務: [thresholds_from_values: 候補の値から閾値の組を作る],
//   処理: [1: 名前ごとに値を当てはめる] [2: 未知・重複・不足の名前を拒否する] [3: validate_thresholds で検査する],
//   引数: [values: 候補のパラメータ値],
//   戻り値: [BadMoveThresholds: 閾値の組],
//   エラー: [不正な名前・不足・重複・負または非有限の値はinvalid_argument]
// }
BadMoveThresholds thresholds_from_values(const std::vector<ParameterValue>& values) {
    BadMoveThresholds thresholds;
    std::set<std::string_view> seen;
    for (const auto& value : values) {
        if (!is_known_threshold_name(value.name))
            throw std::invalid_argument("unknown threshold parameter: " + value.name);
        if (!seen.insert(value.name).second)
            throw std::invalid_argument("duplicate threshold parameter: " + value.name);
        if (value.name == kEvalDropThresholdName)
            thresholds.eval_drop_threshold_cp = value.value;
        else if (value.name == kMaterialLossThresholdName)
            thresholds.material_loss_threshold = value.value;
        else
            thresholds.king_safety_drop_threshold_cp = value.value;
    }
    if (seen.size() != 3)
        throw std::invalid_argument("all three threshold parameters are required");
    return validate_thresholds(thresholds);
}

// {
//   責務: [split_games: 対局を seed で決まる順に並べ、学習用と検証用に分ける],
//   処理: [1: 対局識別子を重複なく昇順に並べる] [2: mt19937_64(seed) による Fisher-Yates 法で並べ替える]
//        [3: 先頭 floor(件数 × train_ratio) 件を学習用にし、両方が1件以上になるよう丸める] [4: 各側を昇順に整える],
//   引数: [game_ids: 対局識別子の一覧（重複可）] [seed: 分割の seed] [train_ratio: 学習用の割合],
//   戻り値: [GameSplit: 学習用と検証用の対局],
//   エラー: [train_ratio が (0, 1) 外、または対局が2件未満はinvalid_argument]
// }
GameSplit split_games(const std::vector<std::string>& game_ids, const std::uint64_t seed, const double train_ratio) {
    if (!std::isfinite(train_ratio) || train_ratio <= 0.0 || train_ratio >= 1.0)
        throw std::invalid_argument("train_ratio must be finite and within (0, 1)");

    std::vector<std::string> games(game_ids);
    std::sort(games.begin(), games.end());
    games.erase(std::unique(games.begin(), games.end()), games.end());
    if (games.size() < 2)
        throw std::invalid_argument("at least two games are required for a split");

    // std::shuffle は処理系の分布実装に依るため、エンジンの出力だけで並べ替える
    std::mt19937_64 engine(seed);
    for (std::size_t i = games.size() - 1; i > 0; --i) {
        const auto j = static_cast<std::size_t>(engine() % (i + 1));
        std::swap(games[i], games[j]);
    }

    const std::size_t n = games.size();
    auto train_count = static_cast<std::size_t>(std::floor(static_cast<double>(n) * train_ratio));
    train_count = std::clamp<std::size_t>(train_count, 1, n - 1);

    GameSplit split;
    split.train_games.assign(games.begin(), games.begin() + static_cast<std::ptrdiff_t>(train_count));
    split.validation_games.assign(games.begin() + static_cast<std::ptrdiff_t>(train_count), games.end());
    std::sort(split.train_games.begin(), split.train_games.end());
    std::sort(split.validation_games.begin(), split.validation_games.end());
    return split;
}

// {
//   責務: [bad_move_f1: 閾値で出した悪手ラベルの F1（正解ラベルに対する）を求める],
//   処理: [1: 入力から閾値で悪手ラベルを作り、局面の集合にする] [2: 正解の局面の集合と比べ、一致数 tp を数える]
//        [3: F1 = 2tp / (予測数 + 正解数) を求める（分母が0なら0）],
//   引数: [inputs: 悪手候補の入力一覧] [truth: 正解ラベルの局面一覧] [thresholds: 評価する閾値],
//   戻り値: [double: 0以上1以下の F1],
//   エラー: [入力の不正は generate_bad_move_labels と同じ]
// }
double bad_move_f1(const std::vector<BadMoveCandidateInput>& inputs, const std::vector<LabeledPosition>& truth,
                   const BadMoveThresholds& thresholds) {
    std::set<LabeledPosition> predicted;
    for (const auto& label : generate_bad_move_labels(inputs, thresholds))
        predicted.insert(LabeledPosition{label.game_id, label.ply});
    const std::set<LabeledPosition> expected(truth.begin(), truth.end());

    std::size_t true_positive = 0;
    for (const auto& position : predicted) {
        if (expected.count(position) != 0)
            ++true_positive;
    }
    // 2tp / (予測数 + 正解数) は精度と再現率の調和平均に等しい。分母0は正解も予測もない場合で、0とする。
    const std::size_t denominator = predicted.size() + expected.size();
    if (denominator == 0)
        return 0.0;
    return 2.0 * static_cast<double>(true_positive) / static_cast<double>(denominator);
}

// {
//   責務: [select_candidate: 候補を目的関数で評価し、有限な値の中から最良を選ぶ],
//   処理: [1: 各候補の閾値で目的関数を求める] [2: 有限でない候補を失格にして数える] [3: select_best で最良を選ぶ（同点は index が小さい方）],
//   引数: [candidates: 候補一覧] [objective: 目的関数],
//   戻り値: [CandidateSelection: 選択結果（有限な候補がなければ best_index は空）],
//   エラー: [候補の値が閾値として不正ならinvalid_argument]
// }
CandidateSelection select_candidate(const std::vector<CandidateConfig>& candidates,
                                    const ThresholdObjective& objective) {
    CandidateSelection selection;
    for (const auto& candidate : candidates) {
        const double score = objective(thresholds_from_values(candidate.values));
        if (!std::isfinite(score)) {
            ++selection.disqualified_count;
            continue;
        }
        selection.results.push_back(ObjectiveResult{candidate.index, score});
    }

    selection.best_index = select_best(selection.results);
    if (selection.best_index) {
        for (const auto& result : selection.results) {
            if (result.candidate_index == *selection.best_index)
                selection.best_score = result.objective;
        }
    }
    return selection;
}

// {
//   責務: [tune_bad_move_thresholds: 戦略で候補を生成し、学習用で最良を選び、その値の検証用スコアを記録する],
//   処理: [1: 探索空間と入力を検査する] [2: 対局を学習用と検証用に分ける] [3: 戦略で候補を生成する]
//        [4: 学習用の F1 で候補を選ぶ（検証用は使わない）] [5: 選んだ値で検証用の F1 を求め、記録にまとめる],
//   引数: [input: 調整の入力] [strategy: 候補を生成する戦略],
//   戻り値: [ThresholdTuningRecord: 空間・seed・候補数・学習と検証の最良スコア・選んだ値],
//   エラー: [入力・空間の不正、または有限な候補が1件もない場合はinvalid_argument または runtime_error]
// }
ThresholdTuningRecord tune_bad_move_thresholds(const ThresholdTuningInput& input, const TuningStrategy& strategy) {
    validate_threshold_space(input.space);
    if (input.candidate_count == 0)
        throw std::invalid_argument("candidate_count must be at least 1");

    std::vector<std::string> game_ids;
    game_ids.reserve(input.inputs.size());
    for (const auto& item : input.inputs)
        game_ids.push_back(item.game_id);
    const GameSplit split = split_games(game_ids, input.seed, input.train_ratio);

    const auto train_inputs = filter_inputs(input.inputs, split.train_games);
    const auto train_truth = filter_truth(input.truth, split.train_games);
    const auto validation_inputs = filter_inputs(input.inputs, split.validation_games);
    const auto validation_truth = filter_truth(input.truth, split.validation_games);

    const auto candidates = strategy.generate(input.space, input.candidate_count, input.seed);

    // 選択は学習用だけで行う。検証用の結果で選び直さない。
    const CandidateSelection selection = select_candidate(candidates, [&](const BadMoveThresholds& thresholds) {
        return bad_move_f1(train_inputs, train_truth, thresholds);
    });
    if (!selection.best_index)
        throw std::runtime_error("no candidate has a finite objective");

    const auto chosen = std::find_if(candidates.begin(), candidates.end(), [&](const CandidateConfig& candidate) {
        return candidate.index == *selection.best_index;
    });
    if (chosen == candidates.end())
        throw std::logic_error("selected candidate is missing from the generated candidates");

    // 選んだ値の検証用スコアは記録するだけで、選択には使わない。
    const BadMoveThresholds chosen_thresholds = thresholds_from_values(chosen->values);
    const double validation_score = bad_move_f1(validation_inputs, validation_truth, chosen_thresholds);

    ThresholdTuningRecord record;
    record.strategy_name = input.strategy_name;
    record.search_space = input.space;
    record.seed = input.seed;
    record.candidate_count = candidates.size();
    record.disqualified_count = selection.disqualified_count;
    record.train_ratio = input.train_ratio;
    record.train_game_count = split.train_games.size();
    record.validation_game_count = split.validation_games.size();
    record.selected_index = chosen->index;
    record.selected_values = chosen->values;
    record.train_best_score = selection.best_score;
    record.validation_score = validation_score;
    return record;
}

// {
//   責務: [to_json: 閾値調整の記録を JSON 文字列にする（出所を残す）],
//   処理: [1: 目的関数・分割単位・探索空間・seed・件数・選んだ値・スコアを順に書く] [2: 文字列は JSON の規則でエスケープする],
//   引数: [record: 調整の記録],
//   戻り値: [std::string: 1つの JSON オブジェクト],
//   エラー: [有限でない数値はstd::logic_error]
// }
std::string to_json(const ThresholdTuningRecord& record) {
    std::string json = "{\n";
    json += "  \"objective\": \"bad_move_f1\",\n";
    json += "  \"split_unit\": \"game_id\",\n";
    json += "  \"strategy\": " + quote_json(record.strategy_name) + ",\n";
    json += "  \"seed\": " + std::to_string(record.seed) + ",\n";
    json += "  \"candidate_count\": " + std::to_string(record.candidate_count) + ",\n";
    json += "  \"disqualified_count\": " + std::to_string(record.disqualified_count) + ",\n";
    json += "  \"train_ratio\": " + format_number(record.train_ratio) + ",\n";
    json += "  \"train_game_count\": " + std::to_string(record.train_game_count) + ",\n";
    json += "  \"validation_game_count\": " + std::to_string(record.validation_game_count) + ",\n";

    json += "  \"search_space\": [";
    for (std::size_t i = 0; i < record.search_space.parameters.size(); ++i) {
        const auto& spec = record.search_space.parameters[i];
        json += i == 0 ? "\n" : ",\n";
        json += "    {\"name\": " + quote_json(spec.name) + ", \"min\": " + format_number(spec.min) +
                ", \"max\": " + format_number(spec.max) + ", \"steps\": " + std::to_string(spec.steps) + "}";
    }
    json += record.search_space.parameters.empty() ? "],\n" : "\n  ],\n";

    json += "  \"selected_index\": " + std::to_string(record.selected_index) + ",\n";
    json += "  \"selected_values\": {";
    for (std::size_t i = 0; i < record.selected_values.size(); ++i) {
        const auto& value = record.selected_values[i];
        json += i == 0 ? "" : ", ";
        json += quote_json(value.name) + ": " + format_number(value.value);
    }
    json += "},\n";
    json += "  \"train_best_score\": " + format_number(record.train_best_score) + ",\n";
    json += "  \"validation_score\": " + format_number(record.validation_score) + "\n";
    json += "}\n";
    return json;
}

} // namespace kadoka::tuning
