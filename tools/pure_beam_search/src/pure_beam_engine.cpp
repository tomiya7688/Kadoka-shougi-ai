#include "kadoka/beam/pure_beam_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/beam/beam_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::beam {

namespace {

// 千日手の判定を行う最小の履歴長（同一局面4回には少なくとも13局面が要るため、それ未満では呼ばない）
constexpr std::size_t kMinRepetitionHistory = 13;

// {
//   責務: [terminal_score: 終局の値を、手番側の視点と根からの手数つきで返す],
//   処理: [1: 勝者があれば勝者の視点で勝ち負けの値にする] [2: 敗者があれば敗者の視点で負けの値にする] [3: どちらも無ければ0],
//   引数: [mover: 節の手番] [winner: 勝者（無ければ空）] [loser: 敗者（無ければ空）] [ply: 根からの手数],
//   戻り値: [score: 手番側の視点の値。詰みは手数が少ないほど大きい],
//   副作用: [なし],
//   エラー: [なし]
// }
int terminal_score(shogi::Color mover, std::optional<shogi::Color> winner, std::optional<shogi::Color> loser, int ply) {
    if (winner) {
        return *winner == mover ? alpha_beta::kMateScore - ply : -alpha_beta::kMateScore + ply;
    }
    if (loser) {
        return *loser == mover ? -alpha_beta::kMateScore + ply : alpha_beta::kMateScore - ply;
    }
    return 0;
}

// {
//   責務: [CoreBeamGame: Core の合法手・終局・千日手を使って、Beam Search の子の列挙と評価を与える],
//   フィールド: [pool_: 節の局面と親（番号は節の識別子）] [history_: 実対局の履歴（末尾は根の局面）] [evaluator_: 静的評価関数]
// }
class CoreBeamGame final : public BeamGame {
  public:
    // {
    //   責務: [CoreBeamGame: 根の局面と実対局の履歴から節の表を作る],
    //   引数: [root: 根の局面] [history: 実対局の履歴（末尾は root と一致する）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    CoreBeamGame(const shogi::Position& root, std::span<const shogi::Position> history)
        : history_(history.begin(), history.end()) {
        pool_.push_back(Entry{root, kRootHandle, false});
    }

    // {
    //   責務: [children: Core の合法手で節の子を作り、列挙順の識別子を返す],
    //   引数: [node: 子を作る節],
    //   戻り値: [children: 子の識別子の列（Core の合法手の順）],
    //   副作用: [pool_ に子を追加する],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<NodeHandle> children(NodeHandle node) override {
        const shogi::Position current = pool_[node].position;
        const auto moves = shogi::generate_legal_moves(current);
        std::vector<NodeHandle> handles;
        handles.reserve(moves.size());
        for (const auto& move : moves) {
            pool_.push_back(Entry{current.after_move(move), node, true});
            handles.push_back(pool_.size() - 1);
        }
        return handles;
    }

    // {
    //   責務: [probe: 節の終局を Core で判定し、非終局なら静的評価を返す],
    //   処理: [1: 終端判定（Core）を先に行う] [2: 同一局面の千日手を実対局の履歴と根からの経路で判定する] [3: 非終局なら MaterialEvaluator の値],
    //   引数: [node: 評価する節] [ply: 根からの手数],
    //   戻り値: [probe: 終局の有無と手番側の値],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] BeamProbe probe(NodeHandle node, int ply) override {
        const shogi::Position& position = pool_[node].position;
        const shogi::Color mover = position.side_to_move();
        const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(position);
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
            return BeamProbe{true, terminal_score(mover, terminal.winner, terminal.loser, ply)};
        }

        // 千日手は実対局の履歴に根からの経路を足して判定する
        // 根の子から節までの経路は、節から遡って集めた後に順序を戻して履歴へ足す
        std::vector<shogi::Position> path;
        for (NodeHandle current = node; current != kRootHandle; current = pool_[current].parent) {
            path.push_back(pool_[current].position);
        }
        std::vector<shogi::Position> full(history_);
        full.insert(full.end(), path.rbegin(), path.rend());
        if (full.size() >= kMinRepetitionHistory) {
            const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(full);
            switch (repetition.status) {
            case shogi::RepetitionStatus::None:
                break;
            case shogi::RepetitionStatus::Draw:
                return BeamProbe{true, 0};
            case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
                return BeamProbe{true, terminal_score(mover, std::nullopt, shogi::Color::Black, ply)};
            case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
                return BeamProbe{true, terminal_score(mover, std::nullopt, shogi::Color::White, ply)};
            }
        }
        return BeamProbe{false, evaluator_.evaluate(position)};
    }

  private:
    // {
    //   責務: [Entry: 節の局面と親を保持する],
    //   フィールド: [position: 節の局面] [parent: 親の識別子（根は自身）] [has_parent: 親を持つか]
    // }
    struct Entry {
        shogi::Position position;
        NodeHandle parent;
        bool has_parent;
    };

    std::deque<Entry> pool_{};
    std::vector<shogi::Position> history_{};
    alpha_beta::MaterialEvaluator evaluator_{};
};

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [options: 探索の設定] [result: Beam Search の結果] [stop_text: 停止理由の文字列] [fallback: 合法fallbackを返したか] [completed: 完了した根手の数] [unexpanded: 枝刈りされた子の合計] [approx: 枝刈りが起きたか],
//   戻り値: [info: 1行の説明],
//   処理: [1: 幅・深さ・評価回数・根手の完了数・未展開数・近似の有無・停止理由を連結する]
// }
std::string make_info(const PureBeamOptions& options, int depth, const BeamResult& result, const std::string& stop_text,
                      std::size_t completed, std::size_t unexpanded, bool approx, bool fallback) {
    return std::string("pure_beam_search width=") + std::to_string(options.width) + " depth=" + std::to_string(depth) +
           " nodes=" + std::to_string(result.nodes) + " roots_complete=" + std::to_string(completed) + "/" +
           std::to_string(result.roots.size()) + " unexpanded=" + std::to_string(unexpanded) +
           " approx=" + (approx ? "1" : "0") + " stop=" + (fallback ? std::string("fallback") : stop_text);
}

} // namespace

// {
//   責務: [PureBeamSearchEngine: 探索の設定を保持して探索器を作る],
//   引数: [options: 探索の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [width が0、max_depth が1未満、default_node_limit が1未満なら std::invalid_argument]
// }
PureBeamSearchEngine::PureBeamSearchEngine(PureBeamOptions options) : options_(options) {
    if (options_.width == 0) {
        throw std::invalid_argument("width must be at least 1");
    }
    if (options_.max_depth < 1) {
        throw std::invalid_argument("max_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
}

// {
//   責務: [name: Engineの表示名（Registry ID）を返す],
//   戻り値: [name: "pure_beam_search"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string PureBeamSearchEngine::name() const {
    return kPureBeamSearchId;
}

// {
//   責務: [search: 局面だけを履歴とみなして根手を選ぶ],
//   処理: [1: 局面1つだけの履歴で search_with_history を呼ぶ],
//   引数: [position: 探索する局面] [limits: 探索の制限],
//   戻り値: [result: 探索結果],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::SearchResult PureBeamSearchEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::span<const shogi::Position> single(&position, 1);
    return search_with_history(position, limits, single);
}

// {
//   責務: [history_aware: 履歴つき探索を実装しているため true を返す],
//   戻り値: [aware: true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool PureBeamSearchEngine::history_aware() const {
    return true;
}

// {
//   責務: [search: 履歴つきの探索要求を処理し、千日手判定に実対局の履歴を渡す],
//   処理: [1: 履歴が空、または末尾が探索対象と一致しなければ例外を送出する] [2: search_with_history を呼ぶ],
//   引数: [request: 局面・制限・履歴],
//   戻り値: [result: 探索結果],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 履歴が空、または末尾が探索対象と一致しない]
// }
shogi::SearchResult PureBeamSearchEngine::search(const shogi::SearchRequest& request) {
    if (request.history.positions.empty() ||
        !shogi::detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_with_history(request.position, request.limits, request.history.positions);
}

// {
//   責務: [request_cancel: 実行中または次の探索へ中断を要求する],
//   処理: [1: 中断の旗を立てる],
//   副作用: [cancel_ が true になる],
//   エラー: [なし]
// }
void PureBeamSearchEngine::request_cancel() noexcept {
    cancel_.store(true);
}

// {
//   責務: [clear_cancel: 中断要求を取り消す],
//   処理: [1: 中断の旗を下ろす],
//   副作用: [cancel_ が false になる],
//   エラー: [なし]
// }
void PureBeamSearchEngine::clear_cancel() noexcept {
    cancel_.store(false);
}

// {
//   責務: [cancel_requested: 中断要求が立っているかを返す],
//   戻り値: [requested: 立っていれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool PureBeamSearchEngine::cancel_requested() const noexcept {
    return cancel_.load();
}

// {
//   責務: [search_with_history: 履歴を使って根手を Beam Search で選ぶ本体],
//   処理: [1: 根の合法手を Core で列挙し、無ければ詰みの負値を返す] [2: 評価回数・時間・中断の上限を設定する] [3: CoreBeamGame で run_beam_search を呼ぶ]
//   [4: 完了した最良の根手を返す。無ければ合法手の先頭を返す（合法fallback）],
//   引数: [position: 探索する局面] [limits: 探索の制限] [history: 実対局の履歴（末尾は position）],
//   戻り値: [result: 探索結果],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult PureBeamSearchEngine::search_with_history(const shogi::Position& position,
                                                              const shogi::SearchLimits& limits,
                                                              std::span<const shogi::Position> history) {
    shogi::SearchResult out;
    const auto started = std::chrono::steady_clock::now();

    // 根に合法手が無ければ指す手が無いため、詰みの負値と理由だけ返す（合法手は捏造しない）
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_beam_search stop=no_legal_moves";
        return out;
    }
    // 合法手は Core の列挙だけを使い、先頭を fallback として最初に確保する
    out.best_move = moves.front();

    const int depth =
        (limits.depth_limit && *limits.depth_limit > 0) ? static_cast<int>(*limits.depth_limit) : options_.max_depth;
    out.depth = static_cast<unsigned>(depth);
    BeamConfig config;
    config.width = options_.width;
    config.max_depth = depth;
    config.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);

    // 中断の旗と時間上限を、各展開と各評価の前に確かめる
    bool timed_out = false;
    const StopCheck should_stop = [this, started, &limits, &timed_out]() {
        if (cancel_requested()) {
            return true;
        }
        if (limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit) {
            timed_out = true;
            return true;
        }
        return false;
    };

    CoreBeamGame game(position, history);
    const BeamResult result = run_beam_search(game, config, should_stop);

    std::size_t completed = 0;
    std::size_t unexpanded = 0;
    bool approx = false;
    for (const BeamRootReport& report : result.roots) {
        if (report.complete) {
            ++completed;
            unexpanded += report.unexpanded;
            approx = approx || report.approx;
        }
    }
    std::string stop_text = "completed";
    if (result.stop == BeamStopReason::NodeLimit) {
        stop_text = "node_limit";
    } else if (result.stop == BeamStopReason::Cancelled) {
        stop_text = timed_out ? "time_limit" : "cancel";
    } else if (result.stop == BeamStopReason::NoMoves) {
        stop_text = "no_legal_moves";
    }

    out.nodes = result.nodes;
    const bool fallback = !result.best_index.has_value();
    if (!fallback) {
        // 根の子の並びは Core の合法手の並びと同じなので、番号で手を引ける
        out.best_move = moves[*result.best_index];
        out.score_cp = result.best_score;
    } else {
        out.score_cp = 0;
    }
    out.info = make_info(options_, depth, result, stop_text, completed, unexpanded, approx, fallback);
    return out;
}

// {
//   責務: [make_pure_beam_participant: Registryに登録する pure_beam_search の競技個体を作る],
//   処理: [1: 既定の PureBeamOptions で make_pure_beam_participant(options) を呼ぶ],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_pure_beam_participant() {
    return make_pure_beam_participant(PureBeamOptions{});
}

/*
{
  "責務": { "make_pure_beam_participant": "指定した探索設定の pure_beam_search の競技個体を作る（設定が違えば hash と ID も変わる）" },
  "引数": { "options": "個体の探索設定（width・max_depth・default_node_limit）" },
  "戻り値": { "participant": "指定設定の hash と ID を設定した個体" },
  "処理": [
    "探索設定の値を検証する（width・max_depth・default_node_limit が不正なら例外）",
    "family・層・種別・モデル参照を設定し、探索設定の各値から search_config_hash を作る",
    "個体のIDを計算する"
  ],
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "width が0、max_depth が1未満、default_node_limit が1未満" }
}
*/
kadoka::best::Participant make_pure_beam_participant(const PureBeamOptions& options) {
    if (options.width == 0 || options.max_depth < 1 || options.default_node_limit < 1) {
        throw std::invalid_argument("pure beam options must have width, max_depth and node limit of at least 1");
    }
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kPureBeamSearchId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kPureBeamSearchId;
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"width", std::to_string(options.width)},
        {"max_depth", std::to_string(options.max_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"evaluator", "material"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::beam
