#undef NDEBUG
#include "kadoka/hitomodoki/hitomodoki.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::hitomodoki;

namespace {

// {
//   責務: [build_random_game: 開始局面から、固定の乱数で合法手を選んだ局面列を作る（#315 の試験用）],
//   引数: [plies: 最大手数] [seed: 乱数の種],
//   戻り値: [初期局面から終局または最大手数までの局面列]
// }
std::vector<Position> build_random_game(int plies, std::uint64_t seed) {
    std::vector<Position> history{Position::startpos()};
    std::uint64_t state = seed;
    for (int ply = 0; ply < plies; ++ply) {
        const Position& current = history.back();
        if (adjudicate_terminal_position(current).status != TerminalPositionStatus::Ongoing) {
            break;
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            break;
        }
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const std::size_t index = static_cast<std::size_t>((state >> 33) % moves.size());
        history.push_back(current.after_move(moves[index]));
    }
    return history;
}

// {
//   責務: [same_token: 2 つの token が全フィールドで一致するかを判定する],
//   引数: [lhs: 比較する一方の token] [rhs: 比較するもう一方の token],
//   戻り値: [全フィールドが一致すれば true]
// }
bool same_token(const SequenceToken& lhs, const SequenceToken& rhs) {
    return lhs.mover == rhs.mover && lhs.gain_cp == rhs.gain_cp && lhs.returns_to_seen == rhs.returns_to_seen;
}

// {
//   責務: [play_usi_line: 開始局面から USI の手順を指した局面列を作る],
//   引数: [moves: USI 表記の手の列],
//   戻り値: [初期局面から各手を適用した局面列]
// }
std::vector<Position> play_usi_line(const std::vector<const char*>& moves) {
    std::vector<Position> history{Position::startpos()};
    for (const char* text : moves) {
        const std::optional<Move> move = move_from_usi(history.back(), text);
        assert(move.has_value());
        history.push_back(history.back().after_move(*move));
    }
    return history;
}

// {
//   責務: [find_arm: 根の手の採点のうち、指定の USI 手に対応するものを返す],
//   引数: [decision: 判断結果] [root: 根局面] [usi: 探す手],
//   戻り値: [見つかった採点。無ければ assert で止まる]
// }
HitomodokiArm find_arm(const HitomodokiDecision& decision, const Position& root, const char* usi) {
    for (const HitomodokiArm& arm : decision.arms) {
        if (move_to_usi(arm.move) == usi) {
            return arm;
        }
    }
    assert(false && "arm not found");
    return {};
}

} // namespace

int main() {
    // 1. token は history[i] から history[i + 1] への 1 手だけで決まり、未来の局面を足しても先頭の token は変わらない（因果性）
    {
        const std::vector<Position> game = build_random_game(40, 7);
        const std::vector<SequenceToken> full = tokenize_history(game);
        assert(full.size() == game.size() - 1);
        for (std::size_t length = 2; length <= game.size(); ++length) {
            const std::vector<SequenceToken> prefix = tokenize_history(std::span<const Position>(game).first(length));
            assert(prefix.size() == length - 1);
            for (std::size_t index = 0; index < prefix.size(); ++index) {
                assert(same_token(prefix[index], full[index]));
            }
        }
    }

    // 2. 文脈窓 0（現在局面のみ）と、履歴が現在局面 1 つだけの判断は、どの局面でも同じ結果になる（部分履歴の縮退）
    {
        const HitomodokiConfig position_only{};
        HitomodokiConfig no_context = position_only;
        no_context.context_length = 0;
        const std::vector<Position> game = build_random_game(30, 11);
        for (std::size_t length = 1; length <= game.size(); ++length) {
            const std::span<const Position> prefix = std::span<const Position>(game).first(length);
            const std::span<const Position> single = std::span<const Position>(game).subspan(length - 1, 1);
            const HitomodokiDecision with_history = decide_hitomodoki(prefix, no_context);
            const HitomodokiDecision only_current = decide_hitomodoki(single, no_context);
            assert(move_to_usi(with_history.result.best_move) == move_to_usi(only_current.result.best_move));
            assert(with_history.value_cp == only_current.value_cp);
            assert(with_history.trend_cp == 0.0);
        }
    }

    // 3. 同じ入力からは同じ判断になる（乱数を使わない）
    {
        const std::vector<Position> game = build_random_game(25, 3);
        const HitomodokiDecision first = decide_hitomodoki(game, HitomodokiConfig{});
        const HitomodokiDecision second = decide_hitomodoki(game, HitomodokiConfig{});
        assert(move_to_usi(first.result.best_move) == move_to_usi(second.result.best_move));
        assert(first.value_cp == second.value_cp);
        assert(first.stop == "none");
    }

    // 4. 王を 5i→5h→5i、5a→5b→5a と往復させると、4 手目で開始局面に戻る。
    //    文脈窓が開始局面を含む時だけ、5i5h（開始直後の局面へ戻る手）に既出の減点が付く
    {
        const std::vector<Position> line = play_usi_line({"5i5h", "5a5b", "5h5i", "5b5a"});
        assert(detail::same_position(line.front(), line.back()));

        const std::vector<SequenceToken> tokens = tokenize_history(line);
        assert(tokens.size() == 4);
        assert(!tokens[0].returns_to_seen && !tokens[1].returns_to_seen && !tokens[2].returns_to_seen);
        assert(tokens[3].returns_to_seen);

        HitomodokiConfig with_context{};
        with_context.context_length = 8;
        const HitomodokiDecision repeated = decide_hitomodoki(line, with_context);
        const HitomodokiArm back_arm = find_arm(repeated, line.back(), "5i5h");
        assert(back_arm.repeated);
        assert(back_arm.score_cp == back_arm.static_cp - with_context.repeat_penalty_cp);

        HitomodokiConfig position_only{};
        position_only.context_length = 0;
        const HitomodokiDecision blind = decide_hitomodoki(line, position_only);
        for (const HitomodokiArm& arm : blind.arms) {
            assert(!arm.repeated);
            assert(arm.score_cp == arm.static_cp);
        }
    }

    // 5. 文脈の評価推移は、新しい手ほど重く、古い手ほど軽く数える（減衰の向き）
    {
        HitomodokiConfig config{};
        config.context_length = 2;
        config.decay = 0.5;
        // 古い手: 根側 gain 0、新しい手: 相手側 gain 0 と、根側 gain 100 を組み替えて向きを確かめる
        const std::vector<SequenceToken> newest_root{{Color::White, 0, false}, {Color::Black, 100, false}};
        const std::vector<SequenceToken> newest_opponent{{Color::Black, 100, false}, {Color::White, 0, false}};
        const double root_last = sequence_trend_cp(newest_root, config, Color::Black);
        const double opponent_last = sequence_trend_cp(newest_opponent, config, Color::Black);
        assert(root_last > opponent_last);
        // 新しい根側の手は重み 1、古い根側の手は重み 0.5 で、重みの和は 1.5
        assert(root_last == 100.0 / 1.5);
        assert(opponent_last == 50.0 / 1.5);

        config.context_length = 1;
        assert(sequence_trend_cp(newest_root, config, Color::Black) == 100.0);
        // 文脈窓が 0 なら推移は 0
        config.context_length = 0;
        assert(sequence_trend_cp(newest_root, config, Color::Black) == 0.0);
    }

    // 6. 終端局面では指さずに理由を返す
    {
        const std::vector<Position> mated{Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1")};
        const HitomodokiDecision decision = decide_hitomodoki(mated, HitomodokiConfig{});
        assert(decision.stop == "terminal");
        assert(decision.arms.empty());
    }

    // 7. Engine: 名前、履歴の利用、履歴つき要求の整合チェック、合法手を返すこと
    {
        HitomodokiEngine engine;
        assert(engine.name() == "hitomodoki");
        assert(engine.history_aware());

        const std::vector<Position> line = play_usi_line({"5i5h", "5a5b", "5h5i", "5b5a"});
        const SearchLimits limits{};
        const SearchRequest request{line.back(), limits, SearchHistoryView{line}};
        const SearchResult result = engine.search(request);
        const std::vector<Move> legal = generate_legal_moves(line.back());
        bool found = false;
        for (const Move& move : legal) {
            found = found || move_to_usi(move) == move_to_usi(result.best_move);
        }
        assert(found);

        // 探索対象を履歴の途中の局面にすると、履歴の末尾と一致しないので拒否される
        bool rejected = false;
        try {
            static_cast<void>(engine.search(SearchRequest{line[1], limits, SearchHistoryView{line}}));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);

        const SearchResult plain = engine.search(Position::startpos(), limits);
        assert(plain.info == "hitomodoki stop=none");
    }

    // 8. 不正な設定と空の履歴は例外にする
    {
        bool thrown = false;
        HitomodokiConfig zero_decay{};
        zero_decay.decay = 0.0;
        try {
            static_cast<void>(HitomodokiEngine(zero_decay));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);

        thrown = false;
        HitomodokiConfig negative_trend{};
        negative_trend.trend_weight_percent = -1;
        try {
            static_cast<void>(decide_hitomodoki(std::vector<Position>{Position::startpos()}, negative_trend));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);

        thrown = false;
        try {
            static_cast<void>(decide_hitomodoki(std::span<const Position>{}, HitomodokiConfig{}));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    // 9. 手動の調整入口: 十分な対局数のある候補だけを比べ、現在より得点率の高い設定だけを選ぶ。自動では呼ばない
    {
        HitomodokiConfig current{};
        HitomodokiConfig better = current;
        better.repeat_penalty_cp = 500;
        HitomodokiConfig short_sample = current;
        short_sample.repeat_penalty_cp = 900;

        // 記録が無いなら現在の設定のまま（安全側）
        assert(select_config_from_league(current, std::vector<HitomodokiLeagueRecord>{}, 10).repeat_penalty_cp ==
               current.repeat_penalty_cp);

        const std::vector<HitomodokiLeagueRecord> records{
            {current, 12.0, 20},
            {better, 14.0, 20},
            {short_sample, 9.0, 9}, // 対局数が 10 に足りないので候補外（得点率は高いが除外）
        };
        const HitomodokiConfig selected = select_config_from_league(current, records, 10);
        assert(selected.repeat_penalty_cp == 500);

        // 現在の設定より高い候補が無ければ変えない
        const std::vector<HitomodokiLeagueRecord> no_gain{{current, 14.0, 20}, {better, 12.0, 20}};
        assert(select_config_from_league(current, no_gain, 10).repeat_penalty_cp == current.repeat_penalty_cp);

        bool thrown = false;
        try {
            static_cast<void>(select_config_from_league(current, records, 0));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    return 0;
}
