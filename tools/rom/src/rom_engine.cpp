#include "kadoka/rom/rom_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/rom/rom_selector.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::rom {
namespace {

/*
{
  "責務": { "validate_config": "RomEngine の設定を構築時に検査する" },
  "処理": [
    "基準 Engine が null でないか確かめる",
    "epsilon_cp が負でないか確かめる",
    "mate_cp が正か確かめる",
    "重みを rom_score と同じ規則で検査する"
  ],
  "引数": { "base": "基準 Engine", "config": "検査する設定" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "不正な値" }
}
*/
void validate_config(const shogi::Engine* base, const RomConfig& config) {
    if (base == nullptr)
        throw std::invalid_argument("rom: base engine must not be null");
    if (config.epsilon_cp < 0)
        throw std::invalid_argument("rom: epsilon_cp must be non-negative");
    if (config.mate_cp <= 0)
        throw std::invalid_argument("rom: mate_cp must be positive");
    // 重みの検査は rom_score と同じ規則を、特徴量なしで行う
    const RomFeatures empty{};
    static_cast<void>(rom_score(empty, config.weights));
}

} // namespace

/*
{
  "責務": { "RomEngine": "基準 Engine と設定を受け取って ROM 指し手選択器を作る" },
  "処理": ["設定を検査する", "基準 Engine と設定を保持する"],
  "引数": {
    "base": "基準 Engine（null は拒否する）",
    "config": "設定"
  },
  "戻り値": {},
  "副作用": { "base": "基準 Engine の所有権を受け取る" },
  "エラー": { "invalid_argument": "base が null、または設定が不正" }
}
*/
RomEngine::RomEngine(std::unique_ptr<shogi::Engine> base, RomConfig config)
    : base_(std::move(base)), config_(std::move(config)) {
    validate_config(base_.get(), config_);
}

/*
{
  "責務": { "name": "選択器の名前を返す" },
  "引数": {},
  "戻り値": { "name": "rom_escape_v0 と基準 Engine の名前を並べた文字列" },
  "副作用": {},
  "エラー": {}
}
*/
std::string RomEngine::name() const {
    return "rom_escape_v0(" + base_->name() + ")";
}

/*
{
  "責務": { "search": "合法手の中から ROM の選択規則で指し手を選ぶ" },
  "処理": [
    "合法手が無ければ基準 Engine へ委譲する",
    "局面から共有文脈を1回作る",
    "各合法手について指した後の局面の基準評価を求める（終局なら詰みの評価値）",
    "各合法手の ROM 特徴量とスコアを求める",
    "select_rom_index で選び、選んだ手と基準評価を返す"
  ],
  "引数": {
    "position": "探索する局面",
    "limits": "基準 Engine へ渡す制限"
  },
  "戻り値": { "result": "選んだ指し手・基準評価・ノード数・深さ・info" },
  "副作用": { "基準 Engine": "search を呼ぶ" },
  "エラー": {
    "基準 Engine の例外": "そのまま送出する",
    "invalid_argument": "ROM の入力が不正"
  }
}
*/
shogi::SearchResult RomEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    // 同一手番の共有文脈（合法手・指す前の接触）を1回だけ作り、候補ごとに使い回す
    const TurnContext context = build_turn_context(position);
    const std::vector<shogi::Move>& moves = context.moves;
    if (moves.empty())
        return base_->search(position, limits);

    const shogi::Color mover = context.mover;
    std::vector<RomCandidate> candidates;
    std::vector<RomFeatures> features;
    candidates.reserve(moves.size());
    features.reserve(moves.size());
    std::uint64_t nodes = 0;
    unsigned depth = 0;

    for (std::size_t index = 0; index < moves.size(); ++index) {
        const shogi::Position after = position.after_move(moves[index]);

        // 基準評価は手番側の視点にする（子局面の評価は相手視点なので符号を反転する）
        int base_cp = 0;
        const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(after);
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing && terminal.winner.has_value()) {
            base_cp = *terminal.winner == mover ? config_.mate_cp : -config_.mate_cp;
        } else {
            const shogi::SearchResult child = base_->search(after, limits);
            base_cp = -child.score_cp;
            nodes += child.nodes;
            depth = std::max(depth, child.depth);
        }

        const RomFeatures feature = analyze_candidate(context, moves[index]);
        features.push_back(feature);
        candidates.push_back(RomCandidate{index, base_cp, rom_score(feature, config_.weights)});
    }

    const std::optional<std::size_t> chosen = select_rom_index(candidates, config_.epsilon_cp);
    if (!chosen.has_value())
        throw std::logic_error("rom: no candidate was selected");
    const RomCandidate& picked = candidates[*chosen];

    shogi::SearchResult result;
    result.best_move = moves[picked.index];
    result.score_cp = picked.base_score_cp;
    result.nodes = nodes;
    result.depth = depth;
    result.info =
        "rom mode=" + threat_mode_name(features[picked.index].mode) + " rom=" + std::to_string(picked.rom_score);
    return result;
}

} // namespace kadoka::rom
