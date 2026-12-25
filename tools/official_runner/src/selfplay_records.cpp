#include "kadoka/official/selfplay_records.hpp"

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::official {

namespace ts = kadoka::training_sample;

/*
{
  "責務": {
    "RecordingEngine": "包むEngineを受け取り、記録を空で始める"
  },
  "引数": {
    "inner": "包むEngine（寿命は呼び出し側が保証する）"
  }
}
*/
RecordingEngine::RecordingEngine(shogi::Engine& inner) : inner_(inner) {}

/*
{
  "責務": {
    "name": "包んだEngineの表示名を返す"
  },
  "戻り値": {
    "name": "表示名"
  }
}
*/
std::string RecordingEngine::name() const {
    return inner_.name();
}

/*
{
  "責務": {
    "search": "包んだEngineで探索し、根の候補手を記録してから結果を返す"
  },
  "処理": [
    "inner の search_root_candidates を既定の上限で1回呼ぶ",
    "局面・候補・最善手を records_ に追加する",
    "従来の探索結果を返す"
  ],
  "引数": {
    "position": "探索する局面",
    "limits": "探索の制限"
  },
  "戻り値": {
    "result": "包んだEngineの探索結果"
  }
}
*/
shogi::SearchResult RecordingEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::RootSearchResult root = inner_.search_root_candidates(position, limits, shogi::kDefaultRootCandidateCount);
    RecordedSearch record;
    record.position_sfen = position.to_sfen();
    record.best_move_usi = shogi::move_to_usi(root.result.best_move);
    record.candidates.reserve(root.candidates.size());
    for (const shogi::RootCandidate& candidate : root.candidates) {
        record.candidates.push_back(
            ts::Candidate{shogi::move_to_usi(candidate.move), static_cast<double>(candidate.score_cp)});
    }
    records_.push_back(std::move(record));
    return root.result;
}

/*
{
  "責務": {
    "records": "記録された探索の一覧を返す"
  },
  "戻り値": {
    "records": "探索の記録（呼ばれた順）"
  }
}
*/
const std::vector<RecordedSearch>& RecordingEngine::records() const noexcept {
    return records_;
}

/*
{
  "責務": {
    "build_game_samples": "対局記録から1手ごとの学習 sample（kadoka.path_history.full）を作る"
  },
  "処理": [
    "初期局面から指し手を1つずつ進め、各手番の局面を求める",
    "その局面の探索記録のうち、採用された手と最善手が一致する最後の記録を探す",
    "経路履歴を手順どおりに積み、from_path_history で sample にする",
    "結果は手番側の視点（勝ちは1、引き分けは0、負けは-1）にする"
  ],
  "引数": {
    "game": "対局記録"
  },
  "戻り値": {
    "samples": "手順順の sample の列（1手に1 sample）"
  },
  "エラー": {
    "std::invalid_argument": "sample として不正な場合（候補に採用手が無い等）",
    "std::runtime_error": "採用手に対応する探索記録が無い場合"
  }
}
*/
std::vector<ts::TrainingSample> build_game_samples(const GameRecord& game) {
    std::vector<ts::TrainingSample> samples;
    samples.reserve(game.moves.size());
    const std::string initial_sfen = game.initial.to_sfen();
    shogi::ai_package::FullMovePathHistory history(initial_sfen);
    shogi::Position position = game.initial;

    for (const shogi::Move& move : game.moves) {
        const shogi::Color side = position.side_to_move();
        const bool black_to_move = side == shogi::Color::Black;
        const std::vector<RecordedSearch>& records = black_to_move ? game.black_records : game.white_records;
        const best::ArtifactReference& model = black_to_move ? game.black_model : game.white_model;
        const std::string position_sfen = position.to_sfen();
        const std::string move_usi = shogi::move_to_usi(move);

        // 採用手と最善手が一致する最後の探索記録を、この局面の記録とする。
        const RecordedSearch* found = nullptr;
        for (auto it = records.rbegin(); it != records.rend(); ++it) {
            if (it->position_sfen == position_sfen && it->best_move_usi == move_usi) {
                found = &*it;
                break;
            }
        }
        if (found == nullptr) {
            throw std::runtime_error("no recorded search for the accepted move: " + move_usi);
        }

        // 結果を手番側の視点にする。
        int result = 0;
        if (game.outcome.winner) {
            result = *game.outcome.winner == side ? 1 : -1;
        }

        samples.push_back(ts::from_path_history(history, initial_sfen, black_to_move ? "b" : "w", found->candidates,
                                                move_usi, result, model.id, model.version));

        // 採用手を経路履歴へ積んでから、次の手番へ進める。
        position = position.after_move(move);
        history.record(move_usi, position.to_sfen());
    }
    return samples;
}

/*
{
  "責務": {
    "write_samples_jsonl": "sample の列を JSON Lines のファイルへ書き出す"
  },
  "処理": [
    "親ディレクトリが無ければ作る",
    "training_sample の export_json_lines で書き出す"
  ],
  "引数": {
    "path": "書き出し先のファイル",
    "samples": "書き出す sample の列"
  },
  "副作用": [
    "path のファイルを上書きする"
  ],
  "エラー": {
    "std::invalid_argument": "いずれかの sample が不正な場合",
    "std::runtime_error": "書き込みに失敗した場合"
  }
}
*/
void write_samples_jsonl(const std::filesystem::path& path, const std::vector<ts::TrainingSample>& samples) {
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    ts::export_json_lines(path, samples);
}

} // namespace kadoka::official
