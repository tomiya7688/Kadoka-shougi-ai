#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::game_ai {

/* {
  "責務": "PlayerId: 手番と視点を区別する着席番号を表す",
  "補足": "0から始まる連番。完全情報ゲームでも観測の引数は同じ形で渡す"
}
*/
using PlayerId = std::uint32_t;

/* {
  "責務": "ComputeBudget: 1回の探索や学習に許す計算量の上限と中断要求を表す",
  "フィールド": [
    "time_limit_ms: 時間上限（ミリ秒）。未指定なら上限なし",
    "node_limit: 探索ノードの上限。未指定なら上限なし",
    "cancel_flag: 中断要求。trueになったら実装は速やかに戻る。nullptrなら中断要求なし"
  ],
  "補足": "上限を超えた時の戻り値は Strategy と Trainer の契約で定める。上限の強制は実装側の責務"
}
*/
struct ComputeBudget {
    std::optional<std::uint64_t> time_limit_ms;
    std::optional<std::uint64_t> node_limit;
    const std::atomic<bool>* cancel_flag = nullptr;

    /* {
      "責務": "cancelled: 中断要求が出ているかを返す",
      "処理": [
        "1: cancel_flag が nullptr なら false を返す",
        "2: それ以外は cancel_flag の値を読んで返す"
      ],
      "引数": [],
      "戻り値": "中断要求が出ていれば true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] bool cancelled() const {
        return cancel_flag != nullptr && cancel_flag->load();
    }
};

/* {
  "責務": "DecisionLimits: 1手の決定に与える制限を表す。未指定の制限は上限なし",
  "フィールド": [
    "time_limit_ms: 時間上限（ミリ秒）。0以上。未指定なら上限なし",
    "node_limit: 評価ノード数の上限。未指定なら上限なし",
    "depth_limit: 探索の深さの上限。未指定なら上限なし"
  ],
  "補足": "設定 hash への正規化は limits_config_map と search_config_map で行う。負の時間は正規化の段階で拒否する"
}
*/
struct DecisionLimits {
    std::optional<std::int64_t> time_limit_ms;
    std::optional<std::uint64_t> node_limit;
    std::optional<std::uint64_t> depth_limit;
};

/* {
  "責務": "limits_config_map: DecisionLimits を設定 hash の入力の map に変換する",
  "処理": [
    "1: time_limit_ms が負なら std::invalid_argument を投げる",
    "2: 指定された制限だけを limits.time_limit_ms、limits.node_limit、limits.depth_limit のキーで入れる",
    "3: 値は先頭に 0 を付けない 10 進整数の文字列にする（0 は \"0\"）"
  ],
  "引数": [
    "limits: 1手の決定に与える制限"
  ],
  "戻り値": "キーと値が文字列の map。未指定の制限のキーは含まない",
  "副作用": "なし",
  "エラー": "time_limit_ms が負なら std::invalid_argument"
}
*/
inline std::map<std::string, std::string> limits_config_map(const DecisionLimits& limits) {
    std::map<std::string, std::string> config;
    if (limits.time_limit_ms) {
        if (*limits.time_limit_ms < 0)
            throw std::invalid_argument("時間上限は 0 以上である必要があります");
        config["limits.time_limit_ms"] = std::to_string(*limits.time_limit_ms);
    }
    if (limits.node_limit)
        config["limits.node_limit"] = std::to_string(*limits.node_limit);
    if (limits.depth_limit)
        config["limits.depth_limit"] = std::to_string(*limits.depth_limit);
    return config;
}

/* {
  "責務": "search_config_map: 制限と手法の設定を合わせ、search_config_hash の入力の map を作る",
  "処理": [
    "1: 手法の設定に limits. で始まるキーがあれば std::invalid_argument を投げる",
    "2: limits_config_map で制限の map を作る",
    "3: 制限と手法の設定を 1 つの map に合わせて返す"
  ],
  "引数": [
    "limits: 1手の決定に与える制限",
    "technique_settings: 手法を構築する時に固定した設定（固定の seed を含む）"
  ],
  "戻り値": "キーと値が文字列の map",
  "副作用": "なし",
  "エラー": "設定キーが limits. で始まる時、または制限が負の時は std::invalid_argument"
}
*/
inline std::map<std::string, std::string>
search_config_map(const DecisionLimits& limits, const std::map<std::string, std::string>& technique_settings) {
    for (const auto& entry : technique_settings) {
        if (entry.first.rfind("limits.", 0) == 0)
            throw std::invalid_argument("手法の設定のキーは limits. で始められません");
    }
    std::map<std::string, std::string> config = limits_config_map(limits);
    for (const auto& entry : technique_settings)
        config.insert(entry);
    return config;
}

/* {
  "責務": "canonical_config_json: 設定 map を、キーの辞書順に並べた空白なしの JSON object の文字列にする",
  "処理": [
    "1: map の順（UTF-8 byte 列の辞書順）に key と value を取り出す",
    "2: 文字列の \" と \\ と制御文字を JSON の書式で escape する",
    "3: {\"key\":\"value\"} を , で区切って並べ、全体を { } で囲む"
  ],
  "引数": [
    "config: キーと値が文字列の設定 map"
  ],
  "戻り値": "正規化された JSON object の文字列。SHA-256 の入力に使う",
  "副作用": "なし",
  "エラー": "なし"
}
*/
inline std::string canonical_config_json(const std::map<std::string, std::string>& config) {
    static const char* hex_digits = "0123456789abcdef";
    const auto append_escaped = [&](std::string& out, const std::string& text) {
        out += '"';
        for (const unsigned char c : text) {
            if (c == '"' || c == '\\') {
                out += '\\';
                out += static_cast<char>(c);
            } else if (c < 0x20) {
                out += "\\u00";
                out += hex_digits[c >> 4];
                out += hex_digits[c & 0x0F];
            } else {
                out += static_cast<char>(c);
            }
        }
        out += '"';
    };
    std::string json = "{";
    bool first = true;
    for (const auto& entry : config) {
        if (!first)
            json += ',';
        first = false;
        append_escaped(json, entry.first);
        json += ':';
        append_escaped(json, entry.second);
    }
    json += '}';
    return json;
}

/* {
  "責務": "ActionScore: 1つの合法手に付けた評価値と、任意の確信度を表す",
  "フィールド": [
    "action: 評価した合法手",
    "score: 評価値。有限値で、大きいほど優先する",
    "confidence: 0以上1以下の確信度。根拠が無ければ未指定"
  ]
}
*/
template <typename Action> struct ActionScore {
    Action action;
    double score = 0.0;
    std::optional<double> confidence;
};

/* {
  "責務": "GameAdapter: ゲーム固有の盤面・合法手・終局・観測を、共通の契約として要求する",
  "要求": [
    "型 State、Action、Observation を持つ。Action は == で比較できる",
    "legal_actions(state): 合法手の一覧を返す",
    "apply(state, action): 合法手を適用した次の状態を返す",
    "is_terminal(state): 終局なら true を返す",
    "observe(state, viewer): viewer に見せる観測を返す。完全情報ゲームは viewer を無視してよい",
    "outcome(state, viewer): 終局状態での viewer 視点の有限値を返す"
  ],
  "補足": "chance event と hidden-information の拡張はこの concept に含めない。未実装（依存: 対応ゲームの Adapter 実装）"
}
*/
template <typename G>
concept GameAdapter =
    (requires {
        typename G::State;
        typename G::Action;
        typename G::Observation;
    }) && std::equality_comparable<typename G::Action> &&
    requires(const G& game, const typename G::State& state, const typename G::Action& action, PlayerId viewer) {
        { game.legal_actions(state) } -> std::same_as<std::vector<typename G::Action>>;
        { game.apply(state, action) } -> std::same_as<typename G::State>;
        { game.is_terminal(state) } -> std::same_as<bool>;
        { game.observe(state, viewer) } -> std::same_as<typename G::Observation>;
        { game.outcome(state, viewer) } -> std::same_as<double>;
    };

/* {
  "責務": "Strategy: 観測と合法手から、合法手の順位表を作る方式を要求する",
  "要求": [
    "rank(observation, actions, budget): actions の全手を score の降順に並べた ActionScore の一覧を返す",
    "同じ seed と同じ入力に対して同じ順位表を返す（決定的であること）"
  ],
  "補足": "select は rank の先頭を返す select_action で行う。rank は観測だけを受け取り、観測に含まれない盤面を見ない"
}
*/
template <typename S, typename G>
concept Strategy =
    GameAdapter<G> && requires(S& strategy, const typename G::Observation& observation,
                               const std::vector<typename G::Action>& actions, const ComputeBudget& budget) {
        { strategy.rank(observation, actions, budget) } -> std::same_as<std::vector<ActionScore<typename G::Action>>>;
    };

/* {
  "責務": "validate_ranking: Strategy が返した順位表が契約を満たすかを検査する",
  "処理": [
    "1: 順位表の件数が合法手の件数と一致するかを確かめる",
    "2: 各合法手がちょうど1回ずつ現れるかを確かめる",
    "3: score が有限値で、confidence があれば 0 以上 1 以下かを確かめる",
    "4: score が大きい順に並んでいるかを確かめる"
  ],
  "引数": [
    "actions: 合法手の一覧",
    "ranked: Strategy が返した順位表"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "契約に違反していれば std::logic_error を投げる"
}
*/
template <typename Action>
void validate_ranking(const std::vector<Action>& actions, const std::vector<ActionScore<Action>>& ranked) {
    if (ranked.size() != actions.size())
        throw std::logic_error("順位表の件数が合法手の件数と一致しません");
    std::vector<bool> used(actions.size(), false);
    for (std::size_t i = 0; i < ranked.size(); ++i) {
        const ActionScore<Action>& entry = ranked[i];
        if (!std::isfinite(entry.score))
            throw std::logic_error("順位表の評価値が有限値ではありません");
        if (entry.confidence && !(*entry.confidence >= 0.0 && *entry.confidence <= 1.0))
            throw std::logic_error("順位表の確信度が 0 以上 1 以下ではありません");
        if (i > 0 && ranked[i - 1].score < entry.score)
            throw std::logic_error("順位表が評価値の降順に並んでいません");
        bool found = false;
        for (std::size_t j = 0; j < actions.size(); ++j) {
            if (!used[j] && actions[j] == entry.action) {
                used[j] = true;
                found = true;
                break;
            }
        }
        if (!found)
            throw std::logic_error("順位表に合法手以外、または重複した手があります");
    }
}

/* {
  "責務": "select_action: Strategy に順位表を作らせ、先頭の合法手を選ぶ",
  "処理": [
    "1: 合法手が空なら例外を投げる",
    "2: strategy.rank で順位表を作る",
    "3: validate_ranking で順位表を検査する",
    "4: 先頭の合法手を返す"
  ],
  "引数": [
    "strategy: 順位表を作る方式（状態を持つ場合があるため参照で受け取る）",
    "observation: 手番側に見せる観測",
    "actions: 合法手の一覧",
    "budget: 計算量の上限と中断要求"
  ],
  "戻り値": "選ばれた合法手",
  "副作用": "strategy の内部状態（乱数の状態など）が進むことがある",
  "エラー": "合法手が空なら std::invalid_argument、順位表が契約違反なら std::logic_error を投げる。G は明示して指定する"
}
*/
template <typename G, typename S>
    requires Strategy<S, G>
typename G::Action select_action(S& strategy, const typename G::Observation& observation,
                                 const std::vector<typename G::Action>& actions, const ComputeBudget& budget) {
    if (actions.empty())
        throw std::invalid_argument("合法手が空です");
    std::vector<ActionScore<typename G::Action>> ranked = strategy.rank(observation, actions, budget);
    validate_ranking(actions, ranked);
    return ranked.front().action;
}

/* {
  "責務": "Trainer: データセットから checkpoint を作り、checkpoint から学習を再開する方式を要求する",
  "要求": [
    "train(dataset, budget): データセットから checkpoint を作って返す",
    "resume(checkpoint, dataset, budget): 保存済み checkpoint に追加のデータで学習を続けた checkpoint を返す"
  ],
  "補足": "checkpoint の保存形式と seed の扱いは各 Trainer が定める。保存と読込の永続化は checkpoint 管理の責務"
}
*/
template <typename T, typename Dataset, typename Checkpoint>
concept Trainer =
    requires(T& trainer, const Dataset& dataset, const Checkpoint& checkpoint, const ComputeBudget& budget) {
        { trainer.train(dataset, budget) } -> std::same_as<Checkpoint>;
        { trainer.resume(checkpoint, dataset, budget) } -> std::same_as<Checkpoint>;
    };

} /* namespace kadoka::game_ai */
