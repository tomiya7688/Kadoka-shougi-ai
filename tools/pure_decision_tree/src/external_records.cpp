#include "kadoka/decision_tree/external_records.hpp"

#include "kadoka/decision_tree/features.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/training/core_history_parser.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::decision_tree {

namespace {

/*
{
  "責務": { "same_move": "2 つの指し手が同じ手かを、移動元・移動先・駒打ち・成りで比べる" },
  "引数": { "a": "比べる手", "b": "比べる手" },
  "戻り値": { "same": "同じ手なら true" },
  "副作用": { "なし": "値を変えない" }
}
*/
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/*
{
  "責務": { "is_legal_move": "指し手が局面の合法手の中にあるかを Core の合法手生成で調べる" },
  "引数": { "position": "局面", "move": "調べる手" },
  "戻り値": { "legal": "合法なら true" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
bool is_legal_move(const Position& position, const Move& move) {
    const std::vector<Move> legal = generate_legal_moves(position);
    return std::any_of(legal.begin(), legal.end(), [&](const Move& candidate) { return same_move(candidate, move); });
}

/*
{
  "責務": { "ReplayedGame": "外部棋譜を replay した 1 対局の行と結果を、追加前の一時領域として保持する" },
  "フィールド": {
    "rows": "局面ごとの特徴・手番側・探索の目標値（記録順）",
    "movers": "局面ごとの手番側",
    "winner": "勝者（無ければ空）",
    "loser": "敗者（無ければ空）"
  }
}
*/
struct ReplayedGame {
    std::vector<std::array<double, kFeatureCount>> features;
    std::vector<Color> movers;
    std::vector<double> search_values;
    std::optional<Color> winner;
    std::optional<Color> loser;
};

/*
{
  "責務": { "replay_game": "外部棋譜の 1 対局を開始局面から指し直し、手番視点の行と結果を集める" },
  "処理": [
    "先頭の盤面記録の SFEN を開始局面として読み、読めなければ対局を除外する",
    "盤面記録ごとに分かれている手の記録を、記録順に 1 本の手順として並べる",
    "Accepted の手だけを進め、合法手でない手が来た時は対局を除外する",
    "投了の手は行を作らず、敗者として記録して止める",
    "終局の結果（terminal）があれば勝者・敗者を採る",
    "各着手の前に局面の特徴と探索の目標値を記録する"
  ],
  "引数": { "parts": "同じ対局の盤面記録（記録順）" },
  "戻り値": { "game": "行と結果。除外する対局は std::nullopt" },
  "副作用": { "なし": "局面は対局ごとに作り直す" }
}
*/
std::optional<ReplayedGame> replay_game(const std::vector<const training::ParsedRecord*>& parts) {
    if (parts.empty()) {
        return std::nullopt;
    }
    Position position = Position::startpos();
    try {
        position = Position::from_sfen(parts.front()->sfen);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    ReplayedGame game;
    std::vector<const training::ParsedEvent*> events;
    for (const training::ParsedRecord* part : parts) {
        for (const training::ParsedEvent& event : part->events) {
            events.push_back(&event);
        }
    }
    for (const training::ParsedEvent* event_ptr : events) {
        const training::ParsedEvent& event = *event_ptr;
        if (event.type == training::ParsedEventType::Terminal) {
            if (event.terminal) {
                game.winner = event.terminal->winner;
                game.loser = event.terminal->loser;
            }
            continue;
        }
        if (!event.action || !event.actor) {
            continue;
        }
        if (event.action->type == runtime::PlayerActionType::Resign) {
            game.loser = *event.actor;
            game.winner = *event.actor == Color::Black ? Color::White : Color::Black;
            break;
        }
        // 合法でない試行は棋譜に残るが、対局の手ではないので読み飛ばす
        if (!event.result || event.result->status != runtime::ActionResultStatus::Accepted) {
            continue;
        }
        if (!event.action->move || !is_legal_move(position, *event.action->move)) {
            return std::nullopt;
        }
        if (position.side_to_move() != *event.actor) {
            return std::nullopt;
        }
        game.features.push_back(extract_features(position));
        game.movers.push_back(position.side_to_move());
        game.search_values.push_back(search_value_of(position));
        position = position.after_move(*event.action->move);
    }
    return game;
}

} // namespace

/*
{
  "責務": { "read_core_history": "Core の盤面 JSONL と補助 JSONL（棋譜の手と結果）を読み、対局の記録の列にする" },
  "処理": [
    "training の CoreHistoryParser で 2 つの入力を結合する",
    "解析エラーが 1 件でもあれば例外にし、壊れた棋譜を黙って混ぜない"
  ],
  "引数": {
    "board": "盤面 JSONL（schema kadoka.board_state）",
    "aux": "補助 JSONL（schema kadoka.game_aux）"
  },
  "戻り値": { "records": "対局ごとの解析結果（記録順）" },
  "エラー": { "std::invalid_argument": "解析エラーがある、または入力が読めない" }
}
*/
std::vector<training::ParsedRecord> read_core_history(std::istream& board, std::istream& aux) {
    const std::vector<training::ParserSource> sources{
        training::ParserSource{"board.jsonl", &board},
        training::ParserSource{"aux.jsonl", &aux},
    };
    training::CollectingParsedRecordSink sink;
    try {
        const training::CoreHistoryParser parser;
        static_cast<void>(parser.parse(sources, sink));
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("external record read failed: ") + error.what());
    }
    if (!sink.errors().empty()) {
        throw std::invalid_argument("external record has parse errors: " + sink.errors().front().message);
    }
    return std::move(sink.records());
}

/*
{
  "責務": { "append_external_records": "外部棋譜の対局を、手番視点の行にして学習・検証データへ対局単位で追加する" },
  "処理": [
    "対局ごとに開始局面から Accepted の手を Core の合法手で確かめながら指し、各局面の特徴を記録する",
    "投了・終局の結果があれば勝ち +1・負け -1 を付け、無ければ探索の評価 search_value_of を付ける（自己生成と同じ規則）",
    "対局の番号（記録の順）が heldout_modulo の倍数なら検証データ、それ以外は学習データへ入れる",
    "合法でない手や読めない開始局面を含む対局は、行を作らず除外する"
  ],
  "引数": {
    "split": "追加先の学習・検証データ",
    "records": "外部棋譜の盤面記録（read_core_history の結果。同じ game_id が続く記録を 1 対局とする）",
    "heldout_modulo": "対局番号がこの値の倍数の対局を検証データにする（2 以上）",
    "first_group": "この棋譜の先頭対局の group 番号（自己生成の対局番号と重ならない値）"
  },
  "戻り値": { "report": "取り込みの件数" },
  "副作用": { "split": "行が増える" },
  "エラー": { "std::invalid_argument": "heldout_modulo が 2 未満" },
  "補足": ["外部棋譜の未決着の目標値は暫定の探索設定を使う（#476）"]
}
*/
ExternalImportReport append_external_records(SplitDataset& split, const std::vector<training::ParsedRecord>& records,
                                             std::uint32_t heldout_modulo, std::uint32_t first_group) {
    if (heldout_modulo < 2) {
        throw std::invalid_argument("external heldout_modulo must be at least 2");
    }
    ExternalImportReport report;
    // 盤面記録は手数ごとに分かれるので、同じ game_id が続く記録を 1 対局にまとめる
    std::vector<std::vector<const training::ParsedRecord*>> games;
    for (const training::ParsedRecord& record : records) {
        if (games.empty() || games.back().front()->game_id != record.game_id) {
            games.emplace_back();
        }
        games.back().push_back(&record);
    }
    for (std::size_t index = 0; index < games.size(); ++index) {
        const std::optional<ReplayedGame> replayed = replay_game(games[index]);
        if (!replayed) {
            ++report.games_skipped;
            continue;
        }
        const auto group = first_group + static_cast<std::uint32_t>(index);
        Dataset& target = index % heldout_modulo == 0 ? split.heldout : split.train;
        for (std::size_t i = 0; i < replayed->features.size(); ++i) {
            const Color mover = replayed->movers[i];
            double target_value = replayed->search_values[i];
            if (replayed->winner && *replayed->winner == mover) {
                target_value = 1.0;
            } else if (replayed->loser && *replayed->loser == mover) {
                target_value = -1.0;
            }
            target.features.emplace_back(replayed->features[i].begin(), replayed->features[i].end());
            target.targets.push_back(target_value);
            target.groups.push_back(group);
            ++report.rows;
        }
        ++report.games_imported;
    }
    return report;
}

} // namespace kadoka::shogi::decision_tree
