#include "kadoka/runtime/game_history.hpp"
#include "kadoka/training_record/training_record.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;
using namespace kadoka::training_record;

namespace {

// テスト用の固定 game_id（正規の ULID）
const std::string kGameId = "01ARZ3NDEKTSV4RRFFQ69G5FAV";

// 失敗した検査の件数。check が加算し、main の戻り値に使う。
int g_failures = 0;

// {
//   責務: [check: 条件を1件検査し、失敗なら説明を表示して件数を増やす],
//   引数: [ok: 検査する条件の結果] [what: 検査内容の説明],
//   戻り値: [],
//   副作用: [失敗時に標準エラーへ表示し g_failures を増やす]
// }
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

// {
//   責務: [expect_invalid: 関数が std::invalid_argument を投げることを検査する],
//   引数: [function: 検査する処理] [what: 検査内容の説明],
//   戻り値: [],
//   副作用: [投げなければ失敗として記録する]
// }
template <class Function> void expect_invalid(Function&& function, const std::string& what) {
    bool thrown = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, what);
}

// {
//   責務: [sample_record: 検証に通る基準の TrainingRecord を作る],
//   引数: [],
//   戻り値: [TrainingRecord: 観測手と学習目標が異なる基準 record],
//   副作用: [なし]
// }
TrainingRecord sample_record() {
    TrainingRecord record{};
    record.game_id = kGameId;
    record.ply = 1;
    record.source = TrainingParticipant{"agent-a", TrainingLayer::SelfPlay};
    record.opponent = TrainingParticipant{"agent-b", TrainingLayer::League};
    record.observed_move_usi = "3c3d";
    record.training_target = TrainingTarget{"2b2a", 0.25};
    record.model = TrainingModelRef{"sha256-model", "sha256-checkpoint", "sha256-config"};
    return record;
}

// {
//   責務: [build_history: 7g7f・3c3d と違法手 7g7e を Game Core の履歴として作る],
//   引数: [],
//   戻り値: [GameHistoryRecorder: 3 ply 分の BoardState と GameAux を持つ記録器],
//   副作用: [なし]
// }
GameHistoryRecorder build_history() {
    GameHistoryRecorder recorder{Position::startpos(), HistoryClock{}, kGameId};
    // 結果（accepted / illegal）は GameAux 側に記録される。ここでは戻り値を確認する
    const ActionResult first =
        recorder.apply_and_record(Color::Black, PlayerAction::move_action(move_from_usi("7g7f")));
    const ActionResult second =
        recorder.apply_and_record(Color::White, PlayerAction::move_action(move_from_usi("3c3d")));
    const ActionResult third =
        recorder.apply_and_record(Color::Black, PlayerAction::move_action(move_from_usi("7g7e")));
    if (first.status != ActionResultStatus::Accepted || second.status != ActionResultStatus::Accepted ||
        third.status != ActionResultStatus::Illegal) {
        throw std::logic_error("テストの前提が崩れています: 履歴の結果が想定と違います");
    }
    return recorder;
}

// {
//   責務: [replace_once: JSON 文字列中の最初の部分文字列を置き換える（テスト用の改変）],
//   引数: [text: 対象の文字列] [from: 探す文字列] [to: 置き換える文字列],
//   戻り値: [string: 置換後の文字列],
//   エラー: [from が見つからなければ std::logic_error（テストの前提違反）]
// }
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t position = text.find(from);
    if (position == std::string::npos) {
        throw std::logic_error("テストの前提が崩れています: " + from);
    }
    text.replace(position, from.size(), to);
    return text;
}

} // namespace

int main() {
    const TrainingRecord base = sample_record();

    // round-trip: encode/decode で全項目が一致する
    {
        const std::string json = serialize_training_record(base);
        check(json.find('\n') == std::string::npos, "1record の JSON に改行が含まれない");
        const TrainingRecord decoded = deserialize_training_record(json);
        check(decoded == base, "round-trip で TrainingRecord が一致する");
        check(serialize_training_record(decoded) == json, "再 encode しても同じ JSON になる");
    }

    // observed move と training target は分離して保持される
    {
        TrainingRecord record = base;
        record.training_target = TrainingTarget{std::nullopt, std::nullopt};
        const TrainingRecord decoded = deserialize_training_record(serialize_training_record(record));
        check(decoded.observed_move_usi == "3c3d", "目標が無くても observed_move は残る");
        check(!decoded.training_target.move_usi.has_value(), "目標の着手は null のまま");
        check(!decoded.training_target.value.has_value(), "目標の値は null のまま");

        record.training_target = TrainingTarget{"7g7f", std::nullopt};
        const TrainingRecord changed = deserialize_training_record(serialize_training_record(record));
        check(changed.observed_move_usi == "3c3d", "目標を変えても observed_move は変わらない");
        check(changed.training_target.move_usi == std::optional<std::string>{"7g7f"}, "目標の着手は独立して残る");
    }

    // 数値の往復: 0.1 のような小数も最短表記で戻る
    {
        TrainingRecord record = base;
        record.training_target.value = 0.1;
        const TrainingRecord decoded = deserialize_training_record(serialize_training_record(record));
        check(decoded.training_target.value == std::optional<double>{0.1}, "小数の value が往復で一致する");
    }

    // 未知の optional 項目は無視される
    {
        const std::string json = serialize_training_record(base);
        const std::string extended = replace_once(json, "\"ply\":", "\"future_note\":{\"x\":[1,2]},\"ply\":");
        check(deserialize_training_record(extended) == base, "未知の項目があっても読める");
    }

    // schema version の不一致と schema 名の不一致は拒否する
    {
        const std::string json = serialize_training_record(base);
        expect_invalid([&] { (void)deserialize_training_record(replace_once(json, "\"version\":1", "\"version\":2")); },
                       "version 2 の record を拒否する");
        expect_invalid([&] { (void)deserialize_training_record(replace_once(json, "\"version\":1", "\"version\":0")); },
                       "version 0 の record を拒否する");
        expect_invalid(
            [&] {
                (void)deserialize_training_record(replace_once(json, "kadoka.training_record", "kadoka.board_state"));
            },
            "別 schema の record を拒否する");
    }

    // 必須項目の欠落・型不一致・未知の layer を拒否する
    {
        const std::string json = serialize_training_record(base);
        expect_invalid([&] { (void)deserialize_training_record(replace_once(json, "\"game_id\":", "\"game_idx\":")); },
                       "game_id が無い record を拒否する");
        expect_invalid([&] { (void)deserialize_training_record(replace_once(json, "\"ply\":1", "\"ply\":\"1\"")); },
                       "ply が文字列の record を拒否する");
        expect_invalid([&] { (void)deserialize_training_record(replace_once(json, "\"ply\":1", "\"ply\":-1")); },
                       "負の ply を拒否する");
        expect_invalid([&] { (void)deserialize_training_record(replace_once(json, "\"league\"", "\"ladder\"")); },
                       "未知の layer を拒否する");
        expect_invalid(
            [&] { (void)deserialize_training_record(replace_once(json, "\"value\":0.25", "\"value\":1e400")); },
            "無限大になる value を拒否する");
        expect_invalid([&] { (void)deserialize_training_record("{\"schema\":"); }, "構文が壊れた JSON を拒否する");
    }

    // 値の検証: 不正な ULID・USI・非有限数・空の参加者は encode でも拒否する
    {
        TrainingRecord record = base;
        record.game_id = "not-a-ulid";
        expect_invalid([&] { (void)serialize_training_record(record); }, "不正な ULID を拒否する");

        record = base;
        record.observed_move_usi = "7g7e9";
        expect_invalid([&] { (void)serialize_training_record(record); }, "不正な観測 USI を拒否する");

        record = base;
        record.training_target.move_usi = "zz";
        expect_invalid([&] { (void)serialize_training_record(record); }, "不正な目標 USI を拒否する");

        record = base;
        record.training_target.value = std::numeric_limits<double>::quiet_NaN();
        expect_invalid([&] { (void)serialize_training_record(record); }, "NaN の目標値を拒否する");

        record = base;
        record.source.participant_id = "";
        expect_invalid([&] { (void)serialize_training_record(record); }, "空の source を拒否する");

        record = base;
        record.model.checkpoint_hash = "";
        expect_invalid([&] { (void)serialize_training_record(record); }, "空のチェックポイントハッシュを拒否する");
    }

    // JSON Lines: 書き出しと streaming 読込で往復する
    {
        std::vector<TrainingRecord> records{base, base};
        records[1].ply = 2;
        records[1].observed_move_usi = "7g7e";
        records[1].training_target = TrainingTarget{std::nullopt, -0.5};

        std::ostringstream output;
        write_training_jsonl(output, records);
        const std::string jsonl = output.str();
        check(serialize_training_jsonl(records) == jsonl, "write と serialize が同じ JSON Lines を作る");

        std::istringstream input(jsonl);
        check(read_training_jsonl(input) == records, "stream の読込で round-trip する");
        check(deserialize_training_jsonl(jsonl) == records, "文字列の JSON Lines で round-trip する");
        check(deserialize_training_jsonl("").empty(), "空の JSON Lines は空の列になる");

        expect_invalid([&] { (void)deserialize_training_jsonl(jsonl + "\n"); }, "空行を拒否する");
        std::istringstream too_long(std::string(kMaxTrainingRecordLineBytes + 1, 'a'));
        expect_invalid([&] { (void)read_training_jsonl(too_long); }, "上限を超える1行を拒否する");
    }

    // join: game_id + ply で BoardState と GameAux に結び付く
    {
        GameHistoryRecorder history = build_history();
        const std::vector<BoardStateRecord>& boards = history.board_states();
        const std::vector<GameAuxRecord>& events = history.events();
        const BoardStateResolver resolve = make_span_board_resolver(boards);

        // ply 1 の観測手 3c3d は GameAux の accepted な action と一致する
        const JoinedTrainingRecord joined = join_training_record(base, resolve, events);
        check(joined.board_state.ply == 1, "join は record と同じ ply の BoardState を返す");
        check(joined.board_state.game_id == kGameId, "join は同じ game_id の BoardState を返す");
        check(joined.matched_event.ply == 1, "join は同じ ply の GameAux 事象を返す");
        check(joined.matched_event.event_type == GameAuxEventType::Action, "join の事象は action である");
        check(joined.matched_event.result.has_value() &&
                  joined.matched_event.result->status == ActionResultStatus::Accepted,
              "join の事象は accepted である");

        // 違法手 7g7e は observed move として採用できない（ply 2 の illegal のみ）
        TrainingRecord illegal_observed = base;
        illegal_observed.ply = 2;
        illegal_observed.observed_move_usi = "7g7e";
        expect_invalid([&] { (void)join_training_record(illegal_observed, resolve, events); },
                       "違法手を observed move にすると join が拒否する");

        // ply と着手の組が GameAux と一致しなければ拒否する
        TrainingRecord mismatched = base;
        mismatched.observed_move_usi = "7g7f";
        expect_invalid([&] { (void)join_training_record(mismatched, resolve, events); },
                       "ply 1 で別の着手を指定すると join が拒否する");

        // BoardState が無い ply と game_id は拒否する
        TrainingRecord missing_ply = base;
        missing_ply.ply = 9;
        expect_invalid([&] { (void)join_training_record(missing_ply, resolve, events); },
                       "BoardState の無い ply を拒否する");

        TrainingRecord other_game = base;
        other_game.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAW";
        expect_invalid([&] { (void)join_training_record(other_game, resolve, events); }, "別の game_id を拒否する");
    }

    // join: JSONL から読んだ record でも同じ結果になる
    {
        GameHistoryRecorder history = build_history();
        std::istringstream input(serialize_training_jsonl(std::vector<TrainingRecord>{base}));
        const std::vector<TrainingRecord> loaded = read_training_jsonl(input);
        check(loaded.size() == 1, "JSONL から1件読める");
        const JoinedTrainingRecord joined =
            join_training_record(loaded.front(), make_span_board_resolver(history.board_states()), history.events());
        check(joined.record == base, "join 結果は読込後の record を保持する");
    }

    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査に失敗しました\n";
        return 1;
    }
    std::cout << "training_record_test: all checks passed\n";
    return 0;
}
