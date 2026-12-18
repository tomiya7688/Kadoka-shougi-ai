#include "kadoka/attack.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/obake_kadoka/kadoka_balance.hpp"
#include "kadoka/obake_kadoka/kadoka_engine.hpp"
#include "kadoka/obake_maru/maru_config.hpp"
#include "kadoka/obake_maru/maru_engine.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_kadoka;
using namespace kadoka::shogi::runtime;
using namespace kadoka::shogi::obake_maru;

namespace {

/* {
  "責務": { "wilson_lower": "勝率の95%ウィルソン下限を返す（勝ち越しの判定用）" },
  "引数": { "wins": "勝ち数", "trials": "決着した対局数" },
  "戻り値": { "lower": "下限（対局数0なら0）" }
} */
double wilson_lower(std::size_t wins, std::size_t trials) {
    if (trials == 0U) {
        return 0.0;
    }
    const double z = 1.959963984540054;
    const double n = static_cast<double>(trials);
    const double p = static_cast<double>(wins) / n;
    const double denom = 1.0 + z * z / n;
    const double center = p + z * z / (2.0 * n);
    const double margin = z * std::sqrt(p * (1.0 - p) / n + z * z / (4.0 * n * n));
    return (center - margin) / denom;
}

/* {
  "責務": { "MaruHeadless": "まるを headless 対局の Engine として動かす。拒否された提案は、同じ局面での再呼び出しで拒否記録へ入れる（run_maru_turn と同じ扱い）" },
  "処理": [
    "直前の提案と同じ局面で呼ばれたら、その提案を拒否として MaruEngine::report_rejection へ渡す",
    "MaruEngine::search の結果を返し、Move なら次の拒否判定のために保存する"
  ],
  "フィールド": {
    "engine_": "まるの本体",
    "pending_": "直前の提案（局面と手）。拒否の判定に使う"
  },
  "補足": ["Core の判定（合法性）は run_headless_match の中で行う。ここでは拒否の記録だけを扱う"]
} */
class MaruHeadless final : public Engine {
  public:
    /* {
      "責務": { "MaruHeadless": "まるの設定を受け取り、本体を作る" },
      "引数": { "config": "まるの設定" }
    } */
    explicit MaruHeadless(MaruConfig config) : engine_(config) {}

    /* {
      "責務": { "name": "エンジン名を返す" },
      "戻り値": { "name": "obake_maru" }
    } */
    [[nodiscard]] std::string name() const override {
        return engine_.name();
    }

    /* {
      "責務": { "search": "まるに1手を提案させ、直前の提案が拒否されていれば拒否を記録してから提案する" },
      "引数": { "position": "局面", "limits": "探索の制限" },
      "戻り値": { "result": "まるの提案" },
      "副作用": { "MaruEngine": "拒否の記録を増やす" }
    } */
    [[nodiscard]] std::uint64_t rejections() const noexcept {
        return rejections_;
    }

    [[nodiscard]] std::uint64_t rejections_in_check() const noexcept {
        return rejections_in_check_;
    }

    [[nodiscard]] std::uint64_t proposals_in_check() const noexcept {
        return proposals_in_check_;
    }

    [[nodiscard]] std::uint64_t proposals() const noexcept {
        return proposals_;
    }

    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        if (pending_.has_value() && pending_->first.to_sfen() == position.to_sfen()) {
            engine_.report_rejection(pending_->first, pending_->second);
            ++rejections_;
            if (is_in_check(pending_->first, pending_->first.side_to_move())) {
                ++rejections_in_check_;
            }
        }
        ++proposals_;
        if (is_in_check(position, position.side_to_move())) {
            ++proposals_in_check_;
        }
        SearchResult result = engine_.search(position, limits);
        if (result.action == EngineAction::Move) {
            pending_ = std::make_pair(position, result.best_move);
        } else {
            pending_.reset();
        }
        return result;
    }

  private:
    MaruEngine engine_;
    std::optional<std::pair<Position, Move>> pending_{};
    std::uint64_t rejections_{0};
    std::uint64_t rejections_in_check_{0};
    std::uint64_t proposals_in_check_{0};
    std::uint64_t proposals_{0};
};

} // namespace

/* {
  "責務": { "main": "かどかとおばけ まる（#203）を固定条件で対局させ、勝敗・停止数・違法手の件数を標準出力へ書く" },
  "処理": [
    "先後を交互にして指定局数の対局を行う（かどかの seed は局ごとに変える）",
    "固定条件: 最大手数 512（Runtime の既定）、拒否後の再試行 3 回、時計なし、探索制限なし",
    "かどかの勝ち・負け・引き分け・未決着と違法手の件数を数える",
    "95%ウィルソン下限を付けて出力する"
  ],
  "引数": {
    "argv[1]": "対局数（既定 200）",
    "argv[2]": "遮蔽の見落とし確率（省略時は既定値）",
    "argv[3]": "王手の知覚（1 で有効、0 で無効。省略時は既定値）"
  },
  "戻り値": { "exit_code": "正常終了なら0" },
  "副作用": { "標準出力": "集計を書く" },
  "補足": ["勝率の数値は実行環境に依存しないが、まるの seed と Kadoka の seed を固定して再現する"]
} */
/* {
  "責務": { "apply_override": "key=value の指定を、かどかの設定の該当項目へ書く（調整の比較用）" },
  "処理": ["既知の項目名だけを受け付け、値を整数として書く", "未知の項目名は例外にする"],
  "引数": { "config": "書き換える設定", "key": "項目名", "value": "値（整数。真偽は 0 か 1）" },
  "エラー": { "std::invalid_argument": "未知の項目名のとき" }
} */
void apply_override(KadokaConfig& config, const std::string& key, long long value) {
    if (key == "occlusion_miss_per_10000") {
        config.occlusion_miss_per_10000 = static_cast<std::uint32_t>(value);
    } else if (key == "exploration_per_10000") {
        config.exploration_per_10000 = static_cast<std::uint32_t>(value);
    } else if (key == "exploration_budget") {
        config.exploration_budget = static_cast<std::uint32_t>(value);
    } else if (key == "candidate_limit") {
        config.candidate_limit = static_cast<std::uint32_t>(value);
    } else if (key == "distraction_enabled") {
        config.distraction_enabled = value != 0;
    } else if (key == "distraction_rate_per_10000") {
        config.distraction_rate_per_10000 = static_cast<std::uint32_t>(value);
    } else if (key == "episode_memory_enabled") {
        config.episode_memory_enabled = value != 0;
    } else if (key == "check_awareness_enabled") {
        config.check_awareness_enabled = value != 0;
    } else if (key == "mobility_weight") {
        config.mobility_weight = static_cast<std::int32_t>(value);
    } else if (key == "material_weight") {
        config.material_weight = static_cast<std::int32_t>(value);
    } else if (key == "king_guard_weight") {
        config.king_guard_weight = static_cast<std::int32_t>(value);
    } else if (key == "capture_weight") {
        config.capture_weight = static_cast<std::int32_t>(value);
    } else if (key == "memory_weight") {
        config.memory_weight = static_cast<std::int32_t>(value);
    } else if (key == "noise_amplitude") {
        config.noise_amplitude = static_cast<std::int32_t>(value);
    } else if (key == "check_bonus") {
        config.check_bonus = static_cast<std::int32_t>(value);
    } else if (key == "king_exposure_penalty") {
        config.king_exposure_penalty = static_cast<std::int32_t>(value);
    } else if (key == "uchifuzume_penalty") {
        config.uchifuzume_penalty = static_cast<std::int32_t>(value);
    } else {
        throw std::invalid_argument("未知の設定項目: " + key);
    }
}

int main(int argc, char** argv) {
    const std::size_t games = argc > 1 ? static_cast<std::size_t>(std::strtoull(argv[1], nullptr, 10)) : 200U;
    // 省略時は既定の遮蔽見落とし確率（KadokaConfig の既定値）を使う
    const bool override_miss = argc > 2;
    const auto miss = static_cast<std::uint32_t>(override_miss ? std::strtoul(argv[2], nullptr, 10) : 0UL);
    // 王手の知覚の切り替え（比較の原因分析用）。省略時は既定値
    // 4 番目以降は key=value の設定上書き（調整の比較用。既定値は変えない）
    std::vector<std::pair<std::string, long long>> overrides;
    // seed_base は両者の seed に加える基点（held-out 測定用。既定 0）。測定前に決めた値だけを使う（#216）
    std::uint64_t seed_base = 0;
    // seed_banks は複数の seed 基点（カンマ区切り）。基点ごとに games 局ずつ対局し、まとめて釣り合い指標を出す（#216 の完了条件 24）
    std::vector<std::uint64_t> seed_banks;
    for (int index = 4; index < argc; ++index) {
        const std::string arg = argv[index];
        const auto eq = arg.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        if (arg.substr(0, eq) == "seed_base") {
            seed_base = std::strtoull(arg.substr(eq + 1).c_str(), nullptr, 10);
            continue;
        }
        if (arg.substr(0, eq) == "seed_banks") {
            // カンマ区切りの基点を読む。空の項目は無視する
            const std::string list = arg.substr(eq + 1);
            std::size_t start = 0;
            while (start <= list.size()) {
                const std::size_t comma = list.find(',', start);
                const std::string item =
                    list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                if (!item.empty()) {
                    seed_banks.push_back(std::strtoull(item.c_str(), nullptr, 10));
                }
                if (comma == std::string::npos) {
                    break;
                }
                start = comma + 1;
            }
            continue;
        }
        overrides.emplace_back(arg.substr(0, eq), std::stoll(arg.substr(eq + 1)));
    }
    const bool override_check = argc > 3;
    const bool check_awareness = override_check ? std::strtoul(argv[3], nullptr, 10) != 0UL : true;
    if (seed_banks.empty()) {
        seed_banks.push_back(seed_base);
    }
    // 設定の上書き（遮蔽、王手の知覚、key=value）をかどかの設定へ書く。対局と釣り合い指標で同じ設定を使う
    const auto apply_settings = [&](KadokaConfig& config) {
        if (override_miss) {
            config.occlusion_miss_per_10000 = miss;
        }
        if (override_check) {
            config.check_awareness_enabled = check_awareness;
        }
        for (const auto& [key, value] : overrides) {
            apply_override(config, key, value);
        }
    };

    MatchLimits limits{};
    limits.max_plies = 512;
    limits.max_engine_attempts_per_turn = 3;

    std::size_t wins = 0;
    std::size_t losses = 0;
    std::size_t draws = 0;
    std::size_t unresolved_ply_limit = 0;
    // 千日手・同一局面の再現などで再対局（ReplayRequired）になった局。勝敗に数えない（#216）
    std::size_t replay_required = 0;
    // 再対局の内訳（千日手と無駄な手の反復を区別する）
    std::size_t replay_repetition = 0;
    std::size_t replay_impasse = 0;
    std::size_t unresolved_kadoka_stopped = 0;
    std::size_t unresolved_maru_stopped = 0;
    std::uint64_t kadoka_illegal = 0;
    std::uint64_t maru_illegal = 0;
    std::uint64_t accepted_plies_total = 0;
    std::uint64_t maru_illegal_in_check = 0;
    std::uint64_t maru_proposals_in_check = 0;
    std::uint64_t maru_proposals = 0;
    std::uint64_t kadoka_proposals = 0;

    // 釣り合い指標の入力。局ごとに seed、先後、結果を入れる（#216 の完了条件 24）
    std::vector<BalanceGame> balance_games;
    const std::size_t total_games = games * seed_banks.size();
    for (std::size_t index = 0; index < total_games; ++index) {
        const std::size_t game = index % games;
        const std::uint64_t bank_base = seed_banks[index / games];
        KadokaConfig config{};
        config.seed = game + 1U + bank_base;
        apply_settings(config);
        KadokaEngine kadoka(config);
        // まるの seed も局ごとに変える（既定 seed の固定を避ける）
        MaruConfig maru_config{};
        maru_config.seed = game + 1000U + bank_base;
        MaruHeadless maru(maru_config);

        // 先後を交互にする。偶数局はかどかが先手
        const bool kadoka_black = game % 2U == 0U;
        Engine& black = kadoka_black ? static_cast<Engine&>(kadoka) : static_cast<Engine&>(maru);
        Engine& white = kadoka_black ? static_cast<Engine&>(maru) : static_cast<Engine&>(kadoka);

        const MatchResult match = run_headless_match(black, white, Position::startpos(), limits);
        accepted_plies_total += match.accepted_moves.size();
        maru_illegal += maru.rejections();
        maru_illegal_in_check += maru.rejections_in_check();
        maru_proposals_in_check += maru.proposals_in_check();
        maru_proposals += maru.proposals();
        kadoka_illegal += kadoka.stats().illegal;
        kadoka_proposals += kadoka.stats().proposals;

        const Color kadoka_color = kadoka_black ? Color::Black : Color::White;
        // 釣り合い指標用の分類（既定は最大手数の未決着）
        BalanceOutcome outcome = BalanceOutcome::PlyLimit;
        if (match.outcome.result == GameResult::Draw) {
            ++draws;
            outcome = BalanceOutcome::Draw;
        } else if (match.outcome.winner.has_value()) {
            if (*match.outcome.winner == kadoka_color) {
                ++wins;
                outcome = BalanceOutcome::KadokaWin;
            } else {
                ++losses;
                outcome = BalanceOutcome::KadokaLoss;
            }
        } else if (match.outcome.result == GameResult::ReplayRequired) {
            ++replay_required;
            outcome = BalanceOutcome::Replay;
            if (match.outcome.reason == GameEndReason::Repetition) {
                ++replay_repetition;
            } else if (match.outcome.reason == GameEndReason::Impasse) {
                ++replay_impasse;
            }
        } else if (match.outcome.reason == GameEndReason::PlyLimit) {
            ++unresolved_ply_limit;
        } else if (match.stopped_side.has_value()) {
            // 合法手を出せずに試行上限で止まった側を記録する
            if (*match.stopped_side == kadoka_color) {
                ++unresolved_kadoka_stopped;
                outcome = BalanceOutcome::KadokaStop;
            } else {
                ++unresolved_maru_stopped;
                outcome = BalanceOutcome::OpponentStop;
            }
        }
        balance_games.push_back(BalanceGame{config.seed, kadoka_black, outcome});
    }

    // 決着済みだけの勝率（判定の主指標）と、試行上限で止まった側（かどか）を負けとした場合の勝率（参考）
    const std::size_t decided = wins + losses;
    const double win_rate = decided == 0U ? 0.0 : static_cast<double>(wins) / static_cast<double>(decided);
    const std::size_t as_loss = losses + unresolved_kadoka_stopped;
    const std::size_t as_loss_decided = wins + as_loss;
    const double win_rate_attempt_as_loss =
        as_loss_decided == 0U ? 0.0 : static_cast<double>(wins) / static_cast<double>(as_loss_decided);
    std::cout << "obake_kadoka vs obake_maru: games=" << total_games << " kadoka_wins=" << wins
              << " kadoka_losses=" << losses << " draws=" << draws << " seed_base=" << seed_base
              << " replay_required=" << replay_required << " replay_repetition=" << replay_repetition
              << " replay_impasse=" << replay_impasse << " unresolved_ply_limit=" << unresolved_ply_limit
              << " unresolved_kadoka_attempt_stop=" << unresolved_kadoka_stopped
              << " unresolved_maru_attempt_stop=" << unresolved_maru_stopped << " win_rate_decided=" << win_rate
              << " wilson95_lower_decided=" << wilson_lower(wins, decided)
              << " win_rate_attempt_stop_as_loss=" << win_rate_attempt_as_loss
              << " wilson95_lower_attempt_stop_as_loss=" << wilson_lower(wins, as_loss_decided)
              << " kadoka_illegal=" << kadoka_illegal << " kadoka_proposals=" << kadoka_proposals
              << " maru_illegal=" << maru_illegal << " maru_proposals=" << maru_proposals
              << " accepted_plies_total=" << accepted_plies_total << " maru_illegal_in_check=" << maru_illegal_in_check
              << " maru_proposals_in_check=" << maru_proposals_in_check
              << " occlusion_miss_per_10000=" << (override_miss ? miss : KadokaConfig{}.occlusion_miss_per_10000)
              << " check_awareness="
              << (override_check ? (check_awareness ? 1 : 0) : (KadokaConfig{}.check_awareness_enabled ? 1 : 0))
              << " limits=max_plies512,attempts3,no_clock,no_search_limit\n";

    // 釣り合い指標（seed 基点をまたいだ合計。設定の識別値は既定の seed を除いた設定で付ける）
    if (!balance_games.empty()) {
        KadokaConfig report_config{};
        apply_settings(report_config);
        const BalanceReport balance = compute_balance_report(balance_games, report_config);
        std::cout << "balance: games=" << balance.games << " decided=" << balance.decided
                  << " win_rate_decided=" << balance.win_rate_decided
                  << " wilson95_lower_decided=" << balance.wilson_lower_decided
                  << " black_win_rate=" << balance.black_win_rate << " white_win_rate=" << balance.white_win_rate
                  << " seed_banks=" << seed_banks.size() << " distinct_seeds=" << balance.distinct_seeds
                  << " config_hash=" << balance.config_hash << "\n";
    }
    return 0;
}
