// {
//   責務: [kadoka_hirumae_houkiboshi: 真昼のほうき星（#308）の分布 Value と方針で根の手を選ぶ USI エンジン],
//   依存: [kadoka_shogi_core] [kadoka_hirumae_houkiboshi_lib（分布の予測と方針の選択）]
// }

#include "kadoka/hirumae/distribution_value.hpp"
#include "kadoka/hirumae/risk_search.hpp"
#include "kadoka/hirumae/risk_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

// 既定のチェックポイント（CMake が絶対パスを渡す）。
#ifndef HIRUMAE_DEFAULT_CHECKPOINT
#define HIRUMAE_DEFAULT_CHECKPOINT ""
#endif

// MultiPV で出せる候補数の上限。
constexpr long kMaxMultiPv = 500;
// 評価する候補の既定の上限（go nodes が無い時）。
constexpr std::int64_t kDefaultNodeLimit = 1000000;
// 残り時間が無い時に使う値（ミリ秒）。
constexpr std::int64_t kDefaultRemainingMs = 600000;

// {
//   責務: [EngineState: エンジンの設定と現在の局面を保持する],
//   フィールド: [position: 現在の局面] [model: 分布 Value のモデル] [policy: 方針の指定（auto は規則的な選択）] [multipv: 候補の出力数]
//   [search: 探索の方式（root は根の 1 手先、ab2 は相手の応手を含む 2 手先の αβ。#308）]
// }
struct EngineState {
    kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    std::optional<kadoka::hirumae::DistValueModel> model{};
    std::optional<std::string> policy{};
    std::string search = kadoka::hirumae::kSearchRoot;
    // 出力する候補の数（MultiPV。開始局面の生成で使う。1 以上）
    int multipv = 1;
};

// {
//   責務: [split_tokens: 1 行を空白で区切ったトークンの列にする],
//   処理: [1: 空白で分ける],
//   引数: [line: 1 行の文字列],
//   戻り値: [tokens: トークンの列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split_tokens(const std::string& line) {
    std::istringstream input(line);
    return std::vector<std::string>(std::istream_iterator<std::string>(input), std::istream_iterator<std::string>());
}

// {
//   責務: [load_model_file: チェックポイントのファイルを読んでモデルにする],
//   処理: [1: ファイルを開く] [2: 全文を読む] [3: モデルに変換する],
//   引数: [path: チェックポイントのパス],
//   戻り値: [model: 読み込んだモデル],
//   副作用: [ファイルを読む],
//   エラー: [std::runtime_error: 開けない時] [std::invalid_argument: 形式が違う時]
// }
kadoka::hirumae::DistValueModel load_model_file(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("チェックポイントを開けません: " + path);
    }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return kadoka::hirumae::DistValueModel::from_checkpoint_text(text);
}

// {
//   責務: [apply_position: position コマンドで局面を作る（startpos または sfen と moves）],
//   処理: [1: startpos か sfen を読む] [2: moves の各手を順に指す] [3: 不正な手があれば失敗を返す],
//   引数: [state: 設定と局面（局面が変わる）] [tokens: position コマンドのトークン]
//   戻り値: [ok: 局面を作れたか（失敗時は局面を変えない）],
//   副作用: [成功時だけ state.position を変える],
//   エラー: [不正な形式や手は false を返す]
// }
bool apply_position(EngineState& state, const std::vector<std::string>& tokens) {
    if (tokens.size() < 2) {
        return false;
    }
    std::size_t index = 1;
    kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    if (tokens[index] == "startpos") {
        ++index;
    } else if (tokens[index] == "sfen") {
        if (tokens.size() < index + 5) {
            return false;
        }
        std::string sfen;
        for (std::size_t k = index + 1; k < index + 5; ++k) {
            sfen += tokens[k] + (k + 1 < index + 5 ? " " : "");
        }
        try {
            position = kadoka::shogi::Position::from_sfen(sfen);
        } catch (const std::exception&) {
            return false;
        }
        index += 5;
    } else {
        return false;
    }
    if (index < tokens.size() && tokens[index] == "moves") {
        for (std::size_t k = index + 1; k < tokens.size(); ++k) {
            const auto move = kadoka::shogi::move_from_usi(position, tokens[k]);
            if (!move) {
                return false;
            }
            position = position.after_move(*move);
        }
    }
    state.position = position;
    return true;
}

// {
//   責務: [apply_setoption: setoption の Checkpoint・Policy・Search・MultiPV を読んで設定を変える],
//   処理: [1: Checkpoint はファイルを読み、失敗なら前のモデルを保つ] [2: Policy は auto・ev・safe・upside のいずれかだけ受ける] [3: 他は無視する],
//   引数: [state: 設定（変わる）] [tokens: setoption のトークン],
//   戻り値: [なし],
//   副作用: [標準エラーに不正な値を 1 行出す],
//   エラー: [不正な値は設定を変えず、標準エラーに報告する]
// }
void apply_setoption(EngineState& state, const std::vector<std::string>& tokens) {
    if (tokens.size() < 5 || tokens[1] != "name" || tokens[3] != "value") {
        return;
    }
    if (tokens[2] == "Checkpoint") {
        try {
            state.model = load_model_file(tokens[4]);
        } catch (const std::exception& error) {
            std::cerr << "チェックポイントの読込に失敗しました: " << error.what() << '\n';
        }
    } else if (tokens[2] == "MultiPV") {
        try {
            const long value = std::stol(tokens[4]);
            if (value >= 1 && value <= kMaxMultiPv) {
                state.multipv = static_cast<int>(value);
            } else {
                std::cerr << "MultiPV の値が範囲外です: " << tokens[4] << '\n';
            }
        } catch (const std::exception&) {
            std::cerr << "MultiPV の値が不正です: " << tokens[4] << '\n';
        }
    } else if (tokens[2] == "Search") {
        const std::string& value = tokens[4];
        if (value == kadoka::hirumae::kSearchRoot || value == kadoka::hirumae::kSearchAb2 || value == kadoka::hirumae::kSearchAb3) {
            state.search = value;
        } else {
            std::cerr << "Search の値が不正です: " << value << '\n';
        }
    } else if (tokens[2] == "Policy") {
        const std::string& value = tokens[4];
        if (value == "auto") {
            state.policy = std::nullopt;
        } else if (value == "ev" || value == "safe" || value == "upside") {
            state.policy = value;
        } else {
            std::cerr << "Policy の値が不正です: " << value << '\n';
        }
    }
}

// {
//   責務: [read_int_after: トークン列の指定の名前の次の整数を読む],
//   処理: [1: 名前を探す] [2: 次のトークンを整数として読む],
//   引数: [tokens: go コマンドのトークン] [name: 探す名前（nodes・btime など）] [fallback: 無い時の値],
//   戻り値: [value: 読んだ整数か fallback],
//   副作用: [なし],
//   エラー: [読めない時は fallback を返す]
// }
std::int64_t read_int_after(const std::vector<std::string>& tokens, const std::string& name, std::int64_t fallback) {
    for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == name) {
            try {
                const std::int64_t value = std::stoll(tokens[i + 1]);
                return value >= 0 ? value : fallback;
            } catch (const std::exception&) {
                return fallback;
            }
        }
    }
    return fallback;
}

// {
//   責務: [json_number: 有限の数を JSON の数値の文字列にする（非有限は 0 にする）],
//   引数: [value: 数],
//   戻り値: [text: JSON の数値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_number(double value) {
    if (!std::isfinite(value)) {
        value = 0.0;
    }
    std::ostringstream out;
    out.precision(10);
    out << value;
    return out.str();
}

// {
//   責務: [candidate_report: 候補ごとの指標と確率、選んだ手と方針を 1 行の JSON にする（候補の評価値の出力）],
//   処理: [1: 候補ごとに手・証明結果・危険度指標・支持点の確率を並べる] [2: 選んだ手と方針を付ける],
//   引数: [candidates: 候補の列] [selected: 選択の結果] [chosen: 選んだ手の USI 文字列] [context: 局面の文脈（advantage を含める）] [search: 探索の方式の名前] [model_version: 予測モデルの版],
//   戻り値: [json: 1 行の JSON 文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string candidate_report(const std::vector<kadoka::hirumae::Candidate>& candidates,
                             const kadoka::hirumae::SelectionResult& selected, const std::string& chosen,
                             const kadoka::hirumae::GameContext& context, const std::string& search,
                             const std::string& model_version) {
    std::ostringstream out;
    out << "{\"format\":\"risk-expert-report-v1\",\"model_version\":\"" << model_version << "\",\"search\":\""
        << search << "\",\"policy\":\"" << selected.policy << "\",\"chosen\":\"" << chosen
        << "\",\"advantage\":" << json_number(context.advantage) << ",\"candidates\":[";
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto& c = candidates[i];
        const auto m = kadoka::hirumae::compute_metrics(c.probs);
        const char* proven = c.proven == kadoka::hirumae::ProvenResult::Win    ? "win"
                             : c.proven == kadoka::hirumae::ProvenResult::Loss ? "loss"
                                                                               : "none";
        out << (i == 0 ? "" : ",") << "{\"move\":\"" << kadoka::shogi::move_to_usi(c.move) << "\",\"proven\":\""
            << proven << "\",\"expected_value\":" << json_number(m.expected_value)
            << ",\"win_probability\":" << json_number(m.win_probability)
            << ",\"comeback_probability\":" << json_number(m.comeback_probability)
            << ",\"downside_probability\":" << json_number(m.downside_probability)
            << ",\"tail_risk\":" << json_number(m.tail_risk) << ",\"variance\":" << json_number(m.variance)
            << ",\"cvar\":" << json_number(m.cvar) << ",\"probs\":[";
        for (std::size_t k = 0; k < c.probs.size(); ++k) {
            out << (k == 0 ? "" : ",") << json_number(c.probs[k]);
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

// {
//   責務: [rank_candidate_order: 候補を方針の点数の高い順に並べた添字の列を作る（証明済みの勝ちを先頭、負けを末尾。#308 の MultiPV 用）],
//   処理: [1: 証明済みの勝ち・負け・それ以外に分ける] [2: それ以外は方針の点数の高い順に並べる（同点は並びが先）] [3: 勝ち、それ以外、負けの順に連結する],
//   引数: [candidates: 候補の列] [policy_name: 解決済みの方針の名前（ev・safe・upside）],
//   戻り値: [order: 候補の添字の列],
//   副作用: [なし],
//   エラー: [方針の名前が不正な時は std::invalid_argument を送出する（get_policy が送出する）]
// }
std::vector<std::size_t> rank_candidate_order(const std::vector<kadoka::hirumae::Candidate>& candidates,
                                              const std::string& policy_name) {
    const auto policy = kadoka::hirumae::get_policy(policy_name);
    std::vector<std::size_t> wins;
    std::vector<std::size_t> middle;
    std::vector<std::size_t> losses;
    std::vector<double> score(candidates.size(), 0.0);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto& c = candidates[i];
        if (c.proven == kadoka::hirumae::ProvenResult::Win) {
            wins.push_back(i);
        } else if (c.proven == kadoka::hirumae::ProvenResult::Loss) {
            losses.push_back(i);
        } else {
            score[i] = kadoka::hirumae::score_metrics(kadoka::hirumae::compute_metrics(c.probs), policy);
            middle.push_back(i);
        }
    }
    std::stable_sort(middle.begin(), middle.end(),
                     [&score](std::size_t a, std::size_t b) { return score[a] > score[b]; });
    std::vector<std::size_t> order;
    order.insert(order.end(), wins.begin(), wins.end());
    order.insert(order.end(), middle.begin(), middle.end());
    order.insert(order.end(), losses.begin(), losses.end());
    return order;
}

// {
//   責務: [multipv_lines: 候補を順位の順に MultiPV の info 行にする（開始局面の生成の候補。#308）],
//   処理: [1: 順位の上位 count 手を取る] [2: 各手を info multipv の行にし、score cp に期待値の 1000 倍（勝ちは 1000、負けは -1000）を入れる],
//   引数: [candidates: 候補の列] [order: 順位の添字の列] [count: 出す数],
//   戻り値: [text: info 行の文字列（改行で終わる）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string multipv_lines(const std::vector<kadoka::hirumae::Candidate>& candidates,
                          const std::vector<std::size_t>& order, std::size_t count) {
    std::ostringstream out;
    for (std::size_t r = 0; r < std::min(count, order.size()); ++r) {
        const auto& c = candidates[order[r]];
        long cp = 0;
        if (c.proven == kadoka::hirumae::ProvenResult::Win) {
            cp = 1000;
        } else if (c.proven == kadoka::hirumae::ProvenResult::Loss) {
            cp = -1000;
        } else {
            cp = std::lround(kadoka::hirumae::compute_metrics(c.probs).expected_value * 1000.0);
        }
        out << "info multipv " << (r + 1) << " score cp " << cp << " pv " << kadoka::shogi::move_to_usi(c.move) << '\n';
    }
    return out.str();
}

// {
//   責務: [choose_bestmove: 根の合法手ごとに 1 手先の分布を求め、方針で一手を選んで USI の文字列にする],
//   処理: [1: 合法手を生成する] [2: Search が root なら各手の後の局面の分布を根の視点へ反転する。ab2 なら深さ 2 の αβ（risk_search）で候補を作る]
//   [3: 合法手が無い後の局面を証明済みの勝ちにする] [4: 方針（auto なら規則的な選択）で一手を選ぶ],
//   引数: [state: 局面と設定] [node_limit: 評価する手の上限] [remaining_ms: 手番側の残り時間] [report: 候補ごとの JSON を書く先（選べない時は空のまま）] [pv_text: MultiPV の info 行を書く先（MultiPV が 1 の時は空のまま）],
//   戻り値: [text: bestmove に続ける文字列。手が無ければ resign],
//   副作用: [なし],
//   エラー: [モデルが無い時は resign を返す（既定の方針は作らない）]
// }
std::string choose_bestmove(const EngineState& state, std::int64_t node_limit, std::int64_t remaining_ms,
                            std::string& report, std::string& pv_text) {
    if (!state.model) {
        std::cerr << "モデルが読み込まれていないため、着手を選べません\n";
        return "resign";
    }
    const auto legal = kadoka::shogi::generate_legal_moves(state.position);
    if (legal.empty()) {
        return "resign";
    }
    const auto root_metrics = kadoka::hirumae::compute_metrics(state.model->predict_probs(state.position));
    kadoka::hirumae::GameContext context;
    context.advantage = root_metrics.expected_value;
    context.remaining_ms = remaining_ms;
    context.ev_only = false;

    std::vector<kadoka::hirumae::Candidate> candidates;
    const auto count_limit = static_cast<std::size_t>(std::max<std::int64_t>(node_limit, 0));
    kadoka::hirumae::SearchStats stats{};
    if (state.search == kadoka::hirumae::kSearchAb2 || state.search == kadoka::hirumae::kSearchAb3) {
        // 深さ 2・3 の αβ。葉の点数に使う方針は、auto なら根の文脈で決めた方針と同じにする（危険度を伝播させる）。
        const std::string backup_policy = state.policy ? *state.policy : kadoka::hirumae::select_policy_name(context);
        if (state.search == kadoka::hirumae::kSearchAb3) {
            candidates = kadoka::hirumae::search_depth3(state.position, *state.model, backup_policy, count_limit, &stats);
        } else {
            candidates = kadoka::hirumae::search_depth2(state.position, *state.model, backup_policy, count_limit, &stats);
        }
    } else {
        const std::size_t count = std::min(count_limit, legal.size());
        for (std::size_t i = 0; i < count; ++i) {
            kadoka::hirumae::Candidate candidate;
            candidate.move = legal[i];
            const auto child = state.position.after_move(legal[i]);
            if (kadoka::shogi::generate_legal_moves(child).empty()) {
                // 相手に合法手が無ければ、この手で勝ち（玉を詰ませた手）。
                candidate.proven = kadoka::hirumae::ProvenResult::Win;
                candidate.probs = {0, 0, 0, 0, 0, 0, 0, 0, 1};
            } else {
                // 子局面の分布は相手の手番の視点なので、根の視点へ反転する（支持点の並びを逆にする）。
                const auto child_probs = state.model->predict_probs(child);
                for (std::size_t k = 0; k < kadoka::hirumae::kSupportSize; ++k) {
                    candidate.probs[k] = child_probs[kadoka::hirumae::kSupportSize - 1 - k];
                }
            }
            candidates.push_back(candidate);
        }
    }
    const auto selected = kadoka::hirumae::select_root_move(candidates, context, state.policy);
    const std::string chosen = kadoka::shogi::move_to_usi(candidates[selected.index].move);
    report = candidate_report(candidates, selected, chosen, context, state.search, state.model->model_version());
    if (state.multipv > 1) {
        const std::string resolved = state.policy ? *state.policy : kadoka::hirumae::select_policy_name(context);
        const auto order = rank_candidate_order(candidates, resolved);
        pv_text = multipv_lines(candidates, order, static_cast<std::size_t>(state.multipv));
    }
    return chosen;
}

} // namespace

int main() {
    EngineState state;
    if (std::string(HIRUMAE_DEFAULT_CHECKPOINT).empty()) {
        std::cerr << "既定のチェックポイントが設定されていません\n";
    } else {
        try {
            state.model = load_model_file(HIRUMAE_DEFAULT_CHECKPOINT);
        } catch (const std::exception& error) {
            std::cerr << "既定のチェックポイントの読込に失敗しました: " << error.what() << '\n';
        }
    }

    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto tokens = split_tokens(line);
        if (tokens.empty()) {
            continue;
        }
        const std::string& command = tokens[0];
        if (command == "usi") {
            std::cout << "id name Kadoka Hirumae Houkiboshi\n";
            std::cout << "id author Tomiya\n";
            std::cout << "option name Checkpoint type string default " << HIRUMAE_DEFAULT_CHECKPOINT << '\n';
            std::cout << "option name Policy type string default auto\n";
            std::cout << "option name Search type string default " << kadoka::hirumae::kSearchRoot << "\n";
            std::cout << "option name MultiPV type spin default 1 min 1 max " << kMaxMultiPv << "\n";
            std::cout << "usiok\n" << std::flush;
        } else if (command == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (command == "position") {
            apply_position(state, tokens);
        } else if (command == "setoption") {
            apply_setoption(state, tokens);
        } else if (command == "go") {
            std::string best = "resign";
            try {
                const bool black = state.position.side_to_move() == kadoka::shogi::Color::Black;
                const std::int64_t remaining = read_int_after(tokens, black ? "btime" : "wtime", kDefaultRemainingMs);
                std::string report;
                std::string pv_text;
                best = choose_bestmove(state, read_int_after(tokens, "nodes", kDefaultNodeLimit), remaining, report, pv_text);
                std::cout << pv_text << std::flush;
                if (!report.empty()) {
                    // 候補ごとの評価値を 1 行で出す（info string の形式）。
                    std::cout << "info string hirumae_report " << report << '\n';
                }
            } catch (const std::exception& error) {
                std::cerr << "着手の生成に失敗しました: " << error.what() << '\n';
            }
            std::cout << "bestmove " << best << '\n' << std::flush;
        } else if (command == "quit") {
            return 0;
        }
    }
    return 0;
}
