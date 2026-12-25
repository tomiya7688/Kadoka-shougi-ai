#include "kadoka/obake_kadoka/kadoka_engine.hpp"

#include "kadoka/movegen.hpp"

#include <utility>

namespace kadoka::obake_kadoka {

namespace {

// 台詞の文字列（表示の層だけが使う。判断には使わない）
constexpr const char* kLineHere = "....ここ";
constexpr const char* kLineCapture = "取れる";
constexpr const char* kLineManyPlaces = "これ沢山動く";
constexpr const char* kLineMikan = "みかん……";
constexpr const char* kLineWindow = "窓の外が気になる……";
constexpr const char* kLineSound = "今の音は……";
constexpr const char* kLineWin = "かった うれしい";
constexpr const char* kLineLoss = "まけた";

// {
//   責務: [line_for_reason: 理由コード 1 つを台詞へ変える]
//   引数: [
//     reason: 理由コード
//   ]
//   戻り値: [ 台詞。対応しない理由は空 ]
//   副作用: なし
//   エラー: なし
// }
std::string line_for_reason(const std::string& reason) {
    if (reason == "selected_here") {
        return kLineHere;
    }
    if (reason == "can_capture") {
        return kLineCapture;
    }
    if (reason == "many_places") {
        return kLineManyPlaces;
    }
    return {};
}

// {
//   責務: [line_for_distraction: 気散らしの理由コードを台詞へ変える]
//   引数: [
//     code: 気散らしの理由コード
//   ]
//   戻り値: [ 台詞。対応しない理由は空 ]
//   副作用: なし
//   エラー: なし
// }
std::string line_for_distraction(const std::string& code) {
    if (code == "mikan") {
        return kLineMikan;
    }
    if (code == "window") {
        return kLineWindow;
    }
    if (code == "sound") {
        return kLineSound;
    }
    return {};
}

} // namespace

KadokaEngine::KadokaEngine(KadokaConfig config, std::uint64_t seed) : player_(config, seed) {}

std::string KadokaEngine::name() const {
    return "obake_kadoka";
}

shogi::SearchResult KadokaEngine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    const runtime::PlayerObservation observation = runtime::make_player_observation(position);

    // 上限に達した時だけ、Core の合法手一覧を渡す（生成は必要な時だけ行う）
    std::vector<std::string> legal_usi;
    const std::vector<std::string>* fallback = nullptr;
    if (player_.retry_state().exhausted()) {
        for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
            legal_usi.push_back(runtime::move_to_usi(move));
        }
        fallback = &legal_usi;
    }

    shogi::SearchResult result;
    result.info = "obake_kadoka";
    const std::optional<KadokaChoice> choice = player_.propose(observation, fallback);
    if (!choice.has_value()) {
        // 玉が無い局面は終局として扱い、投了を返す
        last_choice_ = KadokaChoice{};
        result.action = shogi::EngineAction::Resign;
        return result;
    }

    last_choice_ = *choice;
    if (choice->action.type == runtime::PlayerActionType::Resign || !choice->action.move.has_value()) {
        result.action = shogi::EngineAction::Resign;
        return result;
    }
    result.best_move = *choice->action.move;
    return result;
}

void KadokaEngine::observe_move_feedback(const shogi::Position&, const shogi::Move& move, bool accepted) {
    // 直前の提案と一致する手だけを報告し、同じ提案を二度報告しない
    if (last_choice_.usi.empty() || last_choice_.usi != runtime::move_to_usi(move)) {
        return;
    }
    const runtime::ActionResult result{
        accepted ? runtime::ActionResultStatus::Accepted : runtime::ActionResultStatus::Illegal, std::nullopt};
    player_.report(last_choice_, result);
    last_choice_ = KadokaChoice{};
}

const KadokaPlayer& KadokaEngine::player() const {
    return player_;
}

std::vector<std::string> presentation_lines(const KadokaChoice& choice, bool presentation_enabled) {
    std::vector<std::string> lines;
    if (!presentation_enabled) {
        return lines;
    }
    for (const std::string& reason : choice.reasons) {
        std::string line = line_for_reason(reason);
        if (!line.empty()) {
            lines.push_back(std::move(line));
        }
    }
    if (!choice.distraction.empty()) {
        std::string line = line_for_distraction(choice.distraction);
        if (!line.empty()) {
            lines.push_back(std::move(line));
        }
    }
    return lines;
}

std::string result_line(KadokaGameResult result, bool presentation_enabled) {
    if (!presentation_enabled) {
        return {};
    }
    switch (result) {
    case KadokaGameResult::Win:
        return kLineWin;
    case KadokaGameResult::Loss:
        return kLineLoss;
    case KadokaGameResult::Draw:
        break;
    }
    return {};
}

} // namespace kadoka::obake_kadoka
