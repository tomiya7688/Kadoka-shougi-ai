#include "kadoka/sabaku/sabaku_checkpoint.hpp"

#include "kadoka/best/manifest.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>

namespace kadoka::sabaku {
namespace {

// {
//   責務: [kTuningFormat: 学習状態の符号化形式の版行。読み書きで同じ文字列を使う],
//   補足: [版が違う形式は復元せず拒否する]
// }
constexpr const char* kTuningFormat = "kadoka.sabaku.tuning.v2";

// {
//   責務: [kTuningDataset: checkpoint の dataset 版。リーグ調整の checkpoint を区別する],
//   補足: [調整の学習データは対局結果のため、この版名で互換性を検査する]
// }
constexpr const char* kTuningDataset = "sabaku_league_v1";

// {
//   責務: [hexfloat_text: 数値を丸めなく読み書きできる hexfloat の文字列にする],
//   処理: [1: 非有限なら invalid_argument にする] [2: %a 形式の文字列にする],
//   引数: [value: 変換する数値],
//   戻り値: [text: hexfloat の文字列],
//   副作用: [なし],
//   エラー: [非有限なら invalid_argument]
// }
std::string hexfloat_text(const double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("tuning state values must be finite");
    std::ostringstream out;
    out << std::hexfloat << value;
    return out.str();
}

// {
//   責務: [parse_count: 10進の非負整数の文字列を対局数やサイクル数の値へ戻す],
//   処理: [1: 先頭が数字であることを確かめる] [2: stoull で読み、全体を読めたか確かめる],
//   引数: [text: 読む文字列],
//   戻り値: [value: 復元した値],
//   副作用: [なし],
//   エラー: [数字でない・読めない場合は runtime_error]
// }
std::size_t parse_count(const std::string& text) {
    if (text.empty() || text.front() < '0' || text.front() > '9')
        throw std::runtime_error("tuning state count is invalid");
    try {
        std::size_t consumed = 0;
        const unsigned long long value = std::stoull(text, &consumed);
        if (consumed != text.size())
            throw std::runtime_error("tuning state count is invalid");
        return static_cast<std::size_t>(value);
    } catch (const std::logic_error&) {
        throw std::runtime_error("tuning state count is invalid");
    }
}

// {
//   責務: [parse_hexfloat: hexfloat の文字列を数値へ戻す],
//   処理: [1: strtod で読む] [2: 全体を読めたか確かめる] [3: 非有限なら拒否する],
//   引数: [text: 読む文字列],
//   戻り値: [value: 復元した数値],
//   副作用: [なし],
//   エラー: [数値として不正なら runtime_error]
// }
double parse_hexfloat(const std::string& text) {
    char* end = nullptr;
    errno = 0;
    const double value = std::strtod(text.c_str(), &end);
    if (text.empty() || end == nullptr || *end != '\0' || errno == ERANGE || !std::isfinite(value))
        throw std::runtime_error("tuning state number is invalid");
    return value;
}

// {
//   責務: [split_lines: 改行区切りの符号化を行ごとに分ける],
//   処理: [1: 末尾の改行を除いて行へ分ける],
//   引数: [text: 符号化された文字列],
//   戻り値: [lines: 行の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line))
        lines.push_back(line);
    return lines;
}

// {
//   責務: [metrics_for: 1サイクルの集計と設定、更新後の採否の基準を checkpoint の metrics へ写す],
//   処理: [1: 全体の対局数・候補勝率・採否・設定値を map に入れる] [2: 更新後の最少対局数と採用の余裕を入れる],
//   引数: [result: リーグ1サイクルの結果] [policy: 更新後の採否の基準],
//   戻り値: [metrics: checkpoint の metrics],
//   副作用: [なし],
//   エラー: [なし]
// }
std::map<std::string, double> metrics_for(const LeagueCycleResult& result, const TuningPolicy& policy) {
    return {
        {"sabaku.games", static_cast<double>(result.update.games)},
        {"sabaku.candidate_rate", result.update.candidate_rate},
        {"sabaku.adopted", result.update.decision == TuningDecision::Adopt ? 1.0 : 0.0},
        {"sabaku.value", result.update.parameter.value},
        {"sabaku.min_games", static_cast<double>(policy.min_games)},
        {"sabaku.adopt_margin", policy.adopt_margin},
    };
}

// {
//   責務: [add_observation: 2つの対局集計を足し合わせる],
//   処理: [1: 勝ち・負け・引き分けをそれぞれ足す],
//   引数: [left: 集計] [right: 加える集計],
//   戻り値: [sum: 合計],
//   副作用: [なし],
//   エラー: [なし]
// }
AbObservation add_observation(const AbObservation& left, const AbObservation& right) {
    return AbObservation{left.wins + right.wins, left.losses + right.losses, left.draws + right.draws};
}

} // namespace

// {
//   責務: [encode_tuning_state: 学習状態を checkpoint の weights へ書く UTF-8 テキストに符号化する。数値は hexfloat で丸めなく保存する],
//   処理: [1: 版の行を書く] [2: 設定名・値・下限・上限・幅・サイクル数を1行ずつ書く] [3: 最少対局数・採用の余裕・累積の集計を1行ずつ書く],
//   引数: [state: 符号化する学習状態],
//   戻り値: [bytes: 符号化した列],
//   副作用: [なし],
//   エラー: [設定名に改行が含まれる、数値が非有限、最少対局数が0、または余裕が範囲外なら invalid_argument]
// }
std::vector<std::uint8_t> encode_tuning_state(const TuningState& state) {
    if (state.parameter.name.find_first_of("\r\n") != std::string::npos)
        throw std::invalid_argument("tuning parameter name must not contain line breaks");
    if (state.policy.min_games == 0)
        throw std::invalid_argument("tuning policy min_games must be at least 1");
    if (!std::isfinite(state.policy.adopt_margin) || state.policy.adopt_margin < 0.0 ||
        state.policy.adopt_margin >= 0.5)
        throw std::invalid_argument("tuning policy adopt_margin must be within [0, 0.5)");
    std::ostringstream out;
    out << kTuningFormat << '\n'
        << state.parameter.name << '\n'
        << hexfloat_text(state.parameter.value) << '\n'
        << hexfloat_text(state.parameter.min_value) << '\n'
        << hexfloat_text(state.parameter.max_value) << '\n'
        << hexfloat_text(state.parameter.step) << '\n'
        << state.cycle << '\n'
        << state.policy.min_games << '\n'
        << hexfloat_text(state.policy.adopt_margin) << '\n'
        << state.evidence.wins << '\n'
        << state.evidence.losses << '\n'
        << state.evidence.draws << '\n';
    const std::string text = out.str();
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

// {
//   責務: [decode_tuning_state: encode_tuning_state の出力から学習状態を復元する],
//   処理: [1: 版の行を確かめる] [2: 行数と各数値を検査する] [3: 設定・基準・累積の集計を復元する],
//   引数: [bytes: 符号化された列],
//   戻り値: [state: 復元した学習状態],
//   副作用: [なし],
//   エラー: [版・行数・数値が不正なら runtime_error]
// }
TuningState decode_tuning_state(const std::vector<std::uint8_t>& bytes) {
    const std::string text(bytes.begin(), bytes.end());
    const std::vector<std::string> lines = split_lines(text);
    if (lines.size() != 12 || lines[0] != kTuningFormat)
        throw std::runtime_error("tuning state format is unsupported");

    TuningState state;
    state.parameter.name = lines[1];
    state.parameter.value = parse_hexfloat(lines[2]);
    state.parameter.min_value = parse_hexfloat(lines[3]);
    state.parameter.max_value = parse_hexfloat(lines[4]);
    state.parameter.step = parse_hexfloat(lines[5]);
    state.cycle = parse_count(lines[6]);
    state.policy.min_games = parse_count(lines[7]);
    state.policy.adopt_margin = parse_hexfloat(lines[8]);
    if (state.policy.min_games == 0 || state.policy.adopt_margin < 0.0 || state.policy.adopt_margin >= 0.5)
        throw std::runtime_error("tuning state policy is invalid");
    state.evidence.wins = parse_count(lines[9]);
    state.evidence.losses = parse_count(lines[10]);
    state.evidence.draws = parse_count(lines[11]);
    return state;
}

// {
//   責務: [tuning_policy_config_hash: 採否の基準から checkpoint の互換用 config hash を作る],
//   処理: [1: 最少対局数と採用の余裕を hexfloat の文字列で map に入れる] [2: compute_config_hash で sha256 hash を作る],
//   引数: [policy: 採否の基準],
//   戻り値: [hash: sha256:形式の config hash],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string tuning_policy_config_hash(const TuningPolicy& policy) {
    const std::map<std::string, std::string> config{
        {"min_games", std::to_string(policy.min_games)},
        {"adopt_margin", hexfloat_text(policy.adopt_margin)},
    };
    return best::compute_config_hash(config);
}

// {
//   責務: [run_and_save_cycle: リーグ1サイクルを行い、調整後の設定を latest に保存する。採用なら best も更新する],
//   処理: [1: 対局数が current の最少対局数以上か検査する] [2: current の設定と採否の基準で run_league_cycle を行う]
//         [3: 累積集計を足し、calibrate_policy で採否の基準を更新する] [4: 集計と設定を metrics に写して save_latest する]
//         [5: 採用（Adopt）なら candidate_rate で consider_best する] [6: 次の状態を返す],
//   引数: [manager: checkpoint の保存先] [current: 現在の学習状態] [request: リーグ1サイクルの入力（parameter と policy は current から写す）] [policy: 互換性の基準（初期値の採否の基準。config hash に使い、実測で変わらない）],
//   戻り値: [next: 調整後の学習状態],
//   副作用: [対局 callback を呼び、checkpoint を保存する],
//   エラー: [対局数が最少対局数未満、または run_league_cycle と checkpoint の検査に違反すると例外を送出する]
// }
TuningState run_and_save_cycle(training::CheckpointManager& manager, const TuningState& current,
                               LeagueCycleRequest request, const TuningPolicy& policy) {
    if (current.policy.min_games == 0)
        throw std::invalid_argument("tuning policy min_games must be at least 1");
    if (request.games < current.policy.min_games)
        throw std::invalid_argument("league cycle games must be at least min_games");
    request.parameter = current.parameter;
    request.policy = current.policy;
    const LeagueCycleResult result = run_league_cycle(request);

    TuningState next;
    next.parameter = result.update.parameter;
    next.cycle = current.cycle + 1;
    next.evidence = add_observation(current.evidence, result.total);
    next.policy = calibrate_policy(current.policy, next.evidence);

    training::CheckpointState state;
    state.epoch = next.cycle;
    state.step = next.cycle;
    state.weights = encode_tuning_state(next);
    state.training_config_hash = tuning_policy_config_hash(policy);
    state.dataset_version = kTuningDataset;
    state.metrics = metrics_for(result, next.policy);

    manager.save_latest(state);
    if (result.update.decision == TuningDecision::Adopt)
        static_cast<void>(manager.consider_best(state, "sabaku.candidate_rate", result.update.candidate_rate, false));
    return next;
}

// {
//   責務: [load_tuning_checkpoint: 保存済みの checkpoint を読み、互換性（基準 policy の hash と版）を検査して学習状態を返す],
//   処理: [1: policy から期待する hash と版を作る] [2: load_checkpoint で検査して読む] [3: weights を decode_tuning_state で復元する],
//   引数: [path: checkpoint のパス] [policy: 採否の基準（互換性の検査に使う）],
//   戻り値: [state: 復元した学習状態],
//   副作用: [ファイルを読む],
//   エラー: [互換性・破損の検査に失敗すると例外を送出する]
// }
TuningState load_tuning_checkpoint(const std::filesystem::path& path, const TuningPolicy& policy) {
    training::CheckpointCompatibility expected;
    expected.training_config_hash = tuning_policy_config_hash(policy);
    expected.dataset_version = kTuningDataset;
    const training::CheckpointState loaded = training::load_checkpoint(path, expected);
    return decode_tuning_state(loaded.weights);
}

// {
//   責務: [resume_from_latest: latest checkpoint があればそこから学習状態を再開する],
//   処理: [1: latest_path が無ければ空を返す] [2: あれば load_tuning_checkpoint で読む],
//   引数: [manager: checkpoint の保存先] [policy: 採否の基準],
//   戻り値: [state: 再開できる学習状態。未保存なら空],
//   副作用: [ファイルを読む],
//   エラー: [読めない・互換性のない checkpoint は例外を送出する]
// }
std::optional<TuningState> resume_from_latest(const training::CheckpointManager& manager, const TuningPolicy& policy) {
    const auto latest = manager.latest_path();
    if (!latest.has_value())
        return std::nullopt;
    return load_tuning_checkpoint(*latest, policy);
}

} // namespace kadoka::sabaku
