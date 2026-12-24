#pragma once

// {
//   責務: [定跡データを候補手の供給源として提供し、定跡が無い局面では探索候補へ戻す接続を提供する],
//   依存: [kadoka_shogi_move_selector（MoveSelector・ScoredMove）]
// }

#include "kadoka/move_selector/move_selector.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::opening {

// {
//   責務: [OpeningCandidate: 定跡が示す1つの候補手と、その信頼度・重みを保持する],
//   フィールド: [move: 候補の指し手] [confidence: 信頼度（0以上1以下の有限値）] [weight: 重み（0以上の有限値）]
// }
struct OpeningCandidate {
    shogi::Move move{};
    double confidence = 0.0;
    double weight = 0.0;
};

// {
//   責務: [OpeningSource: 候補手を供給した出所を示す],
//   処理: [1: 定跡の候補なら opening を返す] [2: 探索側の候補へ戻したなら engine_fallback を返す]
// }
enum class OpeningSource { opening, engine_fallback };

// {
//   責務: [OpeningChoice: 選んだ手と、その出所を組にする],
//   フィールド: [move: 選んだ指し手] [source: 出所]
// }
struct OpeningChoice {
    shogi::Move move{};
    OpeningSource source = OpeningSource::engine_fallback;
};

// {
//   責務: [OpeningProvider: 局面の識別子から定跡の候補手を返す共通インターフェース],
//   処理: [1: 局面の識別子で定跡を探す] [2: 見つからなければ空の列を返す]
// }
class OpeningProvider {
  public:
    // {
    //   責務: [~OpeningProvider: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~OpeningProvider() = default;

    // {
    //   責務: [name: 供給源の表示名を返す],
    //   戻り値: [name: 供給源の名前]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [candidates: 局面の定跡候補を返す],
    //   引数: [position_key: 局面の識別子（空でないこと）],
    //   戻り値: [candidates: 定跡の候補。定跡が無ければ空]
    // }
    [[nodiscard]] virtual std::vector<OpeningCandidate> candidates(std::string_view position_key) const = 0;
};

// {
//   責務: [InMemoryOpeningProvider: 局面識別子ごとの定跡候補を保持する、メモリ上の供給源],
//   処理: [1: 登録時に候補を検証する] [2: 検索時は登録済みの候補を返す],
//   フィールド: [table_: 局面識別子から候補の列への対応]
// }
class InMemoryOpeningProvider final : public OpeningProvider {
  public:
    // {
    //   責務: [add: 局面の定跡候補を登録する（同じ局面は後の登録で置き換える）],
    //   処理: [1: 局面識別子と候補を検証する] [2: 表に格納する],
    //   引数: [position_key: 局面の識別子（空でないこと）] [candidates: 候補の列（信頼度・重みは範囲内）],
    //   戻り値: [],
    //   副作用: [表が変わる],
    //   エラー: [不正な識別子・信頼度・重みはinvalid_argument]
    // }
    void add(std::string position_key, std::vector<OpeningCandidate> candidates);

    // {
    //   責務: [name: 供給源の表示名を返す],
    //   戻り値: [name: "in_memory"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [candidates: 登録済みの候補を返す],
    //   引数: [position_key: 局面の識別子],
    //   戻り値: [candidates: 候補の列。未登録なら空]
    // }
    [[nodiscard]] std::vector<OpeningCandidate> candidates(std::string_view position_key) const override;

  private:
    std::map<std::string, std::vector<OpeningCandidate>, std::less<>> table_;
};

// {
//   責務: [choose_with_opening: 定跡の候補を優先して選び、無ければ探索側の候補へ戻して選ぶ],
//   処理: [1: 定跡の候補を信頼度と重みの積のスコアに変換する] [2: 選択器で選ぶ] [3: 手が無ければ探索側の候補を同じ選択器で選ぶ],
//   引数: [provider: 定跡の供給源] [position_key: 局面の識別子] [selector: 着手の選択器] [engine_candidates: 探索側のスコア付き候補],
//   戻り値: [choice: 選んだ手と出所。どちらからも手が無ければ nullopt],
//   副作用: [selectorの乱数源の状態が進むことがある],
//   エラー: [なし]
// }
std::optional<OpeningChoice> choose_with_opening(const OpeningProvider& provider, std::string_view position_key,
                                                 move_selector::MoveSelector& selector,
                                                 std::span<const move_selector::ScoredMove> engine_candidates);

// {
//   責務: [OpeningSettings: 候補生成への定跡接続を有効にするかと、再現用のseedの記録を保持する],
//   処理: [1: 既定では無効にし、定跡の供給源を参照しない] [2: 有効時だけ定跡の候補を先に試す],
//   フィールド: [enabled: 定跡接続の有効フラグ（既定 false）] [seed: 選択器を作ったときのseedの記録（再現用。この型は乱数を使わない）]
// }
struct OpeningSettings {
    bool enabled = false;
    std::uint64_t seed = 0;
};

// {
//   責務: [OpeningDecisionRecord: 1手の決定を再現するための情報を記録する],
//   フィールド: [enabled: 定跡接続が有効だったか] [provider_name: 供給源の表示名] [selector_name: 選択器の表示名] [seed: 設定上のseed] [choice: 選んだ手と出所（手が無ければnullopt）]
// }
struct OpeningDecisionRecord {
    bool enabled = false;
    std::string provider_name;
    std::string selector_name;
    std::uint64_t seed = 0;
    std::optional<OpeningChoice> choice;
};

// {
//   責務: [EngineCandidateGenerator: 探索側のスコア付き候補を局面から作る差し込み口],
//   処理: [1: 局面の識別子を受け取る] [2: 探索側のスコア付き候補を返す],
//   引数: [position_key: 局面の識別子],
//   戻り値: [candidates: 探索側のスコア付き候補],
//   補足: [賢者メリースライムの候補生成は未実装のため、呼び出し側が差し込む（接続先は #16）]
// }
using EngineCandidateGenerator = std::function<std::vector<move_selector::ScoredMove>(std::string_view position_key)>;

// {
//   責務: [decide_with_opening: 候補生成へ定跡を接続し、有効・無効の設定に従って1手を決めて記録する],
//   処理: [1: 空の生成器・空の局面識別子（有効時）を拒否する] [2: 探索側の候補を生成器から得る] [3: 有効なら定跡を先に試し、無効なら探索側の候補だけで選ぶ] [4: 再現用の記録を組にして返す],
//   引数: [settings: 定跡接続の設定] [provider: 定跡の供給源] [position_key: 局面の識別子] [selector: 着手の選択器] [generate_engine_candidates: 探索側の候補の生成器],
//   戻り値: [record: 決定の記録。手が無ければ record.choice は nullopt],
//   副作用: [selectorの乱数源の状態が進むことがある],
//   エラー: [生成器が空、または有効時に局面の識別子が空ならinvalid_argument]
// }
[[nodiscard]] OpeningDecisionRecord decide_with_opening(const OpeningSettings& settings,
                                                        const OpeningProvider& provider, std::string_view position_key,
                                                        move_selector::MoveSelector& selector,
                                                        const EngineCandidateGenerator& generate_engine_candidates);

} // namespace kadoka::opening
