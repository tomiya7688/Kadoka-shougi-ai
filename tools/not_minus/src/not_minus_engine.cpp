#include "kadoka/not_minus/not_minus_engine.hpp"

#include "kadoka/movegen.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::not_minus {

namespace {

/* {"責務": "kMaxChildDepth: 候補の子局面を探索する深さの上限", "補足": "NotMinusOptions の child_depth の検査範囲（1以上64以下）と同じ値"} */
constexpr int kMaxChildDepth = 64;

/* {"責務": "valid_child_depth: 深さが探索に使える範囲（1以上64以下）かを判定する", "処理": ["1: 1以上64以下なら true を返す"], "引数": {"depth": "判定する深さ"}, "戻り値": {"valid": "範囲内なら true"}, "副作用": "なし", "エラー": "なし"} */
bool valid_child_depth(const int depth) {
    return depth >= 1 && depth <= kMaxChildDepth;
}

/* {"責務": "valid_node_limit: ノード上限が探索に使える値（1以上）かを判定する", "処理": ["1: 1以上なら true を返す"], "引数": {"limit": "判定するノード上限"}, "戻り値": {"valid": "使えるなら true"}, "副作用": "なし", "エラー": "なし"} */
bool valid_node_limit(const std::int64_t limit) {
    return limit >= 1;
}

/* {"責務": "require_valid_options: 構築時の設定が探索に使えるかを検査する", "処理": ["1: child_depth が範囲外なら例外にする", "2: node_limit が1未満なら例外にする"], "引数": {"options": "検査する設定"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外なら std::invalid_argument"} */
void require_valid_options(const NotMinusOptions& options) {
    if (!valid_child_depth(options.child_depth)) {
        throw std::invalid_argument("not_minus child_depth must be between 1 and 64");
    }
    if (!valid_node_limit(options.node_limit)) {
        throw std::invalid_argument("not_minus node_limit must be at least 1");
    }
}

/* {"責務": "effective_options: 制限の指定を有効な範囲で既定の設定に上書きする", "処理": ["1: depth_limit が 1 以上 64 以下なら child_depth に使い、それ以外は既定値を使う", "2: node_limit が 1 以上 int64 の範囲内なら node_limit に使い、それ以外は既定値を使う"], "引数": {"defaults": "構築時の既定設定", "limits": "探索の制限"}, "戻り値": {"options": "この探索で使う設定（seed は既定値のまま）"}, "副作用": "なし", "エラー": "なし"} */
NotMinusOptions effective_options(const NotMinusOptions& defaults, const shogi::SearchLimits& limits) {
    NotMinusOptions options = defaults;
    // 符号なしのまま比べる（int への変換で範囲外の値が有効に見えるのを防ぐ）
    if (limits.depth_limit && *limits.depth_limit >= 1 &&
        *limits.depth_limit <= static_cast<unsigned>(kMaxChildDepth)) {
        options.child_depth = static_cast<int>(*limits.depth_limit);
    }
    if (limits.node_limit &&
        *limits.node_limit <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        const auto limit = static_cast<std::int64_t>(*limits.node_limit);
        if (valid_node_limit(limit)) {
            options.node_limit = limit;
        }
    }
    return options;
}

/* {"責務": "score_of_selected: 選んだ手の根の視点の評価値を、確定している場合だけ返す", "処理": ["1: 評価した候補の中から選んだ手を探す", "2: 確定していればその評価値を返し、未確定なら0を返す"], "引数": {"result": "選択器の記録"}, "戻り値": {"score": "選んだ手の評価値（未確定・手が無い時は0）"}, "副作用": "なし", "エラー": "なし"} */
int score_of_selected(const NotMinusResult& result) {
    if (!result.move) {
        return 0;
    }
    for (const CandidateTrace& trace : result.evaluated) {
        if (trace.move.from == result.move->from && trace.move.to == result.move->to &&
            trace.move.drop_piece == result.move->drop_piece && trace.move.promote == result.move->promote) {
            return trace.complete ? trace.score : 0;
        }
    }
    return 0;
}

} // namespace

/* {
     "責務": "NotMinusEngine: 既定の探索設定を検査して保持し、評価関数を作る",
     "処理": ["1: 設定の範囲を検査する", "2: 設定を保持する"],
     "引数": {"options": "既定の探索設定"},
     "戻り値": {"engine": "作った探索器"},
     "副作用": "なし",
     "エラー": "child_depth が 1 未満か 64 超、または node_limit が 1 未満なら std::invalid_argument"
   } */
NotMinusEngine::NotMinusEngine(NotMinusOptions options) : options_(std::move(options)) {
    require_valid_options(options_);
}

/* {
     "責務": "name: Engine の表示名（Registry ID）を返す",
     "戻り値": {"name": "\"not_minus\""},
     "副作用": "なし",
     "エラー": "なし"
   } */
std::string NotMinusEngine::name() const {
    return kNotMinusId;
}

/* {
     "責務": "search: 局面の根手をノットマイナスの方式で選ぶ",
     "処理": ["1: 制限を有効な範囲で設定に上書きする", "2: 合法手が無ければ詰み相当を返す", "3: 選択器で選び、評価値とノード数を結果にする"],
     "引数": {"position": "探索する局面（変更しない）", "limits": "探索の制限（time_limit は使わない）"},
     "戻り値": {"result": "選んだ手・根の視点の評価値・ノード数・深さ・停止理由の説明"},
     "副作用": "なし（局面は変更しない）",
     "エラー": "なし（不正な制限は既定値に置き換える）"
   } */
shogi::SearchResult NotMinusEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "not_minus no_legal_moves";
        return out;
    }

    const NotMinusOptions options = effective_options(options_, limits);
    const NotMinusSelector selector(evaluator_);
    const NotMinusResult result = selector.select(position, options);

    out.nodes = result.nodes;
    out.depth = static_cast<unsigned>(options.child_depth);
    if (result.move) {
        out.best_move = *result.move;
    }
    out.score_cp = score_of_selected(result);
    out.info =
        "not_minus stop=" + stop_reason_name(result.reason) + " evaluated=" + std::to_string(result.evaluated.size());
    return out;
}

/* {
     "責務": "make_not_minus_participant: Registry に登録する not_minus の競技個体を作る",
     "処理": ["1: family・層・種別・モデル参照を設定する", "2: 既定設定の各 hash を compute_config_hash で作る", "3: 個体の ID を計算する"],
     "引数": {"なし": ""},
     "戻り値": {"participant": "設定 hash と ID を設定した個体"},
     "副作用": "なし",
     "エラー": "なし"
   } */
kadoka::best::Participant make_not_minus_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kNotMinusId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kNotMinusId;
    participant.model_version = "v1";
    const NotMinusOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"child_depth", std::to_string(defaults.child_depth)},
        {"node_limit", std::to_string(defaults.node_limit)},
        {"seed", std::to_string(defaults.seed)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::not_minus
