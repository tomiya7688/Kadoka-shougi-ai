#include "kadoka/movegen.hpp"
#include "kadoka/official/selfplay_records.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace ts = kadoka::training_sample;
using kadoka::official::GameRecord;
using kadoka::official::RecordedSearch;
using kadoka::official::RecordingEngine;
using kadoka::shogi::Color;
using kadoka::shogi::Engine;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::RootCandidate;
using kadoka::shogi::RootSearchResult;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchResult;

int g_failures = 0;

// {
//   責務: [check: 条件を1件検査し、失敗なら説明を表示して件数を増やす],
//   引数: [ok: 検査する条件の結果] [what: 検査内容の説明],
//   戻り値: []
// }
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

/*
{
  "責務": {
    "FixedEngine": "合法手の先頭 top 手を採点順（先頭が最善）に返すテスト用のEngine"
  },
  "フィールド": {
    "name_": "表示名",
    "top_": "根の候補として返す上限"
  }
}
*/
class FixedEngine final : public Engine {
  public:
    FixedEngine(std::string name, std::size_t top) : name_(std::move(name)), top_(top) {}

    [[nodiscard]] std::string name() const override {
        return name_;
    }

    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        return search_root_candidates(position, limits, 1).result;
    }

    /*
    {
      "責務": {
        "search_root_candidates": "合法手を列挙順に採点し（後の手ほど高得点）、上位 top_ 件を返す"
      },
      "引数": {
        "position": "局面",
        "limits": "探索制限（使わない）",
        "top_n": "候補の上限"
      },
      "戻り値": {
        "root": "最善手と候補"
      }
    }
    */
    [[nodiscard]] RootSearchResult search_root_candidates(const Position& position, const SearchLimits& limits,
                                                          std::size_t top_n) override {
        static_cast<void>(limits);
        RootSearchResult root;
        const std::vector<Move> moves = kadoka::shogi::generate_legal_moves(position);
        if (moves.empty()) {
            return root;
        }
        std::vector<RootCandidate> ranked;
        for (std::size_t index = 0; index < moves.size(); ++index) {
            ranked.push_back(RootCandidate{moves[index], static_cast<std::int32_t>(index)});
        }
        // 採点の高い順（後の手ほど高い）に並べ、上位 top_n 件を候補にする。
        std::vector<RootCandidate> sorted(ranked.rbegin(), ranked.rend());
        if (sorted.size() > std::min(top_n, top_)) {
            sorted.resize(std::min(top_n, top_));
        }
        root.result.best_move = sorted.front().move;
        root.result.score_cp = sorted.front().score_cp;
        root.candidates = sorted;
        return root;
    }

  private:
    std::string name_;
    std::size_t top_;
};

// {
//   責務: [play_game: 2つのEngine（記録つき）で指定手数だけ対局し、対局記録を作る],
//   処理: [1: 手番のEngineで探索し採用手を進める] [2: 採用手の列と記録を GameRecord にまとめる],
//   引数: [black・white: 記録つきのEngine] [plies: 進める手数] [winner: 勝者の色],
//   戻り値: [record: 対局記録]
// }
GameRecord play_game(RecordingEngine& black, RecordingEngine& white, int plies, Color winner) {
    GameRecord record;
    record.initial = Position::startpos();
    record.black_model = {"model-black", "v1"};
    record.white_model = {"model-white", "v2"};
    record.outcome.winner = winner;
    record.outcome.loser = winner == Color::Black ? Color::White : Color::Black;
    Position position = record.initial;
    for (int ply = 0; ply < plies; ++ply) {
        RecordingEngine& engine = position.side_to_move() == Color::Black ? black : white;
        const SearchResult result = engine.search(position, SearchLimits{});
        record.moves.push_back(result.best_move);
        position = position.after_move(result.best_move);
    }
    record.black_records = black.records();
    record.white_records = white.records();
    return record;
}

// {
//   責務: [test_samples_per_ply: 1手ごとに1 sampleを作り、手番・結果・経路を検査する],
//   処理: [1: 6手の対局を記録する] [2: sample を作る] [3: 件数・形式・手番・結果・経路を確かめる] [4: 1行のJSONへ往復できることを確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_samples_per_ply() {
    FixedEngine black_engine("black", 8);
    FixedEngine white_engine("white", 8);
    RecordingEngine black(black_engine);
    RecordingEngine white(white_engine);
    const GameRecord game = play_game(black, white, 6, Color::Black);

    const std::vector<ts::TrainingSample> samples = kadoka::official::build_game_samples(game);
    check(samples.size() == 6, "samples: one sample per ply");
    check(black.records().size() == 3 && white.records().size() == 3, "samples: each side searches on its own turns");

    for (std::size_t index = 0; index < samples.size(); ++index) {
        const ts::TrainingSample& sample = samples[index];
        const bool black_to_move = index % 2 == 0;
        check(sample.format_id == "kadoka.path_history.full", "samples: format id is path history full");
        check(sample.side_to_move == (black_to_move ? "b" : "w"), "samples: side to move alternates");
        check(sample.moves_usi.size() == index, "samples: moves_usi holds the moves before this ply");
        check(sample.result == (black_to_move ? 1 : -1), "samples: result is from the side to move");
        check(sample.model_id == (black_to_move ? "model-black" : "model-white"), "samples: model id follows the side");
        check(!sample.candidates.empty(), "samples: candidates are kept");
        bool chosen_listed = false;
        for (const ts::Candidate& candidate : sample.candidates) {
            chosen_listed = chosen_listed || candidate.move_usi == sample.chosen_move;
        }
        check(chosen_listed, "samples: chosen move is one of the candidates");

        // 1行のJSONへ符号化し、同じ内容に戻ることを確かめる。
        const std::string line = ts::to_json_line(sample);
        check(ts::parse_json_line(line) == sample, "samples: JSON line round trip");
    }
}

// {
//   責務: [test_candidates_come_from_search: 探索の候補一覧がそのまま sample に入ることを確かめる],
//   処理: [1: 候補を8件返すEngineで1手を記録する] [2: sample の候補数と先頭（最善手）を確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_candidates_come_from_search() {
    FixedEngine black_engine("black", 3);
    FixedEngine white_engine("white", 3);
    RecordingEngine black(black_engine);
    RecordingEngine white(white_engine);
    const GameRecord game = play_game(black, white, 1, Color::White);
    const std::vector<ts::TrainingSample> samples = kadoka::official::build_game_samples(game);
    check(samples.size() == 1, "candidates: one sample");
    check(samples[0].candidates.size() == 3, "candidates: top N from the search is kept");
    check(samples[0].chosen_move == samples[0].candidates.front().move_usi,
          "candidates: first candidate is the best move");
    check(samples[0].result == -1, "candidates: result for the losing side is -1");
}

// {
//   責務: [test_missing_record_is_rejected: 採用手に対応する探索記録が無い時は例外にする],
//   処理: [1: 記録を空にした対局を作る] [2: build_game_samples が std::runtime_error を投げることを確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_missing_record_is_rejected() {
    FixedEngine black_engine("black", 8);
    FixedEngine white_engine("white", 8);
    RecordingEngine black(black_engine);
    RecordingEngine white(white_engine);
    GameRecord game = play_game(black, white, 2, Color::Black);
    game.black_records.clear();
    bool rejected = false;
    try {
        static_cast<void>(kadoka::official::build_game_samples(game));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "missing record: rejected with runtime_error");
}

// {
//   責務: [test_recording_keeps_result: 記録つきEngineが包んだEngineの結果をそのまま返すことを確かめる],
//   処理: [1: 包んだEngineの search 結果と記録つきの結果を比べる] [2: 記録が1件増えることを確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_recording_keeps_result() {
    FixedEngine inner("inner", 8);
    RecordingEngine recording(inner);
    const Position position = Position::startpos();
    const SearchResult direct = inner.search(position, SearchLimits{});
    const SearchResult recorded = recording.search(position, SearchLimits{});
    check(kadoka::shogi::move_to_usi(direct.best_move) == kadoka::shogi::move_to_usi(recorded.best_move) &&
              direct.score_cp == recorded.score_cp,
          "recording: result is the same as the wrapped engine");
    check(recording.records().size() == 1, "recording: one search is recorded");
    check(recording.name() == "inner", "recording: name is the wrapped engine name");
}

// {
//   責務: [test_write_jsonl: sample を JSON Lines へ書き出し、読み直せることを確かめる],
//   処理: [1: 対局の sample を作る] [2: 一時ディレクトリへ書く] [3: 読み直して件数を確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_write_jsonl() {
    FixedEngine black_engine("black", 8);
    FixedEngine white_engine("white", 8);
    RecordingEngine black(black_engine);
    RecordingEngine white(white_engine);
    const GameRecord game = play_game(black, white, 4, Color::Black);
    const std::vector<ts::TrainingSample> samples = kadoka::official::build_game_samples(game);

    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("official-selfplay-records-" + std::to_string(unique));
    const std::filesystem::path file = dir / "nested" / "samples.jsonl";
    kadoka::official::write_samples_jsonl(file, samples);
    check(std::filesystem::exists(file), "write: file is created with parent directories");
    check(ts::load_json_lines(file) == samples, "write: samples read back unchanged");
    std::filesystem::remove_all(dir);
}

} // namespace

int main() {
    test_samples_per_ply();
    test_candidates_come_from_search();
    test_missing_record_is_rejected();
    test_recording_keeps_result();
    test_write_jsonl();
    if (g_failures != 0) {
        std::cerr << "official_selfplay_records_test: " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "official_selfplay_records_test: all checks passed\n";
    return 0;
}
