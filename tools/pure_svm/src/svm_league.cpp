#include "kadoka/svm/svm_league.hpp"

#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::svm {

namespace {

/*
{
  "責務": { "result_name": "対局結果を保存用の名前にする" },
  "引数": { "result": "対局結果" },
  "戻り値": { "name": "固定名" }
}
*/
const char* result_name(runtime::GameResult result) {
    switch (result) {
    case runtime::GameResult::BlackWin:
        return "black_win";
    case runtime::GameResult::WhiteWin:
        return "white_win";
    case runtime::GameResult::Draw:
        return "draw";
    case runtime::GameResult::ReplayRequired:
        return "replay_required";
    case runtime::GameResult::Unresolved:
        return "unresolved";
    }
    return "unknown";
}

/*
{
  "責務": { "exact_text": "浮動小数を丸めずに保存用の文字列へ写す" },
  "引数": { "value": "写す値" },
  "戻り値": { "text": "hexfloat 形式の文字列" },
  "補足": ["10 進の表示では桁が落ちるため、モデルの同一性の判定には hexfloat を使う（#479）"]
}
*/
std::string exact_text(double value) {
    std::ostringstream out;
    out << std::hexfloat << value;
    return out.str();
}

/*
{
  "責務": { "model_digest_text": "モデルの係数を全て連結し、個体の同一性を表す文字列を作る" },
  "引数": { "model": "対象の学習済みモデル" },
  "戻り値": { "text": "カーネル・次元・標準化器・係数を含む連結文字列" },
  "補足": ["連結文字列は compute_config_hash に渡して SHA-256 にする"]
}
*/
std::string model_digest_text(const SvmModel& model) {
    std::ostringstream out;
    out << (model.kernel == KernelKind::Linear ? "linear" : "rbf") << ';' << kBoardFeatureDimension << ';';
    out << exact_text(model.bias) << ';' << exact_text(model.gamma) << ';';
    for (const double value : model.standardizer.mean()) {
        out << exact_text(value) << ',';
    }
    out << ';';
    for (const double value : model.standardizer.scale()) {
        out << exact_text(value) << ',';
    }
    out << ';';
    for (const double value : model.weights) {
        out << exact_text(value) << ',';
    }
    out << ';';
    for (const std::vector<double>& support : model.support_vectors) {
        for (const double value : support) {
            out << exact_text(value) << ',';
        }
        out << '|';
    }
    out << ';';
    for (const double value : model.dual_coefs) {
        out << exact_text(value) << ',';
    }
    return out.str();
}

} // namespace

/*
{
  "責務": { "make_svm_participant": "学習済みモデルと Engine 設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": {
    "model": "固定する学習済みモデル",
    "config": "評価値の写し方"
  },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_svm_participant(const SvmModel& model, const SvmEngineConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kSvmRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kSvmRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"feature_schema", "pure_svm_board_v1"},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"terminal_value", exact_text(config.terminal_value)},
        {"model_digest", best::compute_config_hash({{"model", model_digest_text(model)}})},
        {"evaluator", "svm_successor_negated"},
        {"repetition", "core_adjudicate_repetition"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_svm_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "model": "固定する学習済みモデル",
    "config": "評価値の写し方"
  },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_svm_participant(best::ParticipantRegistry& registry, const SvmModel& model,
                                           const SvmEngineConfig& config) {
    best::Participant participant = make_svm_participant(model, config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_svm_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
LeagueRun run_svm_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                         const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("svm league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("svm league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    LeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const runtime::MatchResult played = runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        LeagueGameLog entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = result_name(played.outcome.result);
        entry.plies = played.accepted_moves.size();
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        run.games.push_back(std::move(entry));
    }
    return run;
}

ParticipantSummary summarize_participant(const std::vector<LeagueGameLog>& games, const std::string& participant_id) {
    if (participant_id.empty()) {
        throw std::invalid_argument("集計する個体の ID が空です");
    }
    ParticipantSummary summary;
    summary.participant_id = participant_id;
    for (const LeagueGameLog& game : games) {
        const bool as_black = game.black_id == participant_id;
        const bool as_white = game.white_id == participant_id;
        if (!as_black && !as_white) {
            continue;
        }
        ++summary.games;
        // 先後が同じ個体の自己対局は勝敗を決めず、不正手だけを合計する
        if (as_black && as_white) {
            ++summary.undecided;
            summary.illegal_moves += static_cast<std::uint64_t>(game.black_illegal) + game.white_illegal;
            continue;
        }
        summary.illegal_moves += as_black ? game.black_illegal : game.white_illegal;
        if (game.result == "draw") {
            ++summary.draws;
        } else if (game.result == "black_win" || game.result == "white_win") {
            const bool won = (as_black && game.result == "black_win") || (as_white && game.result == "white_win");
            if (won) {
                ++summary.wins;
            } else {
                ++summary.losses;
            }
        } else {
            // unresolved と replay_required は勝敗を決めない
            ++summary.undecided;
        }
    }
    if (summary.games > 0) {
        summary.win_rate = (static_cast<double>(summary.wins) + 0.5 * static_cast<double>(summary.draws)) /
                           static_cast<double>(summary.games);
    }
    return summary;
}

} // namespace kadoka::shogi::svm
