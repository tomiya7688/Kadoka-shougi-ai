#include "kadoka/datagen/generation_game.hpp"

#include "kadoka/engine.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/usi.hpp"

#include <ctime>
#include <stdexcept>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "DatagenEngine: 1参加者の判断を Engine の境界へ合わせ、手ごとの記録を集める",
  "フィールド": {
    "config_": "参加者設定",
    "context_": "判断の条件",
    "seed_": "対局の seed",
    "game_": "記録の追記先"
  }
} */
class DatagenEngine final : public shogi::Engine {
  public:
    /* {
      "責務": "DatagenEngine: 参照を受け取って初期化する",
      "引数": "config: 参加者設定 / context: 判断の条件 / seed: 対局の seed / game: 記録の追記先",
      "戻り値": "なし"
    } */
    DatagenEngine(const LeagueParticipantConfig& config, const DecisionContext& context, std::uint64_t seed,
                  GeneratedGame& game)
        : config_(config), context_(context), seed_(seed), game_(game) {}

    /* {
      "責務": "name: 参加者名を返す",
      "引数": "なし",
      "戻り値": "設定の名前"
    } */
    [[nodiscard]] std::string name() const override {
        return config_.name;
    }

    /* {
      "責務": "search: 1手を決めて記録する",
      "引数": "position: 局面 / limits: 使わない（予算は context の固定値）",
      "戻り値": "選んだ手。合法手が無ければ投了",
      "処理": "decide_move を呼び、指し手・記録・cell を追記する"
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        static_cast<void>(limits);
        shogi::SearchResult result;
        const auto decision = decide_move(position, config_, context_, seed_);
        if (!decision) {
            result.action = shogi::EngineAction::Resign;
            return result;
        }
        game_.cells.push_back(cell_descriptor(position));
        game_.usi_moves.push_back(decision->record.chosen_move);
        game_.record.moves.push_back(decision->record);
        if (!decision->opening_source_id.empty()) {
            game_.record.start_kind = StartKind::opening_prefix;
            game_.record.parent_game_id = decision->opening_source_id;
        }
        result.best_move = decision->move;
        result.nodes = decision->record.candidate_count;
        return result;
    }

  private:
    const LeagueParticipantConfig& config_;
    const DecisionContext& context_;
    std::uint64_t seed_;
    GeneratedGame& game_;
};

} // namespace

/* {
  "責務": "play_generation_game: 生成ジョブ1件を実行する",
  "引数": "job: 生成ジョブ / black: 先手 / white: 後手 / context: 判断の条件 / max_plies: 手数の予算",
  "戻り値": "生成局",
  "処理": "ID を照合し、対局して停止理由・結果・CPU 時間を記録する",
  "エラー": "ID の不一致は std::invalid_argument"
} */
GeneratedGame play_generation_game(const GameJob& job, const LeagueParticipantConfig& black,
                                   const LeagueParticipantConfig& white, const DecisionContext& context,
                                   std::uint32_t max_plies) {
    const auto black_participant = to_participant(black);
    const auto white_participant = to_participant(white);
    if (black_participant.id.value != job.black_id || white_participant.id.value != job.white_id)
        throw std::invalid_argument("participant config does not match the job");

    GeneratedGame game;
    auto& record = game.record;
    record.game_id = "dg-" + job.job_key;
    record.job_key = job.job_key;
    record.root_seed = job.seed;
    record.black_id = job.black_id;
    record.white_id = job.white_id;
    record.participant_config_hash =
        black_participant.orchestrator_config_hash + "|" + white_participant.orchestrator_config_hash;

    DatagenEngine black_engine(black, context, job.seed, game);
    DatagenEngine white_engine(white, context, job.seed ^ 0x5bd1e995ULL, game);
    shogi::runtime::MatchLimits limits;
    limits.max_plies = max_plies;
    const std::clock_t started = std::clock();
    const auto match =
        shogi::runtime::run_headless_match(black_engine, white_engine, shogi::Position::startpos(), limits);
    record.cpu_seconds = static_cast<double>(std::clock() - started) / CLOCKS_PER_SEC;

    using Result = shogi::runtime::GameResult;
    using Reason = shogi::runtime::GameEndReason;
    if (match.outcome.reason == Reason::PlyLimit) {
        record.termination = Termination::budget_cutoff;
    } else if (match.outcome.result == Result::Unresolved) {
        record.termination = Termination::abnormal;
    } else {
        record.termination = Termination::normal_end;
        record.result = match.outcome.result == Result::BlackWin   ? GameResult::black_win
                        : match.outcome.result == Result::WhiteWin ? GameResult::white_win
                                                                   : GameResult::draw;
    }
    validate_game_record(record);
    return game;
}

} // namespace kadoka::datagen
