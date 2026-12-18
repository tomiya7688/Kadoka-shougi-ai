#include "go_time.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/alpha_beta/risk_backup_search.hpp"
#include "kadoka/judge.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

// 探索の既定の深さ。setoption name Depth で変更できる。
constexpr int kDefaultDepth = 3;

// go nodes の指定が無い時の探索ノード数の上限。
constexpr std::int64_t kDefaultNodeLimit = 1000000;

/*
{
  "責務": { "EngineState": "対局中の局面と、探索の深さの設定を保持する" },
  "フィールド": {
    "position": "現在の局面。既定は平手の開始局面",
    "max_depth": "探索の最大の深さ（1以上）。既定は 3。setoption name Depth で変わる",
    "evaluator": "葉の評価に使う評価関数。既定は material=1,king_safety=1。setoption name EvalTerms で変わる",
    "candidate_report": "真なら go の後に根の全候補手の評価値と読み筋を info multipv 行で出す。既定は偽。setoption name CandidateReport で変わる",
    "candidate_margin_cp": "空なら候補手を全幅の窓で探索する。値があれば最善手から margin（cp）以内の候補だけを正確に求め、探索量を抑える。setoption name CandidateMargin で変わる",
    "judge": "Core の GameJudge。position コマンドの履歴を保持し、go の前に終局（詰み・千日手・連続王手の負けなど）を判定する",
    "risk_lambda": "空でなければ RiskBackupSearch を使う。リスク係数（正は下振れを避け、負は上振れを取る）。setoption name RiskBackup で変わる",
    "score_report": "真なら通常の探索の後に info depth D nodes N score cp S を出す。setoption name ScoreReport で変わる",
    "multipv": "2 以上なら、candidate_report が偽でも根の上位 multipv 手を info multipv 行で出す。既定は 1（出さない）。setoption name MultiPV で変わる"
  },
  "副作用": { "max_depth": "setoption name Depth を受けた時だけ変わる", "evaluator": "setoption name EvalTerms が有効な時だけ変わる" }
}
*/
struct EngineState {
    kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    int max_depth = kDefaultDepth;
    std::shared_ptr<const kadoka::alpha_beta::Evaluator> evaluator{
        kadoka::alpha_beta::make_evaluator_from_spec(kadoka::alpha_beta::kDefaultEvalSpec)};
    bool candidate_report = false;
    int multipv = 1;
    std::optional<int> candidate_margin_cp{};
    // 局面の履歴と終局判定（Core の GameJudge）。position は judge.current() と常に一致する。
    kadoka::shogi::GameJudge judge{};
    // 空でなければ、αβ探索の代わりにリスク感応の backup 探索を使う（リスク係数。setoption name RiskBackup）。
    std::optional<double> risk_lambda{};
    // 真なら、通常の探索の後に info depth ... score cp 行を出す（setoption name ScoreReport）。
    bool score_report = false;
};

/*
{
  "責務": { "split_tokens": "1 行の USI コマンドを空白で区切った語の列にする" },
  "処理": ["文字列を空白で区切る", "空の語は含めない"],
  "引数": { "line": "標準入力から読んだ 1 行" },
  "戻り値": { "tokens": "区切った語の列。空行なら空の列" }
}
*/
std::vector<std::string> split_tokens(const std::string& line) {
    std::istringstream stream(line);
    return std::vector<std::string>(std::istream_iterator<std::string>(stream), std::istream_iterator<std::string>());
}

/*
{
  "責務": { "parse_positive_integer": "語を 1 以上の 10 進整数として読む" },
  "処理": ["語の全体が 10 進数の並びか確かめる", "int64 の範囲で値を読む", "1 未満の値は読めない扱いにする"],
  "引数": { "text": "読む語" },
  "戻り値": { "value": "読めた 1 以上の整数。読めない場合は nullopt" }
}
*/
std::optional<std::int64_t> parse_positive_integer(const std::string& text) {
    std::int64_t value = 0;
    const char* last = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), last, value);
    if (ec != std::errc{} || ptr != last || value < 1) {
        return std::nullopt;
    }
    return value;
}

/*
{
  "責務": { "apply_position": "position コマンドの局面と指し手列から、新しい局面を作る" },
  "処理": [
    "startpos か sfen の初期局面を作る",
    "moves の各手を move_from_usi で合法手に変換して適用する",
    "途中で不正な手があれば失敗を返し、呼び出し側の局面は変えない"
  ],
  "引数": {
    "state": "局面の作成結果を書き込む対象",
    "tokens": "position コマンドの語の列（先頭は position）"
  },
  "戻り値": { "ok": "局面を作れたら true。失敗時は false" },
  "副作用": { "state": "成功時だけ局面を置き換える" },
  "エラー": {
    "不正な形式": "startpos・sfen の指定が無い、または sfen が読めない",
    "不正な手": "moves の中に合法手でない手がある"
  }
}
*/
bool apply_position(EngineState& state, const std::vector<std::string>& tokens) {
    using kadoka::shogi::Position;

    if (tokens.size() < 2) {
        std::cerr << "position コマンドの形式が不正です\n";
        return false;
    }

    // 初期局面の指定を読み、moves の前までを sfen として集める。
    std::size_t index = 2;
    Position base = Position::startpos();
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
            base = Position::from_sfen(sfen);
        } catch (const std::exception& error) {
            std::cerr << "sfen が不正です: " << error.what() << '\n';
            return false;
        }
    } else {
        std::cerr << "position は startpos か sfen を指定してください\n";
        return false;
    }

    // moves の列を GameJudge で順に適用する（合法手の検査と履歴の保持）。途中で失敗したら局面は更新しない。
    kadoka::shogi::GameJudge judge(base);
    if (index < tokens.size()) {
        if (tokens[index] != "moves") {
            std::cerr << "position の形式が不正です\n";
            return false;
        }
        for (std::size_t i = index + 1; i < tokens.size(); ++i) {
            const auto move = kadoka::shogi::move_from_usi(judge.current(), tokens[i]);
            if (!move) {
                std::cerr << "合法でない手です: " << tokens[i] << '\n';
                return false;
            }
            try {
                judge.apply(*move);
            } catch (const std::invalid_argument& error) {
                std::cerr << "局面を進められません: " << tokens[i] << " (" << error.what() << ")\n";
                return false;
            }
        }
    }
    state.judge = judge;
    const Position& current = judge.current();
    state.position = current;
    return true;
}

/*
{
  "責務": { "apply_setoption": "setoption のうち name Depth value N、name EvalTerms value SPEC、name CandidateReport value true|false、name MultiPV value N、name CandidateMargin value N|off、name RiskBackup value X|off、name ScoreReport value true|false を読み、設定を変える" },
  "処理": [
    "name Depth value N / name EvalTerms value SPEC の形以外の setoption は無視する",
    "Depth: N が 1 以上の整数で int に収まれば深さを変える。不正なら変えず標準エラーに 1 行出す",
    "EvalTerms: SPEC を解析して評価関数を作る。不正なら変えず info string でエラーを返す"
  ],
  "引数": {
    "state": "設定を書き込む対象",
    "tokens": "setoption コマンドの語の列（先頭は setoption）"
  },
  "副作用": { "state": "成功時だけ max_depth または evaluator を置き換える", "標準出力": "EvalTerms が不正な時だけ info string を出す" },
  "エラー": { "不正な値": "Depth は標準エラー、EvalTerms は info string で報告し、直前の設定を保つ" }
}
*/
void apply_setoption(EngineState& state, const std::vector<std::string>& tokens) {
    if (tokens.size() >= 4 && tokens[1] == "name" && tokens[2] == "EvalTerms" && tokens[3] == "value") {
        // spec は空白を含まない 1 語。語が無い・複数ある場合も不正として扱う。
        try {
            if (tokens.size() != 5) {
                throw std::invalid_argument("EvalTerms の値は空白を含まない 1 語で指定してください");
            }
            state.evaluator = kadoka::alpha_beta::make_evaluator_from_spec(tokens[4]);
        } catch (const std::invalid_argument& error) {
            std::cout << "info string EvalTerms error: " << error.what() << '\n' << std::flush;
        }
        return;
    }
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "RiskBackup" && tokens[3] == "value") {
        // off で通常の αβ 探索へ戻す。数値は有限な小数（-10〜10）。
        if (tokens[4] == "off") {
            state.risk_lambda.reset();
            return;
        }
        double value = 0.0;
        const char* last = tokens[4].data() + tokens[4].size();
        const auto [ptr, ec] = std::from_chars(tokens[4].data(), last, value);
        if (ec != std::errc{} || ptr != last || !(value >= -10.0 && value <= 10.0)) {
            std::cerr << "RiskBackup の値が不正です: " << tokens[4] << '\n';
            return;
        }
        state.risk_lambda = value;
        return;
    }
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "ScoreReport" && tokens[3] == "value") {
        state.score_report = tokens[4] == "true";
        return;
    }
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "CandidateMargin" && tokens[3] == "value") {
        // off で全幅の窓に戻す。数値は 0 以上の整数。
        if (tokens[4] == "off") {
            state.candidate_margin_cp.reset();
            return;
        }
        std::int64_t value = 0;
        const char* last = tokens[4].data() + tokens[4].size();
        const auto [ptr, ec] = std::from_chars(tokens[4].data(), last, value);
        if (ec != std::errc{} || ptr != last || value < 0 || value > 1000000) {
            std::cerr << "CandidateMargin の値が不正です: " << tokens[4] << '\n';
            return;
        }
        state.candidate_margin_cp = static_cast<int>(value);
        return;
    }
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "MultiPV" && tokens[3] == "value") {
        const auto count = parse_positive_integer(tokens[4]);
        if (!count || *count > 1000) {
            std::cerr << "MultiPV の値が不正です: " << tokens[4] << '\n';
            return;
        }
        state.multipv = static_cast<int>(*count);
        return;
    }
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "CandidateReport" && tokens[3] == "value") {
        // true/false 以外は無視して直前の設定を保つ。
        if (tokens[4] == "true") {
            state.candidate_report = true;
        } else if (tokens[4] == "false") {
            state.candidate_report = false;
        } else {
            std::cerr << "CandidateReport の値が不正です: " << tokens[4] << '\n';
        }
        return;
    }
    if (tokens.size() < 5 || tokens[1] != "name" || tokens[2] != "Depth" || tokens[3] != "value") {
        return;
    }
    const auto depth = parse_positive_integer(tokens[4]);
    if (!depth || *depth > std::numeric_limits<int>::max()) {
        std::cerr << "Depth の値が不正です: " << tokens[4] << '\n';
        return;
    }
    state.max_depth = static_cast<int>(*depth);
}

/*
{
  "責務": { "read_node_limit": "go の語から nodes の値を読み、無ければ既定のノード数を返す" },
  "処理": [
    "nodes の直後の語を 1 以上の整数として読む",
    "nodes が無い、または値が読めない時は既定のノード数を使う"
  ],
  "引数": { "tokens": "go コマンドの語の列（先頭は go）" },
  "戻り値": { "node_limit": "探索ノード数の上限（1以上）" }
}
*/
std::int64_t read_node_limit(const std::vector<std::string>& tokens) {
    for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == "nodes") {
            const auto limit = parse_positive_integer(tokens[i + 1]);
            return limit ? *limit : kDefaultNodeLimit;
        }
    }
    return kDefaultNodeLimit;
}

/*
{
  "責務": { "choose_bestmove": "αβ探索で現在の局面の最善手を求め、USI の文字列にする" },
  "処理": [
    "state の評価関数（既定は駒の価値と玉安全点）で AlphaBetaSearch を作る",
    "candidate_report が真なら、根の全候補手を全幅の窓で探索し、評価値の降順に info multipv 行を標準出力へ出す",
    "設定の深さと与えたノード数・時間の上限で探索する",
    "最善手が無ければ resign を返す",
    "最善手を USI の文字列にする"
  ],
  "引数": {
    "state": "局面と探索の深さ（変更しない）",
    "node_limit": "探索ノード数の上限（1以上）",
    "time_limit_ms": "1 手の思考時間（ミリ秒）。空なら時間制限なし"
  },
  "戻り値": { "text": "bestmove に続ける USI 文字列。手が無ければ resign" },
  "副作用": { "なし": "局面と設定は変えない" },
  "エラー": { "探索の設定が不正": "AlphaBetaSearch::search が invalid_argument を投げる（呼び出し側で報告する）" }
}
*/
std::string choose_bestmove(const EngineState& state, std::int64_t node_limit,
                            std::optional<std::int64_t> time_limit_ms) {
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = state.max_depth;
    options.node_limit = node_limit;
    options.time_limit_ms = time_limit_ms;
    if (state.risk_lambda) {
        // リスク感応の backup 探索。候補は調整点の降順で、score cp は平均、std は標準偏差。
        const kadoka::alpha_beta::RiskBackupSearch risk(*state.evaluator, *state.risk_lambda);
        const kadoka::alpha_beta::RiskSearchResult found = risk.search(state.position, options);
        if (!found.best_move) {
            return "resign";
        }
        const std::size_t shown =
            state.candidate_report
                ? found.candidates.size()
                : std::min<std::size_t>(found.candidates.size(), static_cast<std::size_t>(state.multipv));
        if (shown > 0) {
            std::cout << "info depth " << found.depth_reached << " nodes " << found.nodes << '\n';
        }
        for (std::size_t rank = 0; rank < shown; ++rank) {
            const auto& candidate = found.candidates[rank];
            std::cout << "info multipv " << (rank + 1) << " depth " << found.depth_reached << " score cp "
                      << static_cast<long long>(std::llround(candidate.value.mean)) << " std "
                      << static_cast<long long>(std::llround(candidate.value.stddev)) << " pv";
            for (const auto& move : candidate.pv) {
                std::cout << ' ' << kadoka::shogi::move_to_usi(move);
            }
            std::cout << '\n';
        }
        return kadoka::shogi::move_to_usi(*found.best_move);
    }
    const kadoka::alpha_beta::AlphaBetaSearch search(*state.evaluator);
    options.collect_candidates = state.candidate_report || state.multipv > 1;
    options.candidate_margin_cp = state.candidate_margin_cp;

    const kadoka::alpha_beta::SearchResult result = search.search(state.position, options);
    if (!result.best_move) {
        return "resign";
    }
    if (state.score_report) {
        std::cout << "info depth " << result.depth_reached << " nodes " << result.nodes << " score cp " << result.score
                  << '\n';
    }
    // 候補手の報告が有効なら、評価値の高い順に info multipv 行を出す（bestmove の前）。
    // CandidateReport が偽で MultiPV が 2 以上の時は、上位 multipv 手だけを出す。
    const std::size_t report_count =
        state.candidate_report
            ? result.candidates.size()
            : std::min<std::size_t>(result.candidates.size(), static_cast<std::size_t>(state.multipv));
    if (report_count > 0) {
        std::cout << "info depth " << result.depth_reached << " nodes " << result.nodes << '\n';
    }
    for (std::size_t rank = 0; rank < report_count; ++rank) {
        const auto& candidate = result.candidates[rank];
        std::cout << "info multipv " << (rank + 1) << " depth " << result.depth_reached << " score cp "
                  << candidate.score << " pv";
        for (const auto& move : candidate.pv) {
            std::cout << ' ' << kadoka::shogi::move_to_usi(move);
        }
        std::cout << '\n';
    }
    return kadoka::shogi::move_to_usi(*result.best_move);
}

} // namespace

/*
{
  "責務": { "main": "標準入力の USI コマンドを 1 行ずつ処理し、応答を標準出力へ返す" },
  "処理": [
    "1 行ずつコマンドを読み、対応する応答を出して flush する",
    "go は αβ探索で手を選ぶ",
    "quit で 0 を返して終了する"
  ],
  "引数": { "なし": "コマンドライン引数は読まず、無視する" },
  "戻り値": { "exit_code": "正常終了は 0" },
  "副作用": { "標準出力": "USI の応答を出す", "標準エラー": "不正な position・setoption を報告する" }
}
*/
int main() {
    EngineState state;

    std::string line;
    while (std::getline(std::cin, line)) {
        // Windows 形式の改行を取り除く。
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.empty()) {
            continue;
        }

        const std::string& command = tokens[0];
        if (command == "usi") {
            std::cout << "id name Kadoka\n";
            std::cout << "id author Tomiya\n";
            std::cout << "usiok\n" << std::flush;
        } else if (command == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (command == "position") {
            // 不正な position は無視し、直前の局面を保つ。
            apply_position(state, tokens);
        } else if (command == "setoption") {
            // 不正な Depth は無視し、直前の設定を保つ。
            apply_setoption(state, tokens);
        } else if (command == "go") {
            // 内部の例外で終了せず、手を返せないときは resign を返す。
            std::string best = "resign";
            // 履歴から、手番側が負けた終局（詰み・合法手なし・連続王手の反則負けなど）と判定された局面では、指さず resign を返す。
            // 引き分け（千日手）や相手の負けは、判定の通知だけ出して通常どおり探索する。
            const kadoka::shogi::JudgeResult verdict = state.judge.judge();
            if (verdict.status != kadoka::shogi::JudgeStatus::Ongoing) {
                std::cout << "info string judge status " << static_cast<int>(verdict.status) << '\n';
                if (verdict.loser && *verdict.loser == state.position.side_to_move()) {
                    std::cout << "bestmove resign\n" << std::flush;
                    continue;
                }
            }
            try {
                best =
                    choose_bestmove(state, read_node_limit(tokens),
                                    kadoka::usi_engine::compute_time_limit_ms(tokens, state.position.side_to_move()));
            } catch (const std::exception& error) {
                std::cerr << "着手の生成に失敗しました: " << error.what() << '\n';
            }
            std::cout << "bestmove " << best << '\n' << std::flush;
        } else if (command == "quit") {
            return 0;
        }
        // usinewgame・stop と未知のコマンドは無視する。
    }
    return 0;
}
