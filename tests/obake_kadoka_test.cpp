#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/obake_kadoka/kadoka_brain.hpp"
#include "kadoka/obake_kadoka/kadoka_candidate_generator.hpp"
#include "kadoka/obake_kadoka/kadoka_config.hpp"
#include "kadoka/obake_kadoka/kadoka_distraction.hpp"
#include "kadoka/obake_kadoka/kadoka_engine.hpp"
#include "kadoka/obake_kadoka/kadoka_episode_memory.hpp"
#include "kadoka/obake_kadoka/kadoka_move_util.hpp"
#include "kadoka/obake_kadoka/kadoka_perception.hpp"
#include "kadoka/obake_kadoka/kadoka_presenter.hpp"
#include "kadoka/obake_kadoka/kadoka_random.hpp"
#include "kadoka/obake_kadoka/kadoka_reason.hpp"
#include "kadoka/obake_kadoka/kadoka_telemetry.hpp"
#include "kadoka/obake_kadoka/kadoka_thought_trace.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <cassert>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_kadoka;
using namespace kadoka::shogi::runtime;

namespace {

// 盤面の指定に使う局面。黒の飛車 5e、先手の玉 5i、後手の歩 5c、後手の玉 5a
constexpr const char* kCaptureSfen = "4k4/9/4p4/9/4R4/9/9/9/4K4 b - 1";

// 遮蔽の例。黒の飛車 5e の前に黒の歩 5d があり、遮蔽を見落とすと 5c・5b へ飛べると誤認する（違法手の発生用）
constexpr const char* kBlockedSfen = "4k4/9/9/4P4/4R4/9/9/9/4K4 b - 1";

/* {
  "責務": { "quiet_config": "分析しやすいよう、見落としと無駄な推論と記憶と揺れを切った設定を返す" },
  "処理": ["見落とし・探索抽選・揺れを0にし、無駄な推論を切る", "予算と候補数は既定値のまま"],
  "戻り値": { "config": "テスト用の設定" }
} */
KadokaConfig quiet_config(std::uint64_t seed = 1) {
    KadokaConfig config{};
    config.seed = seed;
    config.distraction_enabled = false;
    config.occlusion_miss_per_10000 = 0;
    config.exploration_per_10000 = 0;
    config.noise_amplitude = 0;
    return config;
}

/* {
  "責務": { "play_plies": "かどかと Core（TurnRunner）で指定手数まで対局し、指し手と拒否の列を返す" },
  "処理": [
    "run_engine_turn で1手ずつ提案させる",
    "IllegalMove なら局面を変えずに同じ手番で再試行させる",
    "指定手数に届くか、上限回数に達したら止める"
  ],
  "引数": { "engine": "かどか", "start": "開始局面", "plies": "指す手数", "attempts": "全体の試行の上限" },
  "戻り値": { "moves": "受理された手（USI）", "illegal": "拒否された回数" }
} */
struct PlayResult {
    std::vector<std::string> moves;
    std::size_t illegal{0};
};

PlayResult play_plies(KadokaEngine& engine, Position start, std::size_t plies, std::size_t attempts) {
    PlayResult result{};
    Position current = start;
    for (std::size_t attempt = 0; attempt < attempts && result.moves.size() < plies; ++attempt) {
        const TurnResult turn = run_engine_turn(engine, current);
        if (turn.status == TurnStatus::IllegalMove) {
            ++result.illegal;
            continue;
        }
        if (turn.status != TurnStatus::MoveApplied) {
            break;
        }
        result.moves.push_back(engine.last_trace().selected_usi);
        current = *turn.next_position;
    }
    return result;
}

/* {
  "責務": { "has_reason": "trace の理由に指定の reason が含まれるかを返す" },
  "引数": { "trace": "調べる trace", "reason": "探す理由" },
  "戻り値": { "found": "含まれれば true" }
} */
bool has_reason(const KadokaThoughtTrace& trace, KadokaReason reason) {
    for (const KadokaReason value : trace.reasons) {
        if (value == reason) {
            return true;
        }
    }
    return false;
}

/* {
  "責務": { "test_candidate": "記憶の試験に使う候補を作る（駒の種類だけを変える）" },
  "引数": { "piece": "駒の種類", "mobility": "到達マス数" },
  "戻り値": { "candidate": "候補" }
} */
KadokaCandidate test_candidate(PieceType piece, std::size_t mobility) {
    KadokaCandidate candidate{};
    candidate.move = Move{Square{5, 5}, Square{5, 4}, PieceType::None, false};
    candidate.piece = piece;
    candidate.mobility = mobility;
    candidate.forward_delta = 1;
    candidate.distance = 1;
    return candidate;
}

/* {
  "責務": { "generate_for": "局面から候補を作る（既定の知覚で、見落としは0、王手の知覚は有効）" },
  "引数": { "sfen": "局面の SFEN" },
  "戻り値": { "candidates": "候補手の列" }
} */
std::vector<KadokaCandidate> generate_for(const char* sfen) {
    const KadokaPerception perception(Position::from_sfen(sfen));
    KadokaRandom rng(1);
    return KadokaCandidateGenerator{}.generate(perception, rng, quiet_config());
}

/* {
  "責務": { "find_move": "候補の中から指定の移動（または打つ手）を探す" },
  "引数": { "candidates": "候補の列", "from": "移動元（打つ手は無し）", "to": "移動先", "drop": "打つ駒（打つ手の時）" },
  "戻り値": { "found": "見つかれば候補、無ければ empty" }
} */
std::optional<KadokaCandidate> find_move(const std::vector<KadokaCandidate>& candidates, std::optional<Square> from,
                                         Square to, PieceType drop = PieceType::None) {
    for (const KadokaCandidate& candidate : candidates) {
        if (candidate.move.to == to && candidate.move.from == from && candidate.move.drop_piece == drop) {
            return candidate;
        }
    }
    return std::nullopt;
}

} // namespace

int main() {
    // --- 設定の検査 ---
    {
        KadokaConfig bad{};
        bad.candidate_limit = 0;
        bool thrown = false;
        try {
            validate_kadoka_config(bad);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);

        KadokaConfig over{};
        over.distraction_rate_per_10000 = 10001;
        thrown = false;
        try {
            KadokaEngine rejected(over);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);

        const auto entries = kadoka_provenance_entries(quiet_config(42));
        assert(entries.front().first == "engine_version" && entries.front().second == kKadokaVersion);
        bool seed_found = false;
        for (const auto& [key, value] : entries) {
            if (key == "seed") {
                seed_found = value == "42";
            }
        }
        assert(seed_found);
    }

    // --- 乱数の再現性 ---
    {
        KadokaRandom lhs(9);
        KadokaRandom rhs(9);
        for (int index = 0; index < 100; ++index) {
            assert(lhs.next_u64() == rhs.next_u64());
        }
    }

    // --- 知覚と候補生成: 合法手一覧を使わずに候補を作る ---
    {
        const Position position = Position::from_sfen(kCaptureSfen);
        const KadokaPerception perception(position);
        const std::vector<PerceivedPiece> own = perception.own_pieces();
        assert(own.size() == 2U); // 飛車と玉

        KadokaRandom rng(1);
        // own_pieces は段・筋の順なので、先頭の飛車を調べる
        const auto rook_reach = perception.reach(own.front(), rng, 0U);
        // 上に1マス（5d）と後手の歩 5c、下に3マス、左右に各4マス。合計13マス
        assert(rook_reach.size() == 13U);
        bool capture_seen = false;
        for (const ReachedSquare& square : rook_reach) {
            capture_seen = capture_seen || square.capture;
        }
        assert(capture_seen);

        const auto candidates = KadokaCandidateGenerator{}.generate(perception, rng, quiet_config());
        assert(!candidates.empty());
    }

    // --- 取れる・これ沢山動く・ここ の理由と、決定的な選択 ---
    {
        KadokaEngine engine(quiet_config());
        const Position position = Position::from_sfen(kCaptureSfen);
        const SearchResult result = engine.search(position, SearchLimits{});
        assert(result.action == EngineAction::Move);
        const KadokaThoughtTrace& trace = engine.last_trace();
        assert(trace.selected_usi == "5e5c");
        assert(has_reason(trace, KadokaReason::CanCapture));
        assert(has_reason(trace, KadokaReason::ManyPlaces));
        assert(has_reason(trace, KadokaReason::SelectedHere));
        assert(trace.summary() == "many_places,can_capture,selected_here");
        assert(KadokaPresenter::thought_text(KadokaReason::CanCapture) == "取れる");
        assert(KadokaPresenter::thought_text(KadokaReason::ManyPlaces) == "これ沢山動く");
        assert(KadokaPresenter::thought_text(KadokaReason::SelectedHere) == "....ここ");
    }

    // --- 同じ seed と同じ入力なら同じ提案列になる（みかんと記憶を含む既定設定） ---
    {
        KadokaConfig config{};
        config.seed = 7;
        KadokaEngine first(config);
        KadokaEngine second(config);
        const PlayResult lhs = play_plies(first, Position::startpos(), 30, 300);
        const PlayResult rhs = play_plies(second, Position::startpos(), 30, 300);
        assert(lhs.moves == rhs.moves);
        assert(lhs.illegal == rhs.illegal);
        assert(lhs.moves.size() == 30U);
    }

    // --- 表示の ON/OFF で提案列が変わらない ---
    {
        KadokaConfig off{};
        off.seed = 11;
        off.presentation_enabled = false;
        KadokaConfig on = off;
        on.presentation_enabled = true;
        KadokaEngine silent(off);
        KadokaEngine shown(on);
        assert(play_plies(silent, Position::startpos(), 20, 200).moves ==
               play_plies(shown, Position::startpos(), 20, 200).moves);
        assert(KadokaPresenter::speech(KadokaSpeechEvent::Move, off).empty());
        assert(KadokaPresenter::speech(KadokaSpeechEvent::Move, on) == "ここ");
        assert(KadokaPresenter::speech(KadokaSpeechEvent::Win, on) == "かった うれしい");
        assert(KadokaPresenter::speech(KadokaSpeechEvent::Lose, on) == "まけた");
        assert(!KadokaPresenter::image_visible(off));
        assert(KadokaPresenter::image_visible(on));
    }

    // --- IllegalMove: 盤面は変わらず、同じ手番で別の候補を出す ---
    {
        KadokaConfig config = quiet_config(3);
        config.occlusion_miss_per_10000 = 10000; // 遮蔽を必ず見落とす
        // 拒否の手順を確かめる局面。採点の旧既定（機動性 4、駒損と玉の安全度 0）を指定して、違法手が出る前提を保つ（#216 の 22 の再調整で既定を変えたため）
        config.mobility_weight = 4;
        config.material_weight = 0;
        config.king_guard_weight = 0;
        KadokaEngine engine(config);
        const Position position = Position::from_sfen(kBlockedSfen);
        std::vector<std::string> proposals;
        std::size_t rejections = 0;
        for (int attempt = 0; attempt < 6; ++attempt) {
            const TurnResult turn = run_engine_turn(engine, position);
            if (turn.status == TurnStatus::IllegalMove) {
                ++rejections;
                // 拒否の時は局面（盤面・手番）が変わらない
                assert(!turn.next_position.has_value());
                proposals.push_back(engine.last_trace().selected_usi);
                continue;
            }
            break;
        }
        assert(rejections >= 1U);
        // 同じ局面で拒否された手は、その後に再提出されない
        for (std::size_t lhs = 0; lhs < proposals.size(); ++lhs) {
            for (std::size_t rhs = lhs + 1; rhs < proposals.size(); ++rhs) {
                assert(proposals[lhs] != proposals[rhs]);
            }
        }
        // 最後の拒否は次の呼び出しで初めて記録されるため、件数は拒否の数以下になる
        assert(engine.stats().illegal <= rejections);
        assert(engine.rejected_log().size() == engine.stats().illegal);
        assert(engine.rejected_log().front().usi == proposals.front());
        assert(engine.memory().entry_count() >= 1U);
    }

    // --- 受理と拒否の経験が記憶へ入り、新しい対局で空に戻る ---
    {
        KadokaEngine engine(quiet_config());
        const Position position = Position::from_sfen(kCaptureSfen);
        const SearchResult first = engine.search(position, SearchLimits{});
        // 同じ局面が来たら拒否とみなす
        const SearchResult second = engine.search(position, SearchLimits{});
        assert(!same_move(second.best_move, first.best_move));
        assert(engine.stats().illegal == 1U);
        assert(engine.memory().entry_count() == 1U);
        assert(engine.last_trace().memory_update == "illegal");
        assert(engine.last_trace().rejected_usi.size() == 1U);

        // 別の局面へ進んだ時は受理とみなす
        const Position next = position.after_move(second.best_move);
        static_cast<void>(engine.search(next, SearchLimits{}));
        assert(engine.stats().accepted == 1U);
        assert(engine.last_trace().memory_update == "accepted");

        // 初期局面は新しい対局の合図。記憶は空へ戻る
        static_cast<void>(engine.search(Position::startpos(), SearchLimits{}));
        assert(engine.memory().entry_count() == 0U);
        assert(engine.stats().games == 2U);
    }

    // --- 記憶の好みが候補順位へ反映される（Brain 単体） ---
    {
        KadokaEpisodeMemory memory;
        const KadokaCandidate rook = test_candidate(PieceType::Rook, 5U);
        const KadokaCandidate silver = test_candidate(PieceType::Silver, 5U);
        for (int index = 0; index < 3; ++index) {
            memory.record_rejected(rook);
        }
        assert(memory.preference(rook) < 0);
        assert(memory.preference(silver) == 0);

        KadokaConfig config = quiet_config();
        config.memory_weight = 60;
        KadokaRandom rng(1);
        const KadokaDistractionOutcome none{};
        const KadokaDecision avoided = KadokaBrain{}.choose({rook, silver}, memory, config, rng, none);
        assert(avoided.candidate_index == 1U);

        // 記憶を切ると、同点は生成順の先頭になる
        config.episode_memory_enabled = false;
        KadokaRandom rng2(1);
        const KadokaDecision plain = KadokaBrain{}.choose({rook, silver}, memory, config, rng2, none);
        assert(plain.candidate_index == 0U);

        // 減点の探索抽選が必ず成功する設定では、減点を無視して先頭を選ぶ
        config.episode_memory_enabled = true;
        config.exploration_per_10000 = 10000;
        KadokaRandom rng3(1);
        const KadokaDecision explored = KadokaBrain{}.choose({rook, silver}, memory, config, rng3, none);
        assert(explored.candidate_index == 0U);
    }

    // --- 無駄な推論: 発生の再現、予算への影響、記憶への非混入 ---
    {
        KadokaConfig config = quiet_config(5);
        config.distraction_enabled = true;
        config.distraction_rate_per_10000 = 10000;
        KadokaRandom rng(5);
        const KadokaDistractionOutcome outcome = KadokaDistraction{}.roll(rng, config);
        assert(outcome.occurred);
        assert(!outcome.reasons.empty() && outcome.reasons.front() == KadokaReason::MikanFound);

        config.distraction_rate_per_10000 = 0;
        KadokaRandom rng_off(5);
        assert(!KadokaDistraction{}.roll(rng_off, config).occurred);

        // 無駄な推論が起きた手番は、候補数と予算が減る。記憶は空のまま
        KadokaConfig busy = quiet_config(8);
        busy.distraction_enabled = true;
        busy.distraction_rate_per_10000 = 10000;
        KadokaEngine engine(busy);
        static_cast<void>(engine.search(Position::from_sfen(kCaptureSfen), SearchLimits{}));
        const KadokaThoughtTrace& trace = engine.last_trace();
        assert(!trace.distraction_reasons.empty());
        assert(trace.candidate_limit_after < trace.candidate_limit_before);
        assert(trace.exploration_budget_after <= trace.exploration_budget_before);
        assert(engine.stats().distractions == 1U);
        assert(engine.memory().entry_count() == 0U);
    }

    // --- 候補が尽きた時は投了を返す ---
    {
        KadokaEngine engine(quiet_config());
        // 玉だけで、すべての候補が拒否された状況を作る
        const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        std::size_t moves_before_resign = 0;
        SearchResult last{};
        for (int attempt = 0; attempt < 200; ++attempt) {
            last = engine.search(position, SearchLimits{});
            if (last.action == EngineAction::Resign) {
                break;
            }
            ++moves_before_resign;
        }
        assert(last.action == EngineAction::Resign);
        assert(moves_before_resign > 0U);
        assert(engine.stats().resigns == 1U);
    }

    // --- GUI 接続点: 1手分の表示内容（発言・画像・脳内の言葉） ---
    {
        KadokaConfig shown = quiet_config(2);
        shown.presentation_enabled = true;
        KadokaEngine engine(shown);
        static_cast<void>(engine.search(Position::from_sfen(kCaptureSfen), SearchLimits{}));
        const KadokaPresentationFrame frame =
            KadokaPresenter::frame_for_turn(engine.last_trace(), KadokaSpeechEvent::Move, shown);
        assert(frame.speech == "ここ");
        assert(frame.image_visible);
        assert(frame.thoughts.size() == 3U);
        assert(frame.thoughts[0] == "これ沢山動く" && frame.thoughts[1] == "取れる" && frame.thoughts[2] == "....ここ");

        KadokaConfig hidden = shown;
        hidden.presentation_enabled = false;
        const KadokaPresentationFrame silent =
            KadokaPresenter::frame_for_turn(engine.last_trace(), KadokaSpeechEvent::Win, hidden);
        assert(silent.speech.empty() && !silent.image_visible);
    }

    // --- 相手の拒否の記録は、棋譜の記録と別の形式で書く ---
    {
        KadokaConfig config = quiet_config(4);
        config.occlusion_miss_per_10000 = 10000;
        KadokaEngine engine(config);
        const Position position = Position::from_sfen(kBlockedSfen);
        static_cast<void>(run_engine_turn(engine, position));
        static_cast<void>(run_engine_turn(engine, position));
        assert(engine.stats().illegal == 1U);
        const std::string jsonl = serialize_rejected_jsonl(engine.rejected_log());
        assert(jsonl.find("\"schema\":\"kadoka.obake_rejected\"") != std::string::npos);
        assert(serialize_legal_game_jsonl({}, 0U).empty());
    }

    // --- 行き所のない手・二歩・王手・玉の露出（知覚の規則）---
    {
        // 二歩: 5 筋に自分の歩があるので、5 筋への歩打ちは作らない。他の筋は作る
        const auto nifu = generate_for("4k4/9/9/9/9/9/4P4/9/4K4 b P 1");
        assert(!find_move(nifu, std::nullopt, Square{5, 4}, PieceType::Pawn).has_value());
        assert(find_move(nifu, std::nullopt, Square{4, 4}, PieceType::Pawn).has_value());

        // 行き所: 歩打ちは1段目へ作らず、桂打ちは1・2段目へ作らない。3段目は作る
        const auto dead = generate_for("4k4/9/9/9/9/9/9/9/4K4 b PN 1");
        assert(!find_move(dead, std::nullopt, Square{4, 1}, PieceType::Pawn).has_value());
        assert(!find_move(dead, std::nullopt, Square{4, 1}, PieceType::Knight).has_value());
        assert(!find_move(dead, std::nullopt, Square{4, 2}, PieceType::Knight).has_value());
        assert(find_move(dead, std::nullopt, Square{4, 3}, PieceType::Knight).has_value());
        assert(find_move(dead, std::nullopt, Square{4, 2}, PieceType::Pawn).has_value());

        // 王手: 1e の飛車が 5e へ動くと、5 筋の 5a の玉に届く（王手の候補）。1d への手は王手ではない
        const auto check = generate_for("4k1r2/9/9/9/8R/9/9/9/4K4 b - 1");
        const auto to_check = find_move(check, Square{1, 5}, Square{5, 5});
        const auto not_check = find_move(check, Square{1, 5}, Square{1, 4});
        assert(to_check.has_value() && to_check->gives_check);
        assert(not_check.has_value() && !not_check->gives_check);

        // 玉の露出: 5e の金は 5a の後手の飛車に 5i の玉を守られている（ピン）。横へ出ると露出し、縦に動けば露出しない
        const auto pin = generate_for("4rk3/9/9/9/4G4/9/9/9/4K4 b - 1");
        const auto sideways = find_move(pin, Square{5, 5}, Square{4, 5});
        const auto along = find_move(pin, Square{5, 5}, Square{5, 4});
        assert(sideways.has_value() && sideways->exposes_king);
        assert(along.has_value() && !along->exposes_king);

        // 王手の知覚を切ると、露出と王手の特徴は付かない
        KadokaConfig off = quiet_config();
        off.check_awareness_enabled = false;
        const KadokaPerception perception(Position::from_sfen("4rk3/9/9/9/4G4/9/9/9/4K4 b - 1"));
        KadokaRandom rng(1);
        const auto unaware = KadokaCandidateGenerator{}.generate(perception, rng, off);
        const auto unaware_sideways = find_move(unaware, Square{5, 5}, Square{4, 5});
        assert(unaware_sideways.has_value() && !unaware_sideways->exposes_king);
    }

    // 打ち歩詰め: 1b への歩打ちは 1a の玉を詰ませる。Core の合法手には無く、かどかはこの打ちを選ばない
    {
        const char* mate_sfen = "8k/6G2/7G1/9/9/9/9/9/K8 b P 1";
        const Position mate = Position::from_sfen(mate_sfen);
        const Move pawn_mate{std::nullopt, Square{1, 2}, PieceType::Pawn, false};
        bool core_has_it = false;
        for (const Move& legal : generate_legal_moves(mate)) {
            if (same_move(legal, pawn_mate)) {
                core_has_it = true;
            }
        }
        assert(!core_has_it);

        const auto mate_candidates = generate_for(mate_sfen);
        const auto drop = find_move(mate_candidates, std::nullopt, Square{1, 2}, PieceType::Pawn);
        assert(drop.has_value() && drop->gives_check);

        KadokaEngine engine(quiet_config());
        const SearchResult result = engine.search(mate, SearchLimits{});
        assert(result.action == EngineAction::Move);
        assert(!same_move(result.best_move, pawn_mate));
    }

    // --- 駒損と玉の安全度の特徴（#216 の完了条件 22 の再調整用。既定は重み 0） ---
    {
        assert(material_value(PieceType::Pawn) == 1);
        assert(material_value(PieceType::Rook) == 7);
        assert(material_value(PieceType::ProPawn) == 5);
        assert(material_value(PieceType::King) == 0);

        // 黒の飛車（5e）が白の金（5a）を取れる。黒の金（4i）は黒玉（5i）の隣
        const auto guarded = generate_for("k3g4/9/9/9/4R4/9/9/9/4KG3 b - 1");
        const auto capture = find_move(guarded, Square{5, 5}, Square{5, 1});
        assert(capture.has_value());
        assert(capture->captured_value == 5);
        assert(capture->king_guards == 1);
        const auto quiet = find_move(guarded, Square{5, 5}, Square{5, 4});
        assert(quiet.has_value());
        assert(quiet->captured_value == 0);

        // 王手の知覚を切っても、駒損と玉の安全度の特徴は付く
        KadokaConfig no_check = quiet_config();
        no_check.check_awareness_enabled = false;
        const KadokaPerception perception(Position::from_sfen("k3g4/9/9/9/4R4/9/9/9/4KG3 b - 1"));
        KadokaRandom rng(1);
        const auto unchecked = KadokaCandidateGenerator{}.generate(perception, rng, no_check);
        const auto unchecked_capture = find_move(unchecked, Square{5, 5}, Square{5, 1});
        assert(unchecked_capture.has_value() && unchecked_capture->captured_value == 5);

        KadokaConfig negative{};
        negative.material_weight = -1;
        bool thrown = false;
        try {
            validate_kadoka_config(negative);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    return 0;
}
