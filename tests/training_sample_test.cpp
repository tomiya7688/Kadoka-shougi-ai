#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using kadoka::shogi::ai_package::FullMovePathHistory;
using kadoka::shogi::ai_package::LastNMovePathHistory;
using kadoka::training_sample::Candidate;
using kadoka::training_sample::TrainingSample;

namespace {

// 平手の初期局面と、そこから 7g7f・3c3d と進めた局面（手番は交互に変わる）
const std::string kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const std::string kAfter7g7f = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";
const std::string kAfter3c3d = "lnsgkgsnl/1r5b1/pp1pppppp/2p6/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL b - 3";

// 失敗した検査の件数。CHECK が加算し、main の戻り値に使う。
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

// {
//   責務: [expect_invalid: 関数が std::invalid_argument を送出することを検査する],
//   引数: [action: 検査する処理] [what: 検査内容の説明],
//   戻り値: []
// }
void expect_invalid(const std::function<void()>& action, const std::string& what) {
    try {
        action();
        check(false, what + " (no exception)");
    } catch (const std::invalid_argument&) {
        check(true, what);
    } catch (const std::exception& error) {
        check(false, what + " (wrong exception: " + error.what() + ")");
    }
}

// {
//   責務: [read_text: ファイルの全内容をバイト列のまま読む],
//   引数: [path: 読むファイル],
//   戻り値: [ファイルの内容。開けない場合は空文字列]
// }
std::string read_text(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// {
//   責務: [make_sample: 検査用の正しいsampleを作る（7g7f 後の局面、後手番）],
//   戻り値: [全項目が有効なsample]
// }
TrainingSample make_sample() {
    TrainingSample sample;
    sample.format_id = "kadoka.path_history.full";
    sample.position_sfen = kAfter7g7f;
    sample.moves_usi = {"7g7f"};
    sample.initial_position_sfen = kStartSfen;
    sample.side_to_move = "w";
    sample.candidates = {Candidate{"3c3d", 0.25}, Candidate{"8c8d", -0.5}};
    sample.chosen_move = "3c3d";
    sample.result = 1;
    sample.model_id = "test-model";
    sample.model_version = "1.0.0";
    return sample;
}

// {
//   責務: [make_full_history: 平手から7g7f・3c3dを記録した全手履歴を作る],
//   戻り値: [記録済みの全手履歴]
// }
FullMovePathHistory make_full_history() {
    FullMovePathHistory history{kStartSfen};
    history.record("7g7f", kAfter7g7f);
    history.record("3c3d", kAfter3c3d);
    return history;
}

// {
//   責務: [TempDirectory: テスト専用の一時directoryを作り、終了時に削除する],
//   フィールド: [path: 作成したdirectory]
// }
class TempDirectory {
  public:
    TempDirectory() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / ("training_sample_test_" + std::to_string(stamp));
        std::filesystem::create_directories(path_);
    }

    ~TempDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    // {
    //   責務: [path: 一時directoryのパスを返す],
    //   戻り値: [作成したdirectory]
    // }
    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

  private:
    std::filesystem::path path_;
};

// {
//   責務: [test_round_trip: 全項目を持つsampleが JSON行を経て同じ内容に戻ることを検査する],
//   戻り値: []
// }
void test_round_trip() {
    const TrainingSample sample = make_sample();
    const std::string line = kadoka::training_sample::to_json_line(sample);
    check(line.find('\n') == std::string::npos, "JSON line contains no newline");
    const TrainingSample restored = kadoka::training_sample::parse_json_line(line);
    check(restored == sample, "round-trip restores every field");
    check(restored.candidates.size() == 2 && restored.candidates[1].score == -0.5, "candidate score round-trips");
    // 評価値は往復後も同じ値になること（最短の往復可能な表記）
    TrainingSample precise = sample;
    precise.candidates[0].score = 0.1234567890123456789;
    const TrainingSample precise_back =
        kadoka::training_sample::parse_json_line(kadoka::training_sample::to_json_line(precise));
    check(precise_back.candidates[0].score == precise.candidates[0].score, "score round-trips exactly");
}

// {
//   責務: [test_rejects_invalid: 不正なsampleと不正なJSON行が拒否されることを検査する],
//   戻り値: []
// }
void test_rejects_invalid() {
    TrainingSample empty_chosen = make_sample();
    empty_chosen.chosen_move = "";
    expect_invalid([&] { (void)kadoka::training_sample::to_json_line(empty_chosen); }, "empty chosen_move rejected");

    TrainingSample unlisted = make_sample();
    unlisted.chosen_move = "2g2f";
    expect_invalid([&] { (void)kadoka::training_sample::to_json_line(unlisted); },
                   "chosen_move missing from candidates rejected");

    TrainingSample result_out = make_sample();
    result_out.result = 2;
    expect_invalid([&] { kadoka::training_sample::validate(result_out); }, "result 2 rejected");
    result_out.result = -2;
    expect_invalid([&] { kadoka::training_sample::validate(result_out); }, "result -2 rejected");

    TrainingSample draw = make_sample();
    draw.result = 0;
    check(kadoka::training_sample::parse_json_line(kadoka::training_sample::to_json_line(draw)).result == 0,
          "result 0 (draw) accepted");

    TrainingSample nan_score = make_sample();
    nan_score.candidates[0].score = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { (void)kadoka::training_sample::to_json_line(nan_score); }, "NaN score rejected");

    TrainingSample inf_score = make_sample();
    inf_score.candidates[0].score = std::numeric_limits<double>::infinity();
    expect_invalid([&] { (void)kadoka::training_sample::to_json_line(inf_score); }, "infinite score rejected");

    TrainingSample future_schema = make_sample();
    future_schema.schema_version = 2;
    expect_invalid([&] { kadoka::training_sample::validate(future_schema); }, "unknown schema_version rejected");

    TrainingSample future_history = make_sample();
    future_history.history_format_version = 2;
    expect_invalid([&] { kadoka::training_sample::validate(future_history); },
                   "unknown history_format_version rejected");

    TrainingSample no_model = make_sample();
    no_model.model_id = "";
    expect_invalid([&] { kadoka::training_sample::validate(no_model); }, "empty model_id rejected");

    TrainingSample no_candidates = make_sample();
    no_candidates.candidates.clear();
    expect_invalid([&] { kadoka::training_sample::validate(no_candidates); }, "empty candidates rejected");

    TrainingSample wrong_side = make_sample();
    wrong_side.side_to_move = "b";
    expect_invalid([&] { kadoka::training_sample::validate(wrong_side); },
                   "side_to_move inconsistent with move count rejected");

    TrainingSample moves_mismatch = make_sample();
    moves_mismatch.moves_usi.clear();
    expect_invalid([&] { kadoka::training_sample::validate(moves_mismatch); },
                   "empty moves with a moved position rejected");

    // JSON行の側の拒否: 未知の項目・小数の結果・非JSONの評価値
    const std::string good = kadoka::training_sample::to_json_line(make_sample());
    std::string with_unknown = good;
    with_unknown.insert(1, "\"extra\":1,");
    expect_invalid([&] { (void)kadoka::training_sample::parse_json_line(with_unknown); }, "unknown field rejected");

    std::string fractional_result = good;
    const std::size_t result_pos = fractional_result.find("\"result\":1");
    fractional_result.replace(result_pos, 10, "\"result\":1.0");
    expect_invalid([&] { (void)kadoka::training_sample::parse_json_line(fractional_result); },
                   "fractional result rejected");

    std::string nan_literal = good;
    const std::size_t score_pos = nan_literal.find("\"score\":0.25");
    nan_literal.replace(score_pos, 12, "\"score\":NaN");
    expect_invalid([&] { (void)kadoka::training_sample::parse_json_line(nan_literal); }, "NaN literal rejected");

    expect_invalid([&] { (void)kadoka::training_sample::parse_json_line("[1,2]"); }, "non-object line rejected");
    expect_invalid([&] { (void)kadoka::training_sample::parse_json_line("{\"schema_version\":1"); },
                   "truncated JSON rejected");
}

// {
//   責務: [test_path_history_identity: 経路履歴の識別がsample経由で保たれることを検査する],
//   戻り値: []
// }
void test_path_history_identity() {
    const FullMovePathHistory history = make_full_history();
    const TrainingSample sample = kadoka::training_sample::from_path_history(
        history, kStartSfen, "b", {Candidate{"7g7f", 0.5}, Candidate{"2g2f", 0.1}}, "7g7f", 1, "test-model", "1.0.0");
    check(sample.format_id == history.format_id(), "from_path_history keeps format_id");
    check(sample.moves_usi == history.moves_usi(), "from_path_history keeps moves");
    check(sample.position_sfen == history.current_position_sfen(), "from_path_history keeps current position");
    check(sample.history_format_version == kadoka::training_sample::kHistoryFormatVersion,
          "from_path_history reads the history format version");

    // 同じ経路から作った sample は、JSON行を経ても同じ識別情報を持つ
    const TrainingSample restored =
        kadoka::training_sample::parse_json_line(kadoka::training_sample::to_json_line(sample));
    check(restored == sample, "identity fields survive JSON round-trip");

    // 保存した着手列と途中局面から作り直した履歴は、元の identity と一致する
    FullMovePathHistory rebuilt{restored.initial_position_sfen};
    rebuilt.record(restored.moves_usi[0], kAfter7g7f);
    rebuilt.record("3c3d", restored.position_sfen);
    check(rebuilt.identity() == history.identity(), "identity is reproduced from the sample moves");

    // 同じ局面でも経路が違えば識別子と sample は異なる
    FullMovePathHistory other{kStartSfen};
    other.record("2g2f", kAfter7g7f);
    other.record("3c3d", kAfter3c3d);
    check(other.current_position_sfen() == history.current_position_sfen(), "test setup: same current position");
    check(other.identity() != history.identity(), "different paths to the same position have different identity");
    const TrainingSample other_sample = kadoka::training_sample::from_path_history(
        other, kStartSfen, "b", {Candidate{"7g7f", 0.5}, Candidate{"2g2f", 0.1}}, "7g7f", 1, "test-model", "1.0.0");
    check(!(other_sample == sample), "different paths produce different samples");

    // 直近N手の形式でも形式名と保持着手列が保たれる（窓の開始局面は呼び出し側が渡す）
    LastNMovePathHistory window{1, kStartSfen};
    window.record("7g7f", kAfter7g7f);
    window.record("3c3d", kAfter3c3d);
    const TrainingSample window_sample = kadoka::training_sample::from_path_history(
        window, kAfter7g7f, "b", {Candidate{"7g7f", 0.5}}, "7g7f", 0, "test-model", "1.0.0");
    check(window_sample.format_id == "kadoka.path_history.last_n", "last-N format_id is kept");
    check(window_sample.moves_usi == std::vector<std::string>{"3c3d"}, "last-N keeps only the retained move");
}

// {
//   責務: [test_empty_moves: 初期局面のみのsampleが往復することを検査する],
//   戻り値: []
// }
void test_empty_moves() {
    const FullMovePathHistory start{kStartSfen};
    const TrainingSample sample = kadoka::training_sample::from_path_history(
        start, kStartSfen, "b", {Candidate{"7g7f", 0.0}}, "7g7f", -1, "test-model", "1.0.0");
    check(sample.moves_usi.empty(), "initial-only sample has no moves");
    const TrainingSample restored =
        kadoka::training_sample::parse_json_line(kadoka::training_sample::to_json_line(sample));
    check(restored == sample, "empty moves_usi round-trips");
    check(restored.result == -1, "negative result round-trips");
}

// {
//   責務: [test_exporter: 複数件の書き出しと読み直しで件数と内容が一致することを検査する],
//   戻り値: []
// }
void test_exporter() {
    const TempDirectory directory;
    const std::filesystem::path file = directory.path() / "samples.jsonl";

    TrainingSample start_only = make_sample();
    start_only.moves_usi.clear();
    start_only.position_sfen = kStartSfen;
    start_only.initial_position_sfen = kStartSfen;
    start_only.side_to_move = "b";
    start_only.candidates = {Candidate{"7g7f", 0.3}};
    start_only.chosen_move = "7g7f";
    const std::vector<TrainingSample> samples{make_sample(), start_only, make_sample()};

    kadoka::training_sample::export_json_lines(file, samples);
    const std::vector<TrainingSample> loaded = kadoka::training_sample::load_json_lines(file);
    check(loaded.size() == samples.size(), "exporter writes and reads back the same count");
    check(loaded == samples, "exporter writes and reads back the same content");
    check(!std::filesystem::exists(file.string() + ".tmp"), "exporter leaves no temporary file");

    // 同じsampleの書き出しは、バイト単位で同じ内容になる（再現可能な形式）
    const std::filesystem::path again = directory.path() / "again.jsonl";
    kadoka::training_sample::export_json_lines(again, samples);
    check(!read_text(file).empty() && read_text(file) == read_text(again),
          "exporter output is byte-identical for the same samples");

    // 既存のファイルは完全に置き換わる
    kadoka::training_sample::export_json_lines(file, {start_only});
    check(kadoka::training_sample::load_json_lines(file) == std::vector<TrainingSample>{start_only},
          "re-export replaces the previous content");

    // 不正なsampleを含む場合は、ファイルを作らず例外にする
    const std::filesystem::path rejected = directory.path() / "rejected.jsonl";
    TrainingSample broken = make_sample();
    broken.result = 5;
    expect_invalid([&] { kadoka::training_sample::export_json_lines(rejected, {make_sample(), broken}); },
                   "exporter rejects an invalid sample");
    check(!std::filesystem::exists(rejected), "rejected export creates no file");
    check(!std::filesystem::exists(rejected.string() + ".tmp"), "rejected export leaves no temporary file");

    // 存在しないdirectoryへの書き出しは実行時エラーにする
    bool runtime_error_seen = false;
    try {
        kadoka::training_sample::export_json_lines(directory.path() / "missing" / "x.jsonl", samples);
    } catch (const std::runtime_error&) {
        runtime_error_seen = true;
    }
    check(runtime_error_seen, "export to a missing directory throws runtime_error");
}

// {
//   責務: [test_json_lines_stream: ストリームの書き出しと空行の拒否を検査する],
//   戻り値: []
// }
void test_json_lines_stream() {
    std::ostringstream out;
    kadoka::training_sample::write_json_lines(out, {make_sample(), make_sample()});
    const std::string text = out.str();
    std::size_t lines = 0;
    for (const char c : text) {
        if (c == '\n')
            ++lines;
    }
    check(lines == 2, "stream writer emits one line per sample");

    std::istringstream in(text + "\n");
    expect_invalid([&] { (void)kadoka::training_sample::read_json_lines(in); }, "empty line is rejected");
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests{
        {"round_trip", &test_round_trip},
        {"rejects_invalid", &test_rejects_invalid},
        {"path_history_identity", &test_path_history_identity},
        {"empty_moves", &test_empty_moves},
        {"exporter", &test_exporter},
        {"json_lines_stream", &test_json_lines_stream},
    };
    for (const auto& [name, run] : tests) {
        try {
            run();
        } catch (const std::exception& error) {
            ++g_failures;
            std::cerr << "FAILED: " << name << " threw: " << error.what() << '\n';
        }
    }
    if (g_failures == 0) {
        std::cout << "training_sample_test: all checks passed\n";
    }
    return g_failures == 0 ? 0 : 1;
}
