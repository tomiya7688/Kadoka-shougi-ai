// トラップネズミの USI エンジン（Issue #307）。
// 基準評価（αβ探索の評価）に相手モデルの搾取を重ねて手を選ぶ。対局の棋譜から相手の観測を取り出し、
// 相手プロファイルを ProfilePath のファイルへ保存する。Exploit を false にすると搾取を使わない（A/B の OFF）。

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/trap_nezumi/board_adapter.hpp"
#include "kadoka/trap_nezumi/trap_nezumi.hpp"
#include "kadoka/usi.hpp"

#include <cctype>
#include <cstddef>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace trap = kadoka::trap;
namespace shogi = kadoka::shogi;
namespace ab = kadoka::alpha_beta;

// 既定の探索の深さ（仮値 #307）
constexpr int kDefaultDepth = 2;

// {
//   責務: [EngineState: USI の対局状態（局面・指し手列・設定・相手プロファイル）を保持する],
//   フィールド: [position: 現在の局面] [moves: 直近の position で与えられた指し手列]
//   [pending_sfen: 前回の go で自分の手番だった局面の SFEN（観測の抽出の起点）] [pending_index: その局面の指し手列の位置]
//   [profile: 相手プロファイル] [depth: 探索の深さ] [exploit: 搾取を使うか] [profile_path: 相手プロファイルの保存先（空なら保存しない）]
//   [opponent_id: 相手の識別子]
// }
struct EngineState {
    shogi::Position position = shogi::Position::startpos();
    std::vector<std::string> moves;
    std::optional<std::string> pending_sfen;
    std::size_t pending_index = 0;
    trap::OpponentProfile profile{"unknown"};
    int depth = kDefaultDepth;
    bool exploit = true;
    std::string profile_path;
    std::string opponent_id = "unknown";
};

// {
//   責務: [reason_name: 選択理由を標準エラーの表記にする],
//   引数: [reason: 選択理由],
//   戻り値: [表記の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
const char* reason_name(trap::SelectReason reason) {
    switch (reason) {
    case trap::SelectReason::baseline_best:
        return "baseline_best";
    case trap::SelectReason::exploit_selected:
        return "exploit_selected";
    case trap::SelectReason::unknown_opponent:
        return "unknown_opponent";
    case trap::SelectReason::low_confidence:
        return "low_confidence";
    case trap::SelectReason::cancelled:
        return "cancelled";
    case trap::SelectReason::all_forced_loss:
        return "all_forced_loss";
    }
    return "unknown";
}

// {
//   責務: [split_tokens: 空白で区切ったトークン列を返す],
//   引数: [line: 1行の文字列],
//   戻り値: [tokens: トークン列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split_tokens(const std::string& line) {
    std::istringstream input(line);
    return std::vector<std::string>(std::istream_iterator<std::string>(input), std::istream_iterator<std::string>());
}

// {
//   責務: [load_profile: 保存済みの相手プロファイルを読み込む（無い・壊れている時は新規のまま）],
//   引数: [state: 対局状態（profile を更新する）],
//   副作用: [ProfilePath のファイルを読む],
//   エラー: [読めない・解析できない時は何もしない]
// }
void load_profile(EngineState& state) {
    if (state.profile_path.empty()) {
        return;
    }
    std::ifstream input(state.profile_path);
    if (!input) {
        return;
    }
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    try {
        trap::OpponentProfile loaded = trap::OpponentProfile::parse(text);
        if (loaded.opponent_id() == state.opponent_id) {
            state.profile = loaded;
        }
    } catch (const std::exception& error) {
        std::cerr << "相手プロファイルを読めないため新規にします: " << error.what() << '\n';
    }
}

// {
//   責務: [save_profile: 相手プロファイルを ProfilePath へ保存する],
//   引数: [state: 対局状態],
//   副作用: [ProfilePath のファイルを書く（失敗は標準エラーへ出す）],
//   エラー: [書けない時は標準エラーへ出して続行する]
// }
void save_profile(const EngineState& state) {
    if (state.profile_path.empty()) {
        return;
    }
    std::ofstream output(state.profile_path, std::ios::trunc);
    if (!output) {
        std::cerr << "相手プロファイルを書けません: " << state.profile_path << '\n';
        return;
    }
    output << state.profile.serialize();
}

// {
//   責務: [apply_position: position コマンドを読み、局面と指し手列を更新する],
//   引数: [state: 対局状態], [tokens: コマンドのトークン列]
//   副作用: [state.position と state.moves を書き換える。不正な入力は無視する]
//   エラー: [不正な指し手は無視して直前の局面を保つ]
// }
void apply_position(EngineState& state, const std::vector<std::string>& tokens) {
    if (tokens.size() < 2) {
        return;
    }
    std::size_t index = 1;
    shogi::Position base = shogi::Position::startpos();
    if (tokens[index] == "startpos") {
        ++index;
    } else if (tokens[index] == "sfen" && index + 4 < tokens.size()) {
        std::string sfen;
        for (std::size_t offset = 1; offset <= 4; ++offset) {
            sfen += tokens[index + offset] + (offset < 4 ? " " : "");
        }
        base = shogi::Position::from_sfen(sfen);
        index += 5;
    } else {
        return;
    }

    shogi::Position current = base;
    std::vector<std::string> moves;
    if (index < tokens.size() && tokens[index] == "moves") {
        for (std::size_t move_index = index + 1; move_index < tokens.size(); ++move_index) {
            const std::optional<shogi::Move> move = shogi::move_from_usi(current, tokens[move_index]);
            if (!move.has_value()) {
                return;
            }
            current = current.after_move(*move);
            moves.push_back(tokens[move_index]);
        }
    }
    state.position = current;
    // 観測の起点が指し手列から外れたら、起点を捨てる
    if (state.pending_index > moves.size()) {
        state.pending_sfen.reset();
    }
    state.moves = moves;
}

// {
//   責務: [learn_from_history: 前回の手番の局面から今回の手番までの棋譜で、相手の観測を取り出してプロファイルを更新する],
//   引数: [state: 対局状態（profile・pending を更新する）], [evaluator: 基準評価の評価関数]
//   処理: [1: 起点が無ければ今の局面を起点にする] [2: 起点から今までの指し手で観測を抽出する] [3: 起点を今の局面に進める]
//   副作用: [プロファイルを更新し、保存先があれば保存する]
//   エラー: [棋譜が不正な時は観測を作らず起点だけ進める]
// }
void learn_from_history(EngineState& state, const ab::Evaluator& evaluator) {
    const trap::BoardAdapterConfig config{state.depth};
    const trap::TrapNezumi model(trap::ModelConfig{}, trap::PolicyConfig{}, "trap-nezumi-om-v1");
    if (state.pending_sfen.has_value()) {
        trap::KifuRecord record;
        record.start_sfen = *state.pending_sfen;
        record.moves.assign(state.moves.begin() + static_cast<std::ptrdiff_t>(state.pending_index), state.moves.end());
        record.trap_color = shogi::Position::from_sfen(*state.pending_sfen).side_to_move();
        if (!record.moves.empty()) {
            try {
                (void)trap::extract_observations(record, model, evaluator, config, state.profile);
                save_profile(state);
            } catch (const std::exception& error) {
                std::cerr << "観測の抽出に失敗しました: " << error.what() << '\n';
            }
        }
    }
    state.pending_sfen = state.position.to_sfen();
    state.pending_index = state.moves.size();
}

} // namespace

int main() {
    EngineState state;
    const ab::MaterialEvaluator evaluator;
    // 基準評価は駒の価値の差を使う（KingSafety などは Base Engine の接続で差し替える）
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.empty()) {
            continue;
        }
        const std::string& command = tokens[0];
        if (command == "usi") {
            std::cout << "id name TrapNezumi\n";
            std::cout << "id author Tomiya\n";
            std::cout << "option name Depth type spin default " << kDefaultDepth << " min 1 max 6\n";
            std::cout << "option name Exploit type check default true\n";
            std::cout << "option name OpponentId type string default unknown\n";
            std::cout << "option name ProfilePath type string default\n";
            std::cout << "usiok\n" << std::flush;
        } else if (command == "isready") {
            load_profile(state);
            std::cout << "readyok\n" << std::flush;
        } else if (command == "setoption") {
            // name と value の組を読む（不正な値は無視する）
            std::string name;
            std::string value;
            for (std::size_t index = 1; index + 1 < tokens.size(); ++index) {
                if (tokens[index] == "name") {
                    name = tokens[index + 1];
                } else if (tokens[index] == "value") {
                    value = tokens[index + 1];
                }
            }
            if (name == "Depth") {
                try {
                    state.depth = std::stoi(value);
                } catch (const std::exception&) {
                    state.depth = kDefaultDepth;
                }
            } else if (name == "Exploit") {
                // 運用側は True/False（Python の str）も受けるため、大文字小文字を区別しない
                std::string lowered = value;
                for (char& letter : lowered) {
                    letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
                }
                state.exploit = lowered != "false";
            } else if (name == "OpponentId") {
                state.opponent_id = value;
                state.profile = trap::OpponentProfile(value);
            } else if (name == "ProfilePath") {
                state.profile_path = value;
            }
        } else if (command == "usinewgame") {
            state.pending_sfen.reset();
            state.moves.clear();
            state.pending_index = 0;
        } else if (command == "position") {
            apply_position(state, tokens);
        } else if (command == "go") {
            std::string best = "resign";
            try {
                learn_from_history(state, evaluator);
                const trap::BoardAdapterConfig config{state.depth};
                const trap::DecisionInput input = trap::build_decision_input(
                    state.position, evaluator, config, trap::phase_context(state.position.ply()), std::nullopt);
                trap::PolicyConfig policy{};
                if (!state.exploit) {
                    // 搾取を止める（A/B の OFF）。信頼度が閾値に届かないので基準手を返す
                    policy.min_confidence = 1.0;
                }
                const trap::TrapNezumi decider(trap::ModelConfig{}, policy, "trap-nezumi-om-v1");
                const trap::Decision decision = decider.decide(input, state.profile);
                best = decision.move_id;
                // 判定の内訳を標準エラーへ出す（対局後の集計で搾取の使用と失敗を数える）
                std::cerr << "trap_decision reason=" << reason_name(decision.reason)
                          << " exploit=" << (decision.exploit_used ? 1 : 0) << " confidence=" << decision.confidence
                          << " samples=" << decision.sample_count << " gain_cp=" << decision.exploit_gain_cp << '\n';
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
