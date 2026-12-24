#undef NDEBUG
#include "kadoka/kirari_policy/kirari_participant.hpp"
#include "kadoka/kirari_policy/kirari_policy.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::kirari;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手なら true]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [contains_move: 合法手の列に指定の手があるかを判定する],
//   引数: [moves: 合法手の列] [move: 探す手],
//   戻り値: [含まれれば true]
// }
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [find_step: 盤上の駒の移動（from から to）を合法手から探す],
//   引数: [position: 局面] [from_file: 元の筋] [from_rank: 元の段] [to_file: 先の筋] [to_rank: 先の段],
//   戻り値: [見つかった手。無ければ例外]
// }
Move find_step(const Position& position, std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file,
               std::uint8_t to_rank) {
    for (const Move& move : generate_legal_moves(position)) {
        if (move.from && move.from->file == from_file && move.from->rank == from_rank && move.to.file == to_file &&
            move.to.rank == to_rank) {
            return move;
        }
    }
    throw std::logic_error("expected step is not legal in the fixture");
}

// {
//   責務: [mirror_move: 盤の 180 度回転と先後反転に対応する手を作る（対称局面の比較用）],
//   引数: [move: 元の手],
//   戻り値: [座標を 10 - 値 にした手]
// }
Move mirror_move(const Move& move) {
    Move mirrored = move;
    if (move.from) {
        mirrored.from =
            Square{static_cast<std::uint8_t>(10 - move.from->file), static_cast<std::uint8_t>(10 - move.from->rank)};
    }
    mirrored.to = Square{static_cast<std::uint8_t>(10 - move.to.file), static_cast<std::uint8_t>(10 - move.to.rank)};
    return mirrored;
}

// {
//   責務: [same_entries: 疎な入力の列が完全に一致するかを判定する],
//   引数: [lhs: 一方の入力] [rhs: もう一方の入力],
//   戻り値: [添字と値がすべて一致すれば true]
// }
bool same_entries(const std::vector<SparseEntry>& lhs, const std::vector<SparseEntry>& rhs) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (lhs[i].index != rhs[i].index || lhs[i].value != rhs[i].value) {
            return false;
        }
    }
    return true;
}

// {
//   責務: [count_index: 疎な入力の中で指定の添字が出る回数を数える],
//   引数: [entries: 入力] [index: 数える添字],
//   戻り値: [出現回数]
// }
std::size_t count_index(const std::vector<SparseEntry>& entries, std::uint32_t index) {
    std::size_t count = 0;
    for (const SparseEntry& entry : entries) {
        if (entry.index == index) {
            ++count;
        }
    }
    return count;
}

// {
//   責務: [slot_base: 遷移スロット i の先頭添字を返す（状態側 2282 成分の後ろに並ぶ）],
//   引数: [slot: スロット番号],
//   戻り値: [スロットの先頭添字]
// }
std::uint32_t slot_base(std::uint32_t slot) {
    return static_cast<std::uint32_t>(2282U + 168U * slot);
}

// 合法手を 1 手ずつ進めた局面列を作る。各手は先頭の合法手を使う（決定的）
std::vector<Position> legal_chain(std::size_t plies) {
    std::vector<Position> chain{Position::startpos()};
    for (std::size_t i = 0; i < plies; ++i) {
        const std::vector<Move> moves = generate_legal_moves(chain.back());
        chain.push_back(chain.back().after_move(moves.front()));
    }
    return chain;
}

} // namespace

int main() {
    // 設定の範囲外は拒否する（履歴長、隠れ層、top_k、温度、初期重み、直感閾値）
    {
        const auto rejects = [](const KirariPolicyConfig& config) {
            try {
                KirariPolicyEngine engine(config);
                return false;
            } catch (const std::invalid_argument&) {
                return true;
            }
        };
        KirariPolicyConfig config;
        config.history_length = kMaxHistoryLength + 1U;
        assert(rejects(config));
        config = {};
        config.hidden_dim = 0;
        assert(rejects(config));
        config = {};
        config.top_k = 0;
        assert(rejects(config));
        config = {};
        config.temperature = 0.0;
        assert(rejects(config));
        config = {};
        config.init_scale = -1.0;
        assert(rejects(config));
        config = {};
        config.intuition_margin = std::nan("");
        assert(rejects(config));
        assert(!rejects(KirariPolicyConfig{}));
    }

    // 入力幅は 2282 + H × 168。H = 0 は現局面だけの対照になる
    {
        assert(input_dimension(0) == 2282U);
        assert(input_dimension(4) == 2282U + 4U * 168U);
        assert(input_dimension(16) == 2282U + 16U * 168U);
    }

    // 履歴の欠損（履歴不足）は欠損成分で表し、存在成分は立てない
    {
        const Position start = Position::startpos();
        const std::vector<Position> only{start};
        const std::vector<SparseEntry> entries = build_position_input(start, only, 8);
        for (std::uint32_t slot = 0; slot < 8; ++slot) {
            assert(count_index(entries, slot_base(slot) + 167U) == 1U);
            assert(count_index(entries, slot_base(slot) + 166U) == 0U);
        }
    }

    // 履歴の先頭が足りない時は、足りる分だけ存在成分を立てる
    {
        const std::vector<Position> chain = legal_chain(3);
        const std::vector<SparseEntry> entries = build_position_input(chain.back(), chain, 8);
        assert(count_index(entries, slot_base(0) + 166U) == 1U);
        assert(count_index(entries, slot_base(1) + 166U) == 1U);
        assert(count_index(entries, slot_base(2) + 166U) == 1U);
        assert(count_index(entries, slot_base(3) + 166U) == 0U);
        assert(count_index(entries, slot_base(3) + 167U) == 1U);
    }

    // 窓の外の古い局面と未来の局面は入力に影響しない（H = 2 は直近 3 局面だけを見る）
    {
        const std::vector<Position> chain = legal_chain(4);
        const std::vector<Position> base{chain[2], chain[3], chain[4]};
        const std::vector<Position> with_older{chain[0], chain[1], chain[2], chain[3], chain[4]};
        const std::vector<Position> with_other{Position::startpos(), Position::startpos(), chain[2], chain[3],
                                               chain[4]};
        assert(same_entries(build_position_input(chain[4], base, 2), build_position_input(chain[4], with_older, 2)));
        assert(same_entries(build_position_input(chain[4], base, 2), build_position_input(chain[4], with_other, 2)));
    }

    // 同じ現局面でも履歴が違えば入力が違う。H = 0 は履歴を読まない
    {
        const std::vector<Position> chain = legal_chain(2);
        const std::vector<Position> with_history{chain[0], chain[1], chain[2]};
        const std::vector<Position> without{chain[2]};
        assert(
            !same_entries(build_position_input(chain[2], with_history, 4), build_position_input(chain[2], without, 4)));
        assert(
            same_entries(build_position_input(chain[2], with_history, 0), build_position_input(chain[2], without, 0)));
    }

    // 先後反転（180 度回転）した同形の局面は、対応する手に同じ logit を返す
    {
        const Position black = Position::startpos();
        const Position white = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
        const std::vector<Move> black_moves = generate_legal_moves(black);
        const std::vector<Move> white_moves = generate_legal_moves(white);
        assert(black_moves.size() == white_moves.size());
        for (const std::uint32_t history : {0U, 8U}) {
            KirariPolicyConfig config;
            config.history_length = history;
            const KirariPolicyNetwork network(config);
            const std::vector<Position> black_history{black};
            const std::vector<Position> white_history{white};
            const std::vector<double> black_logits = network.score_moves(black, black_history, black_moves);
            const std::vector<double> white_logits = network.score_moves(white, white_history, white_moves);
            for (std::size_t i = 0; i < black_moves.size(); ++i) {
                const Move mirrored = mirror_move(black_moves[i]);
                bool matched = false;
                for (std::size_t j = 0; j < white_moves.size(); ++j) {
                    if (same_move(white_moves[j], mirrored)) {
                        assert(std::fabs(white_logits[j] - black_logits[i]) < 1e-12);
                        matched = true;
                        break;
                    }
                }
                assert(matched);
            }
        }
    }

    // 同点（初期重み 0）は手の並びが先の合法手を選ぶ
    {
        KirariPolicyConfig config;
        config.init_scale = 0.0;
        KirariPolicyEngine engine(config);
        const Position start = Position::startpos();
        const SearchResult result = engine.search(start, SearchLimits{});
        assert(same_move(result.best_move, generate_legal_moves(start).front()));
        assert(result.info.find("margin=0.000000") != std::string::npos);
    }

    // 合法手だけを返す（履歴つき要求で 40 手進める）
    {
        KirariPolicyEngine engine(KirariPolicyConfig{});
        std::vector<Position> chain{Position::startpos()};
        for (int ply = 0; ply < 40; ++ply) {
            const Position& current = chain.back();
            if (adjudicate_terminal_position(current).status != TerminalPositionStatus::Ongoing) {
                break;
            }
            const SearchRequest request{current, SearchLimits{}, SearchHistoryView{chain}};
            const SearchResult result = engine.search(request);
            assert(contains_move(generate_legal_moves(current), result.best_move));
            assert(result.info.find("stop=scored") != std::string::npos);
            chain.push_back(current.after_move(result.best_move));
        }
        assert(chain.size() > 2U);
    }

    // 履歴つき要求は、履歴が空・末尾が不一致なら拒否する
    {
        KirariPolicyEngine engine(KirariPolicyConfig{});
        const Position start = Position::startpos();
        const SearchRequest empty_history{start, SearchLimits{}, SearchHistoryView{}};
        bool empty_rejected = false;
        try {
            static_cast<void>(engine.search(empty_history));
        } catch (const std::invalid_argument&) {
            empty_rejected = true;
        }
        assert(empty_rejected);

        const Position moved = start.after_move(find_step(start, 7, 7, 7, 6));
        const std::vector<Position> wrong{start};
        const SearchRequest mismatch{moved, SearchLimits{}, SearchHistoryView{wrong}};
        bool mismatch_rejected = false;
        try {
            static_cast<void>(engine.search(mismatch));
        } catch (const std::invalid_argument&) {
            mismatch_rejected = true;
        }
        assert(mismatch_rejected);
    }

    // 終局（詰み・合法手なし）は指さずに理由を返す（Core の判定に従う）
    {
        KirariPolicyEngine engine(KirariPolicyConfig{});
        const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
        const SearchResult mated = engine.search(mate, SearchLimits{});
        assert(mated.info.find("stop=terminal") != std::string::npos);
        assert(mated.nodes == 0U);
        const Position empty = Position::from_sfen("9/9/9/9/9/9/9/9/9 b - 1");
        const SearchResult none = engine.search(empty, SearchLimits{});
        assert(none.info.find("stop=terminal") != std::string::npos);
        assert(none.nodes == 0U);
    }

    // 中断要求は次の探索で fallback を返し、取り消すと通常に戻る
    {
        KirariPolicyEngine engine(KirariPolicyConfig{});
        const Position start = Position::startpos();
        engine.request_cancel();
        assert(engine.cancel_requested());
        const SearchResult cancelled = engine.search(start, SearchLimits{});
        assert(cancelled.info.find("stop=cancel") != std::string::npos);
        assert(cancelled.nodes == 0U);
        assert(same_move(cancelled.best_move, generate_legal_moves(start).front()));
        engine.clear_cancel();
        assert(!engine.cancel_requested());
        assert(engine.search(start, SearchLimits{}).info.find("stop=scored") != std::string::npos);
    }

    // SampleTopK は同じ局面・同じ seed なら同じ手を返す。top_k = 1 は Argmax と同じ
    {
        KirariPolicyConfig sample;
        sample.selection = KirariSelection::SampleTopK;
        sample.seed = 7;
        sample.init_scale = 0.5;
        KirariPolicyEngine first(sample);
        KirariPolicyEngine second(sample);
        const Position start = Position::startpos();
        const Move once = first.search(start, SearchLimits{}).best_move;
        const Move again = second.search(start, SearchLimits{}).best_move;
        assert(same_move(once, again));
        assert(contains_move(generate_legal_moves(start), once));

        KirariPolicyConfig top_one = sample;
        top_one.top_k = 1;
        KirariPolicyConfig argmax = sample;
        argmax.selection = KirariSelection::Argmax;
        const Move picked = KirariPolicyEngine(top_one).search(start, SearchLimits{}).best_move;
        const Move best = KirariPolicyEngine(argmax).search(start, SearchLimits{}).best_move;
        assert(same_move(picked, best));
    }

    // 個体は Registry に登録でき、ID は設定で変わり、同じ ID の再登録は拒否する
    {
        kadoka::best::ParticipantRegistry registry;
        const kadoka::best::Participant registered = register_kirari_participant(registry, KirariPolicyConfig{});
        assert(registered.family == "kirari_policy");
        assert(!registered.id.value.empty());
        KirariPolicyConfig other;
        other.seed = 2;
        assert(make_kirari_participant(other).id.value != registered.id.value);
        bool duplicate_rejected = false;
        try {
            static_cast<void>(register_kirari_participant(registry, KirariPolicyConfig{}));
        } catch (const std::invalid_argument&) {
            duplicate_rejected = true;
        }
        assert(duplicate_rejected);
    }

    // 千日手になる手は除外する（Core の千日手判定を使う。仮の既定、Issue #469）
    {
        KirariPolicyEngine engine(KirariPolicyConfig{});
        // 玉だけの局面で、5i5h 5a5b 5h5i 5b5a を 2 周してから 5i5h 5a5b 5h5i と進めた 11 手の局面を作る
        const std::uint8_t steps[4][4] = {{5, 9, 5, 8}, {5, 1, 5, 2}, {5, 8, 5, 9}, {5, 2, 5, 1}};
        std::vector<Position> chain{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
        for (std::size_t ply = 0; ply < 11U; ++ply) {
            const auto& step = steps[ply % 4U];
            chain.push_back(chain.back().after_move(find_step(chain.back(), step[0], step[1], step[2], step[3])));
        }
        const Position current = chain.back();
        // 後手の 5b5a で開始局面が 4 回目に現れ、Core の判定は引き分けになる
        const Move repeat = find_step(current, 5, 2, 5, 1);
        std::vector<Position> with_repeat = chain;
        with_repeat.push_back(current.after_move(repeat));
        assert(adjudicate_repetition(with_repeat).status != RepetitionStatus::None);

        const SearchRequest request{current, SearchLimits{}, SearchHistoryView{chain}};
        const SearchResult result = engine.search(request);
        assert(contains_move(generate_legal_moves(current), result.best_move));
        assert(!same_move(result.best_move, repeat));
        assert(result.info.find("repetition_excluded=1") != std::string::npos);
        assert(result.info.find("repetition=all_excluded") == std::string::npos);
    }

    // 1 手の教師 CE 更新は損失を下げ、教師の手を最良にする。不正な入力は重みを変えない
    {
        KirariPolicyNetwork network(KirariPolicyConfig{});
        const Position start = Position::startpos();
        const std::vector<Position> history{start};
        const std::vector<Move> moves = generate_legal_moves(start);
        const std::size_t teacher = moves.size() - 1U;
        const std::string before = network.save_text();
        const auto throws_invalid = [&network, &start, &history, &moves](std::size_t index, double rate) {
            try {
                network.train_step_cross_entropy(start, history, moves, index, rate);
                return false;
            } catch (const std::invalid_argument&) {
                return true;
            }
        };
        assert(throws_invalid(moves.size(), 0.1));
        assert(throws_invalid(teacher, 0.0));
        assert(throws_invalid(teacher, std::nan("")));
        assert(network.save_text() == before);

        const double first = network.train_step_cross_entropy(start, history, moves, teacher, 0.1);
        double last = first;
        for (int step = 0; step < 300; ++step) {
            last = network.train_step_cross_entropy(start, history, moves, teacher, 0.1);
        }
        assert(std::isfinite(first) && first > 0.0);
        assert(last < first);
        const std::vector<double> logits = network.score_moves(start, history, moves);
        const auto best = std::max_element(logits.begin(), logits.end()) - logits.begin();
        assert(static_cast<std::size_t>(best) == teacher);
    }

    // 保存した重みは同じ logit を返し、壊れた入力は拒否する（モデル版の復元）
    {
        KirariPolicyConfig config;
        config.seed = 7;
        KirariPolicyNetwork network(config);
        const Position start = Position::startpos();
        const std::vector<Position> history{start};
        const std::vector<Move> moves = generate_legal_moves(start);
        network.train_step_cross_entropy(start, history, moves, 0, 0.05);
        const std::string saved = network.save_text();

        const KirariPolicyNetwork restored = KirariPolicyNetwork::load_text(saved);
        assert(restored.save_text() == saved);
        assert(restored.history_length() == config.history_length);
        assert(restored.score_moves(start, history, moves) == network.score_moves(start, history, moves));

        const auto rejects = [](const std::string& text) {
            try {
                static_cast<void>(KirariPolicyNetwork::load_text(text));
                return false;
            } catch (const std::invalid_argument&) {
                return true;
            }
        };
        std::string wrong_version = saved;
        wrong_version.replace(wrong_version.find("v1"), 2, "v2");
        assert(rejects(wrong_version));
        assert(rejects(saved + "0.5\n"));
        assert(rejects(saved.substr(0, saved.size() / 2)));
        // 最後の行（出力層）を nan に置き換えると有限性の検査で拒否する
        assert(rejects(saved.substr(0, saved.rfind('\n', saved.size() - 2) + 1) + "nan\n"));
        assert(rejects("kirari_policy_weights v1\n-1 16 2282\n"));
        assert(rejects("kirari_policy_weights v1\n0 16 999\n"));
        assert(rejects("kirari_policy_weights v1\n0 0 2282\n"));
        assert(rejects("not a weights text\n"));
    }

    // 固定条件の対局を 1 局行い、両者とも不正手を出さないことを確かめる（学習前の方策の合法性）
    {
        KirariPolicyEngine black(KirariPolicyConfig{});
        KirariPolicyConfig white_config;
        white_config.history_length = 0;
        KirariPolicyEngine white(white_config);
        const runtime::MatchResult played =
            runtime::run_headless_match(black, white, Position::startpos(), runtime::MatchLimits{});
        assert(played.black_illegal_outputs == 0U);
        assert(played.white_illegal_outputs == 0U);
        assert(!played.accepted_moves.empty());
    }

    // 最近値法の百分位は、昇順の順位 ceil(p × n / 100) の値を返す（推論時間の p50 と p95 の算出）
    {
        const std::vector<double> samples{5.0, 1.0, 4.0, 2.0, 3.0};
        assert(nearest_rank_percentile(samples, 50.0) == 3.0);
        assert(nearest_rank_percentile(samples, 95.0) == 5.0);
        assert(nearest_rank_percentile(samples, 100.0) == 5.0);
        // 小さい百分位は 1 位に丸める
        assert(nearest_rank_percentile(samples, 1.0) == 1.0);
        // 20 件での 95 パーセンタイルは 19 位（浮動小数の丸めで 20 位にならない）
        std::vector<double> twenty;
        for (int value = 1; value <= 20; ++value) {
            twenty.push_back(static_cast<double>(value));
        }
        assert(nearest_rank_percentile(twenty, 95.0) == 19.0);
        // 空の測定、範囲外の百分位、非有限の測定は拒否する
        const auto rejects_percentile = [](const std::vector<double>& values, double percent) {
            try {
                (void)nearest_rank_percentile(values, percent);
                return false;
            } catch (const std::invalid_argument&) {
                return true;
            }
        };
        assert(rejects_percentile({}, 50.0));
        assert(rejects_percentile(samples, 0.0));
        assert(rejects_percentile(samples, 100.5));
        assert(rejects_percentile(samples, std::nan("")));
        assert(rejects_percentile({1.0, std::nan("")}, 50.0));
    }

    // モデルの重みの総数は、保存テキストに書かれる値の数と一致する
    {
        KirariPolicyConfig config;
        config.history_length = 2;
        const KirariPolicyNetwork network(config);
        const std::string saved = network.save_text();
        std::size_t values = 0;
        std::istringstream lines(saved);
        std::string line;
        std::getline(lines, line);
        std::getline(lines, line);
        while (std::getline(lines, line)) {
            std::istringstream tokens(line);
            std::string token;
            while (tokens >> token) {
                ++values;
            }
        }
        assert(network.parameter_count() == values);
        assert(network.parameter_count() > 0U);
    }

    return 0;
}
