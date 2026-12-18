#include "kadoka/yunomi_kobato/yunomi_kobato.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/usi.hpp"

#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace kadoka::yunomi_kobato {

/*
{
  "責務": { "make_initial_state": "平手の開始局面と空の経路で、未学習の状態を作る" },
  "処理": ["startpos を局面にする", "その SFEN を初期局面とする経路を作る", "モデル無しの状態にする"],
  "引数": {},
  "戻り値": { "state": "初期状態" },
  "副作用": { "なし": "" }
}
*/
YunomiState make_initial_state() {
    YunomiState state;
    state.position = shogi::Position::startpos();
    state.history = std::make_unique<shogi::ai_package::FullMovePathHistory>(state.position.to_sfen());
    return state;
}

/*
{
  "責務": { "apply_position": "position コマンドの局面と指し手列から、局面と経路を作り直す" },
  "処理": ["startpos か sfen の初期局面を作る", "moves の各手を合法性つきで適用し、経路に記録する", "途中で失敗したら状態を変えない"],
  "引数": {
    "state": "局面と経路の作成結果を書き込む対象",
    "tokens": "position コマンドの語の列（先頭は position）"
  },
  "戻り値": { "ok": "作れたら true。失敗時は false" },
  "副作用": { "state": "成功時だけ局面と経路を置き換える", "標準エラー": "不正な指定の理由を書く" },
  "エラー": { "不正な形式・不正な手": "false を返す（例外は投げない）" }
}
*/
bool apply_position(YunomiState& state, const std::vector<std::string>& tokens) {
    if (tokens.size() < 2) {
        std::cerr << "position コマンドの形式が不正です\n";
        return false;
    }

    // 初期局面の指定を読み、moves の前までを sfen として集める
    std::size_t index = 2;
    shogi::Position base = shogi::Position::startpos();
    if (tokens[1] == "startpos") {
        index = 2;
    } else if (tokens[1] == "sfen") {
        std::string sfen;
        while (index < tokens.size() && tokens[index] != "moves") {
            if (!sfen.empty()) {
                sfen += ' ';
            }
            sfen += tokens[index];
            ++index;
        }
        try {
            base = shogi::Position::from_sfen(sfen);
        } catch (const std::exception& error) {
            std::cerr << "sfen が不正です: " << error.what() << '\n';
            return false;
        }
    } else {
        std::cerr << "position は startpos か sfen を指定してください\n";
        return false;
    }

    // moves を順に適用し、経路を記録する。途中で失敗したら状態は変えない
    const std::string initial_sfen = base.to_sfen();
    auto history = std::make_unique<shogi::ai_package::FullMovePathHistory>(initial_sfen);
    shogi::Position current = base;
    if (index < tokens.size()) {
        if (tokens[index] != "moves") {
            std::cerr << "position の形式が不正です\n";
            return false;
        }
        for (std::size_t i = index + 1; i < tokens.size(); ++i) {
            const auto move = shogi::move_from_usi(current, tokens[i]);
            if (!move) {
                std::cerr << "合法でない手です: " << tokens[i] << '\n';
                return false;
            }
            current = current.after_move(*move);
            history->record(tokens[i], current.to_sfen());
        }
    }

    state.position = current;
    state.history = std::move(history);
    return true;
}

/*
{
  "責務": { "load_model": "経路つき sample の JSON Lines からモデルを作り、評価器を置き換える" },
  "処理": ["同じ sample を経路つき（history_aware）と局面のみ（position_only）の TrainerV1 へ読み込む", "両方を情報源にした評価器を作る", "成功時だけ state の評価器を置き換える"],
  "引数": {
    "state": "評価器を置き換える対象",
    "path": "sample の JSON Lines ファイル"
  },
  "戻り値": {},
  "副作用": { "state": "成功時だけ評価器を置き換える" },
  "エラー": {
    "std::runtime_error": "ファイルを開けない場合",
    "std::invalid_argument": "行の内容が不正な場合（state は変えない）"
  }
}
*/
void load_model(YunomiState& state, const std::string& path) {
    trainer_v1::TrainerV1 by_history(trainer_v1::KeyMode::history_aware);
    trainer_v1::TrainerV1 by_position(trainer_v1::KeyMode::position_only);
    // 読み込みに失敗すると例外になり、下の評価器の置き換えは行われない
    trainer_v1::add_json_lines(by_history, path);
    trainer_v1::add_json_lines(by_position, path);

    std::vector<std::unique_ptr<path_evaluator::PathFeatureSource>> sources;
    sources.push_back(std::make_unique<path_evaluator::TrainerModelSource>(std::move(by_history)));
    sources.push_back(std::make_unique<path_evaluator::TrainerModelSource>(std::move(by_position)));
    state.evaluator = std::make_unique<path_evaluator::PathAwareEvaluator>(std::move(sources));
}

/*
{
  "責務": { "legal_usi_moves": "現在の局面の合法手を USI 表記の列にする" },
  "処理": ["generate_legal_moves で合法手を作る", "各手を USI の文字列にする"],
  "引数": { "state": "局面（変更しない）" },
  "戻り値": { "moves": "合法手の USI 表記（生成順）" },
  "副作用": { "なし": "" }
}
*/
std::vector<std::string> legal_usi_moves(const YunomiState& state) {
    std::vector<std::string> moves;
    for (const shogi::Move& move : shogi::generate_legal_moves(state.position)) {
        moves.push_back(shogi::move_to_usi(move));
    }
    return moves;
}

/*
{
  "責務": { "choose_bestmove": "現在の局面の候補手から、学習済みモデルまたは αβ 探索で1手を選ぶ" },
  "処理": [
    "合法手を USI の列にする。無ければ resign",
    "評価器があり、経路の統計が使える（source が empty でない）なら、評価値の最も高い手を選ぶ",
    "それ以外は αβ 探索で最善手を選ぶ（未学習の時の退避）"
  ],
  "引数": {
    "state": "局面・経路・評価器（変更しない）",
    "node_limit": "αβ 探索のノード数の上限（1以上）",
    "time_limit_ms": "1 手の思考時間（ミリ秒）。無ければ時間制限なし"
  },
  "戻り値": { "move": "選んだ手と情報源" },
  "副作用": { "なし": "" },
  "エラー": { "探索の設定が不正": "std::invalid_argument（呼び出し側で報告する）" }
}
*/
BestMove choose_bestmove(const YunomiState& state, std::int64_t node_limit, std::optional<std::int64_t> time_limit_ms) {
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(state.position);
    if (legal.empty()) {
        return BestMove{"resign", "none"};
    }

    // 学習済みモデルが経路の統計を持つなら、その中で評価値の最も高い手を選ぶ
    if (state.evaluator && state.history) {
        std::vector<std::string> candidates;
        candidates.reserve(legal.size());
        for (const shogi::Move& move : legal) {
            candidates.push_back(shogi::move_to_usi(move));
        }
        const path_evaluator::EvaluationResult result = state.evaluator->evaluate(*state.history, candidates);
        if (result.source != "empty" && !result.ranked.empty()) {
            return BestMove{result.ranked.front().move_usi, result.source};
        }
    }

    // 退避: 既定の評価関数で αβ 探索する（未学習の時はこの経路だけを通る）
    const auto evaluator = alpha_beta::make_evaluator_from_spec(alpha_beta::kDefaultEvalSpec);
    const alpha_beta::AlphaBetaSearch search(*evaluator);
    alpha_beta::SearchOptions options;
    options.max_depth = state.max_depth;
    options.node_limit = node_limit;
    options.time_limit_ms = time_limit_ms;
    const alpha_beta::SearchResult found = search.search(state.position, options);
    if (!found.best_move) {
        return BestMove{"resign", "alpha_beta"};
    }
    return BestMove{shogi::move_to_usi(*found.best_move), "alpha_beta"};
}

} // namespace kadoka::yunomi_kobato
