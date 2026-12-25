#pragma once

/* {
  "責務": {"strategy_engine": "Game Adapter（局面・合法手の供給）と StrategyLike（手法）を、Manifest（識別情報）つきで登録し、合法手の中から1手を決める StrategyEngine を提供する（Issue #210）"},
  "依存": ["kadoka/ai_technique/contract.hpp（StrategyLike・DecisionRequest・checked_decide）", "標準ライブラリのみ"],
  "補足": ["ゲーム固有の型（盤面・手の表現）は Adapter の側に置く。このヘッダは将棋の型を知らない（#208）", "接続先の型（ユキムラ・メリースライム）は shogi_connection.hpp に置く"]
}
*/

#include "kadoka/ai_technique/contract.hpp"

#include <concepts>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::strategy_engine {

/* {
  "責務": {"GameAdapterLike": "ゲームの局面・手の型と合法手の生成を提供する Game Adapter の契約を表す"},
  "要件": [
    "State と Move の型を持つ",
    "static constexpr な game_name（例: \"shogi\"）を持つ",
    "legal_moves(state) は Move の列を返す",
    "Move は既定構築でき、== で比べられる"
  ],
  "補足": ["合法手の規則は Adapter の中に閉じる。Strategy は Adapter が作った合法手だけを受け取る（#208、#203 の合法手制約）"]
}
*/
template <class A>
concept GameAdapterLike = requires(const A& adapter, const typename A::State& state) {
    typename A::State;
    typename A::Move;
    { A::game_name } -> std::convertible_to<std::string_view>;
    { adapter.legal_moves(state) } -> std::same_as<std::vector<typename A::Move>>;
} && std::default_initializable<typename A::Move> && std::equality_comparable<typename A::Move>;

/* {
  "責務": {"StrategyManifest": "登録された手法の識別情報（識別子・対応ゲーム・表示名・由来・学習の有無）を保持する"},
  "フィールド": {
    "technique_id": "手法の識別子。family.technique@version の形式（is_valid_technique_id を満たす）",
    "game": "対応する Game Adapter の game_name。エンジンの Adapter と一致しなければ登録を拒否する",
    "display_name": "表示名（空でないこと）",
    "source": "由来（例: expert = 公式 Expert から作った）。空でないこと",
    "learns": "学習で作られた重みを使うか"
  },
  "補足": ["値の正本は各手法の宣言（例: ExpertManifest）。ここへは変換して複写する（shogi_connection.hpp の from_expert_manifest）"]
}
*/
struct StrategyManifest {
    std::string technique_id;
    std::string game;
    std::string display_name;
    std::string source;
    bool learns = false;
};

/* {
  "責務": {"validate_manifest": "Manifest の必須項目と識別子の形式を検査する"},
  "処理": [
    "1: technique_id が is_valid_technique_id を満たすことを確かめる",
    "2: game・display_name・source が空でないことを確かめる"
  ],
  "引数": {"manifest": "検査する Manifest"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"std::invalid_argument": "識別子の形式違い、または空の項目"}
}
*/
inline void validate_manifest(const StrategyManifest& manifest) {
    if (!ai_technique::is_valid_technique_id(manifest.technique_id))
        throw std::invalid_argument("technique_id must be family.technique@version: " + manifest.technique_id);
    if (manifest.game.empty())
        throw std::invalid_argument("manifest.game must not be empty");
    if (manifest.display_name.empty())
        throw std::invalid_argument("manifest.display_name must not be empty");
    if (manifest.source.empty())
        throw std::invalid_argument("manifest.source must not be empty");
}

/* {
  "責務": {"StrategyEngine": "Game Adapter と複数の Strategy を束ね、識別子で手法を選んで1手を決める"},
  "処理": [
    "register_strategy で Manifest と手法を登録する（識別子の重複・ゲームの不一致を拒否する）",
    "decide で Adapter から合法手を作り、選んだ手法に checked_decide で決めさせる",
    "manifests で登録済みの Manifest を識別子の順に返す"
  ],
  "フィールド": {
    "adapter_": "局面と合法手を供給する Game Adapter",
    "entries_": "識別子から、Manifest と決定関数の組への対応"
  },
  "補足": ["登録した手法は checked_decide の契約（合法手・確信度・評価値）で検査される"]
}
*/
template <GameAdapterLike Adapter> class StrategyEngine {
  public:
    using State = typename Adapter::State;
    using Move = typename Adapter::Move;
    using Request = ai_technique::DecisionRequest<State, Move>;
    using Decide = std::function<ai_technique::Decision<Move>(const Request&)>;

    /* {
      "責務": {"StrategyEngine": "Adapter を受け取り、空の登録で Engine を作る"},
      "処理": ["1: Adapter を保持する"],
      "引数": {"adapter": "Game Adapter（値で受け取り保持する）"},
      "戻り値": {},
      "副作用": "なし",
      "エラー": {}
    }
    */
    explicit StrategyEngine(Adapter adapter) : adapter_(std::move(adapter)) {}

    /* {
      "責務": {"register_strategy": "Manifest と手法を登録する。手法は値で受け取り、Engine が所有する"},
      "処理": [
        "1: Manifest を検査する（validate_manifest）",
        "2: game が Adapter の game_name と一致することを確かめる",
        "3: 識別子が未登録であることを確かめる",
        "4: 手法を共有ポインタで保持し、決定関数として登録する"
      ],
      "引数": {"manifest": "手法の識別情報", "strategy": "StrategyLike を満たす手法"},
      "戻り値": {},
      "副作用": "登録一覧に1件追加する",
      "エラー": {"std::invalid_argument": "Manifest が不正、ゲームの不一致、識別子の重複", "std::logic_error": "手法の name() が Manifest の technique_id と違う"}
    }
    */
    template <class S>
        requires ai_technique::StrategyLike<S, State, Move>
    void register_strategy(StrategyManifest manifest, S strategy) {
        auto shared = std::make_shared<S>(std::move(strategy));
        if (shared->name() != manifest.technique_id)
            throw std::logic_error("strategy name must equal manifest.technique_id: " + manifest.technique_id);
        register_function(std::move(manifest), [shared](const Request& request) { return shared->decide(request); });
    }

    /* {
      "責務": {"register_function": "Manifest と決定関数を登録する（手法の型を持たない登録口）"},
      "処理": [
        "1: Manifest を検査する（validate_manifest）",
        "2: game が Adapter の game_name と一致することを確かめる",
        "3: 識別子が未登録であることを確かめる",
        "4: 決定関数を登録する"
      ],
      "引数": {"manifest": "手法の識別情報", "decide": "Request から Decision を返す関数（空不可）"},
      "戻り値": {},
      "副作用": "登録一覧に1件追加する",
      "エラー": {"std::invalid_argument": "Manifest が不正、ゲームの不一致、識別子の重複、決定関数が空"}
    }
    */
    void register_function(StrategyManifest manifest, Decide decide) {
        validate_manifest(manifest);
        if (manifest.game != Adapter::game_name)
            throw std::invalid_argument("manifest.game must match the adapter game: " + manifest.game);
        if (!decide)
            throw std::invalid_argument("decide must be callable");
        if (entries_.contains(manifest.technique_id))
            throw std::invalid_argument("technique_id is already registered: " + manifest.technique_id);
        const std::string id = manifest.technique_id;
        entries_.emplace(id, Entry{std::move(manifest), std::move(decide)});
    }

    /* {
      "責務": {"decide": "識別子の手法で、局面の合法手の中から1手を決める"},
      "処理": [
        "1: 識別子が登録されているかを確かめる",
        "2: Adapter から合法手を生成する（空なら checked_decide が拒否する）",
        "3: 登録された決定関数を checked_decide で呼び、契約を検査する"
      ],
      "引数": {"technique_id": "手法の識別子", "state": "局面（寿命は呼び出し側が保証する）", "limits": "時間・ノード・深さの制限", "seed": "乱数の種"},
      "戻り値": {"decision": "契約を満たす決定結果"},
      "副作用": "決定関数を1回呼ぶ",
      "エラー": {"std::out_of_range": "識別子が未登録", "std::invalid_argument": "合法手が空、または手法の入力が不正", "std::logic_error": "手法の契約違反"}
    }
    */
    [[nodiscard]] ai_technique::Decision<Move> decide(const std::string& technique_id, const State& state,
                                                      const ai_technique::DecisionLimits& limits,
                                                      std::uint64_t seed) const {
        const auto found = entries_.find(technique_id);
        if (found == entries_.end())
            throw std::out_of_range("technique_id is not registered: " + technique_id);
        const std::vector<Move> legal = adapter_.legal_moves(state);
        const Request request{state, std::span<const Move>(legal), limits, seed};
        FunctionStrategy strategy{found->second.manifest.technique_id, found->second.decide};
        return ai_technique::checked_decide(strategy, request);
    }

    /* {
      "責務": {"manifests": "登録済みの Manifest を識別子の順に返す"},
      "処理": ["1: 登録一覧を識別子の順に走査して複写する"],
      "引数": {},
      "戻り値": {"manifests": "Manifest の列"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<StrategyManifest> manifests() const {
        std::vector<StrategyManifest> result;
        result.reserve(entries_.size());
        for (const auto& [id, entry] : entries_)
            result.push_back(entry.manifest);
        return result;
    }

    /* {
      "責務": {"adapter": "保持している Game Adapter を参照で返す（合法手の生成や局面の検査に使う）"},
      "処理": ["1: 保持している Adapter を返す"],
      "引数": {},
      "戻り値": {"adapter": "Game Adapter の参照"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] const Adapter& adapter() const noexcept {
        return adapter_;
    }

  private:
    /* {
      "責務": {"Entry": "登録1件の Manifest と決定関数の組を保持する"},
      "フィールド": {"manifest": "識別情報", "decide": "決定関数"}
    }
    */
    struct Entry {
        StrategyManifest manifest;
        Decide decide;
    };

    /* {
      "責務": {"FunctionStrategy": "登録された決定関数を StrategyLike として checked_decide に渡すための包み"},
      "フィールド": {"id_": "手法の識別子", "decide_": "決定関数"},
      "補足": ["名前と決定関数だけを持つ。状態は決定関数の側に閉じる"]
    }
    */
    class FunctionStrategy {
      public:
        /* {
          "責務": {"FunctionStrategy": "識別子と決定関数から包みを作る"},
          "引数": {"id": "手法の識別子", "decide": "決定関数"},
          "副作用": "なし",
          "エラー": {}
        }
        */
        FunctionStrategy(std::string id, Decide decide) : id_(std::move(id)), decide_(std::move(decide)) {}

        /* {
          "責務": {"name": "識別子を返す"},
          "処理": ["1: 保持している識別子を返す"],
          "引数": {},
          "戻り値": {"name": "family.technique@version"},
          "副作用": "なし",
          "エラー": {}
        }
        */
        [[nodiscard]] std::string name() const {
            return id_;
        }

        /* {
          "責務": {"decide": "決定関数を呼んで結果を返す"},
          "処理": ["1: 決定関数に要求を渡す"],
          "引数": {"request": "1手の決定の入力"},
          "戻り値": {"decision": "決定関数の結果"},
          "副作用": "決定関数を呼ぶ",
          "エラー": {"std::bad_function_call": "決定関数が空（登録時に拒否するため通常は起きない）"}
        }
        */
        [[nodiscard]] ai_technique::Decision<Move> decide(const Request& request) {
            return decide_(request);
        }

      private:
        std::string id_;
        Decide decide_;
    };

    Adapter adapter_;
    std::map<std::string, Entry> entries_;
};

} // namespace kadoka::strategy_engine
