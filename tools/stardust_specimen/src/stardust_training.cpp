#include "kadoka/stardust/stardust_training.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/stardust/stardust_engine.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::stardust {

namespace {

/*
{
  "責務": "draw_below: 0以上 bound 未満の整数を引く（標準の分布は実装ごとに結果が違うため使わない）",
  "引数": { "random": "乱数生成器", "bound": "上限（1以上）" },
  "戻り値": { "value": "引いた値" },
  "処理": ["1: 生成値の剰余を返す"],
  "副作用": "random の状態が進む",
  "エラー": "なし"
}
*/
int draw_below(std::mt19937_64& random, std::size_t bound) {
    return static_cast<int>(random() % bound);
}

/*
{
  "責務": "play_game: 1局を指して、対象側の結果と計測値を report に加える",
  "処理": [
    "1: 開局は乱数で合法手を選ぶ",
    "2: 以降は手番の探索器に指させ、合法手か確かめる",
    "3: 詰み・合法手なし・千日手で終局し、上限手数は引き分けにする"
  ],
  "引数": {
    "subject": "対象の探索器",
    "opponent": "相手の探索器",
    "subject_color": "対象の手番の色",
    "opening_seed": "開局の乱数の種",
    "config": "対局の条件",
    "report": "加算先"
  },
  "戻り値": "なし",
  "副作用": "report を更新し、探索器の search を呼ぶ",
  "エラー": { "std::logic_error": "探索器が非合法手を返した時" }
}
*/
void play_game(shogi::Engine& subject, shogi::Engine& opponent, shogi::Color subject_color, std::uint64_t opening_seed,
               const MatchConfig& config, MatchReport& report) {
    std::mt19937_64 random(opening_seed);
    std::vector<shogi::Position> history{shogi::Position::startpos()};
    shogi::SearchLimits limits;
    limits.node_limit = config.node_limit;
    std::optional<shogi::Color> winner;
    for (int ply = 0;; ++ply) {
        const shogi::Position position = history.back();
        const auto terminal = shogi::adjudicate_terminal_position(position);
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
            winner = terminal.winner;
            break;
        }
        const auto repetition = shogi::adjudicate_repetition(history);
        if (repetition.status != shogi::RepetitionStatus::None) {
            if (repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck) {
                winner = shogi::Color::White;
            } else if (repetition.status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck) {
                winner = shogi::Color::Black;
            }
            break;
        }
        if (ply >= config.max_plies) {
            break;
        }
        const auto legal = shogi::generate_legal_moves(position);
        shogi::Move move;
        if (ply < config.opening_plies) {
            move = legal[static_cast<std::size_t>(draw_below(random, legal.size()))];
        } else {
            const bool is_subject = position.side_to_move() == subject_color;
            const auto begin = std::chrono::steady_clock::now();
            const shogi::SearchResult result = (is_subject ? subject : opponent).search(position, limits);
            const std::chrono::duration<double, std::milli> spent = std::chrono::steady_clock::now() - begin;
            move = result.best_move;
            const bool found = std::any_of(legal.begin(), legal.end(), [&move](const shogi::Move& candidate) {
                return candidate.from == move.from && candidate.to == move.to &&
                       candidate.drop_piece == move.drop_piece && candidate.promote == move.promote;
            });
            if (!found) {
                throw std::logic_error("engine returned an illegal move");
            }
            if (is_subject) {
                ++report.moves;
                ++report.difficulty_moves[static_cast<std::size_t>(difficulty_bin(static_cast<int>(legal.size())))];
                report.captures += position.at(move.to).empty() ? 0U : 1U;
                report.nodes += result.nodes;
                report.elapsed_ms += spent.count();
            }
        }
        history.push_back(position.after_move(move));
    }
    if (!winner) {
        ++report.record.draws;
    } else if (*winner == subject_color) {
        ++report.record.wins;
    } else {
        ++report.record.losses;
    }
}

} // namespace

/*
{
  "責務": "play_match: 対象と相手を先後を入れ替えた組で対局させる",
  "処理": ["1: 条件を確かめる", "2: 組ごとに同じ開局の種で、対象を先手と後手にして指す"],
  "引数": { "subject": "対象", "opponent": "相手", "config": "対局の条件" },
  "戻り値": { "report": "対象側の結果と計測値" },
  "副作用": "両探索器の search を呼ぶ",
  "エラー": { "std::invalid_argument": "条件が不正な時", "std::logic_error": "非合法手の時" }
}
*/
MatchReport play_match(shogi::Engine& subject, shogi::Engine& opponent, const MatchConfig& config) {
    if (config.pairs < 1 || config.max_plies < 1 || config.opening_plies < 0 || config.node_limit == 0) {
        throw std::invalid_argument("invalid match config");
    }
    MatchReport report;
    for (int pair = 0; pair < config.pairs; ++pair) {
        std::seed_seq sequence{static_cast<std::uint32_t>(config.seed), static_cast<std::uint32_t>(config.seed >> 32U),
                               static_cast<std::uint32_t>(pair)};
        std::mt19937_64 mixer(sequence);
        const std::uint64_t opening_seed = mixer();
        play_game(subject, opponent, shogi::Color::Black, opening_seed, config, report);
        play_game(subject, opponent, shogi::Color::White, opening_seed, config, report);
    }
    return report;
}

/*
{
  "責務": "train_archive: MAP-Elites の反復で標本箱を育てる",
  "処理": [
    "1: 候補の方策を乱数か標本の変異で作る",
    "2: 候補だけを入れた標本箱の探索器を、既定の方策と対局させる",
    "3: 指した局面の難度ごとに区画を決めて offer する"
  ],
  "引数": { "recipe": "データ recipe", "initial": "初期の標本箱" },
  "戻り値": { "archive": "育てた標本箱" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "iterations が負、または対局の条件が不正な時" }
}
*/
SpecimenArchive train_archive(const TrainingRecipe& recipe, SpecimenArchive initial) {
    if (recipe.iterations < 0) {
        throw std::invalid_argument("iterations must not be negative");
    }
    SpecimenArchive archive = std::move(initial);
    std::mt19937_64 random(recipe.match.seed);
    StardustSpecimenEngine baseline{SpecimenArchive{}};
    for (int iteration = 0; iteration < recipe.iterations; ++iteration) {
        std::vector<StrategyParams> elites;
        for (std::size_t index = 0; index < kCellCount; ++index) {
            const auto& slot = archive.cell(descriptor_of(index));
            if (slot) {
                elites.push_back(slot->params);
            }
        }
        StrategyParams params;
        if (elites.empty() || draw_below(random, 4) == 0) {
            params.material_percent = 50 + draw_below(random, 101);
            params.mobility_weight = draw_below(random, 31);
        } else {
            params = elites[static_cast<std::size_t>(draw_below(random, elites.size()))];
            // 変異の幅は暫定値（#556）
            params.material_percent = std::clamp(params.material_percent + draw_below(random, 21) - 10, 50, 150);
            params.mobility_weight = std::clamp(params.mobility_weight + draw_below(random, 9) - 4, 0, 30);
        }

        Specimen candidate;
        candidate.id = "s" + std::to_string(recipe.match.seed) + "-m" + std::to_string(params.material_percent) + "-w" +
                       std::to_string(params.mobility_weight);
        candidate.params = params;
        SpecimenArchive single;
        // 区画が1つだけでも select は全区画へ戻るため、どの局面でも候補が使われる
        single.offer(candidate, describe(params, 0));
        StardustSpecimenEngine engine{std::move(single)};
        // 候補どうしの比較条件をそろえるため、開局の組は全反復で同じにする
        const MatchReport report = play_match(engine, baseline, recipe.match);
        candidate.total = report.record;
        candidate.by_opponent["default_strategy"] = report.record;
        const int exchange = exchange_bin(report.captures, report.moves);
        for (int difficulty = 0; difficulty < kDifficultyBins; ++difficulty) {
            if (report.difficulty_moves[static_cast<std::size_t>(difficulty)] > 0) {
                archive.offer(candidate, describe(params, difficulty, exchange));
            }
        }
    }
    return archive;
}

/*
{
  "責務": "compare_ablation: 標本箱ありと ablation を同条件で対局させる",
  "処理": ["1: 標本箱ありで対局する", "2: 空の標本箱で対局する"],
  "引数": { "archive": "調べる標本箱", "opponent": "相手", "config": "対局の条件" },
  "戻り値": { "comparison": "両方の結果" },
  "副作用": "opponent の search を呼ぶ",
  "エラー": "play_match と同じ"
}
*/
Comparison compare_ablation(const SpecimenArchive& archive, shogi::Engine& opponent, const MatchConfig& config) {
    StardustSpecimenEngine subject{archive};
    StardustSpecimenEngine ablated{SpecimenArchive{}};
    Comparison comparison;
    comparison.with_archive = play_match(subject, opponent, config);
    comparison.ablation = play_match(ablated, opponent, config);
    return comparison;
}

} // namespace kadoka::stardust
