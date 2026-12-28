#include "kadoka/datagen/generation_game.hpp"

#include "kadoka/engine.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/usi.hpp"

#include <ctime>
#include <stdexcept>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "ChooserEngine: 対局者の接続口を Engine の境界へ合わせ、手ごとの記録を集める",
  "フィールド": {
    "chooser_": "対局者",
    "seed_": "対局者の seed",
    "game_": "記録の追記先"
  }
} */
class ChooserEngine final : public shogi::Engine {
  public:
    /* {
      "責務": "ChooserEngine: 参照を受け取って初期化する",
      "引数": "chooser: 対局者 / seed: 対局者の seed / game: 記録の追記先",
      "戻り値": "なし"
    } */
    ChooserEngine(const MoveChooser& chooser, std::uint64_t seed, GeneratedGame& game)
        : chooser_(chooser), seed_(seed), game_(game) {}

    /* {
      "責務": "name: 境界上の名前を返す",
      "引数": "なし",
      "戻り値": "固定名"
    } */
    [[nodiscard]] std::string name() const override {
        return "datagen";
    }

    /* {
      "責務": "search: 1手を決めて記録する",
      "引数": "position: 局面 / limits: 使わない（予算は対局者側の固定値）",
      "戻り値": "選んだ手。対局者が手を返さなければ投了",
      "処理": "対局者を呼び、指し手・記録・cell・定跡の出所を追記する"
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        static_cast<void>(limits);
        shogi::SearchResult result;
        const auto chosen = chooser_(position, seed_);
        if (!chosen) {
            result.action = shogi::EngineAction::Resign;
            return result;
        }
        game_.cells.push_back(cell_descriptor(position));
        game_.usi_moves.push_back(chosen->record.chosen_move);
        game_.record.moves.push_back(chosen->record);
        if (!chosen->opening_source_id.empty()) {
            game_.record.start_kind = StartKind::opening_prefix;
            game_.record.parent_game_id = chosen->opening_source_id;
        }
        result.best_move = chosen->move;
        result.nodes = chosen->record.candidate_count;
        return result;
    }

  private:
    const MoveChooser& chooser_;
    std::uint64_t seed_;
    GeneratedGame& game_;
};

/* {
  "責務": "participant_chooser: 参加者設定を対局者の接続口にする",
  "引数": "config: 参加者設定 / context: 判断の条件（どちらも対局中は有効であること）",
  "戻り値": "decide_move を呼ぶ対局者",
  "処理": "判断結果から手・記録・定跡の出所を取り出す"
} */
MoveChooser participant_chooser(const LeagueParticipantConfig& config, const DecisionContext& context) {
    return [&config, &context](const shogi::Position& position, std::uint64_t seed) -> std::optional<ChosenMove> {
        const auto decision = decide_move(position, config, context, seed);
        if (!decision)
            return std::nullopt;
        return ChosenMove{decision->move, decision->record, decision->opening_source_id};
    };
}

} // namespace

/* {
  "責務": "play_chosen_game: 対局者2つで1局を実行する",
  "引数": "job: 生成ジョブ / black: 先手 / white: 後手 / config_hash: 両者の設定hash / max_plies: 手数の予算",
  "戻り値": "生成局",
  "処理": "対局して停止理由・結果・CPU 時間を記録する"
} */
GeneratedGame play_chosen_game(const GameJob& job, const MoveChooser& black, const MoveChooser& white,
                               const std::string& config_hash, std::uint32_t max_plies) {
    GeneratedGame game;
    auto& record = game.record;
    record.game_id = "dg-" + job.job_key;
    record.job_key = job.job_key;
    record.root_seed = job.seed;
    record.black_id = job.black_id;
    record.white_id = job.white_id;
    record.participant_config_hash = config_hash;

    ChooserEngine black_engine(black, job.seed, game);
    ChooserEngine white_engine(white, job.seed ^ 0x5bd1e995ULL, game);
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

/* {
  "責務": "play_generation_game: 生成ジョブ1件を実行する",
  "引数": "job: 生成ジョブ / black: 先手 / white: 後手 / context: 判断の条件 / max_plies: 手数の予算",
  "戻り値": "生成局",
  "処理": "ID を照合し、参加者を対局者にして play_chosen_game を呼ぶ",
  "エラー": "ID の不一致は std::invalid_argument"
} */
GeneratedGame play_generation_game(const GameJob& job, const LeagueParticipantConfig& black,
                                   const LeagueParticipantConfig& white, const DecisionContext& context,
                                   std::uint32_t max_plies) {
    const auto black_participant = to_participant(black);
    const auto white_participant = to_participant(white);
    if (black_participant.id.value != job.black_id || white_participant.id.value != job.white_id)
        throw std::invalid_argument("participant config does not match the job");
    return play_chosen_game(
        job, participant_chooser(black, context), participant_chooser(white, context),
        black_participant.orchestrator_config_hash + "|" + white_participant.orchestrator_config_hash, max_plies);
}

} // namespace kadoka::datagen
