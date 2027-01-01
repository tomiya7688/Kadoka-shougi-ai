#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace kadoka::archive {

/* {
  "責務": "ArchiveKind: archiveへ登録する局面の種類を識別する",
  "フィールド": [
    "rare_position: 出現回数が少ない珍しい局面",
    "disagreement_position: 評価エンジン間の不一致が大きい局面",
    "historical_weakness: 過去の対局で大きく損をした弱点局面"
  ]
} */
enum class ArchiveKind : std::uint8_t { rare_position, disagreement_position, historical_weakness };

/* {
  "責務": "ArchivePolicy: archiveへの登録閾値と優先度の重みを設定する",
  "フィールド": [
    "rare_max_occurrences: この出現回数以下を珍しい局面とする。既定値2は2回以内の出現を珍しいとみなす",
    "disagreement_threshold: engine disagreementがこの値以上なら不一致局面とする。既定値0.5は不一致が半分以上の局面",
    "weakness_threshold: 損失の深刻度がこの値以上なら弱点局面とする。既定値0.5は深刻度が半分以上の局面",
    "rarity_weight: 珍しさの重み。既定値1は他の重みと同じ寄与",
    "disagreement_weight: 不一致の重み。既定値1",
    "weakness_weight: 弱点の重み。既定値1",
    "max_entries: archiveが保持する最大件数。超えた時は優先度の最も低い局面を退避する。既定値10000"
  ]
} */
struct ArchivePolicy {
    std::uint64_t rare_max_occurrences = 2;
    double disagreement_threshold = 0.5;
    double weakness_threshold = 0.5;
    double rarity_weight = 1.0;
    double disagreement_weight = 1.0;
    double weakness_weight = 1.0;
    std::size_t max_entries = 10000;
};

/* {
  "責務": "ArchiveObservation: 学習データ側で見つけた1局面の観測を、出典付きで保持する",
  "フィールド": [
    "position_sfen: 観測した局面（SFENの4欄形式）",
    "dataset_id: 出典データ集合ID",
    "dataset_revision: 上書きされない出典revision",
    "sample_id: 出典サンプルID",
    "occurrence_count: この観測で数えた出現回数（1以上）",
    "engine_disagreement: 評価エンジン間の不一致（0から1）。未提供は0",
    "loss_severity: 過去の対局での損失の深刻度（0から1）。未提供は0"
  ]
} */
struct ArchiveObservation {
    std::string position_sfen;
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
    std::uint64_t occurrence_count = 1;
    double engine_disagreement = 0.0;
    double loss_severity = 0.0;
};

/* {
  "責務": "ArchiveEntry: archiveに保存された局面と、その優先度の根拠を保持する",
  "フィールド": [
    "position_sfen: 局面。archive内で一意",
    "dataset_id: 最初の観測の出典データ集合ID",
    "dataset_revision: 最初の観測の出典revision",
    "sample_id: 最初の観測の出典サンプルID",
    "occurrence_count: 全観測の出現回数の合計",
    "max_engine_disagreement: 全観測のengine disagreementの最大値",
    "max_loss_severity: 全観測の損失深刻度の最大値",
    "rollout_count: この局面からbranch rolloutを行った回数",
    "rare: 珍しい局面のarchiveに属するか",
    "disagreement: 不一致局面のarchiveに属するか",
    "weakness: 弱点局面のarchiveに属するか"
  ]
} */
struct ArchiveEntry {
    std::string position_sfen;
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
    std::uint64_t occurrence_count = 0;
    double max_engine_disagreement = 0.0;
    double max_loss_severity = 0.0;
    std::uint64_t rollout_count = 0;
    bool rare = false;
    bool disagreement = false;
    bool weakness = false;
};

/* {
  "責務": "BranchRoot: branch rolloutの起点として選ばれた局面と、その優先度を保持する",
  "フィールド": [
    "position_sfen: 起点局面",
    "priority: 選択時の優先度",
    "rollout_count: 選択時点までのrollout回数"
  ]
} */
struct BranchRoot {
    std::string position_sfen;
    double priority = 0.0;
    std::uint64_t rollout_count = 0;
};

/* {
  "責務": "BranchRolloutRequest: 起点局面から合法な対局を派生させる実行依頼を表す",
  "フィールド": [
    "root_position_sfen: 派生の起点局面。過去の対局を巻き戻さず、この局面から前向きに進める",
    "depth: 起点からの最大手数（1以上）",
    "branch_count: 起点から派生させる対局数（1以上）"
  ]
} */
struct BranchRolloutRequest {
    std::string root_position_sfen;
    std::size_t depth = 0;
    std::size_t branch_count = 0;
};

/* {
  "責務": "PositionArchive: 珍しい・不一致・弱点の局面を登録し、優先度に従って起点を選ぶ",
  "処理": [
    "1: 観測を検証し、同一局面は出現回数と最大値をまとめる",
    "2: 閾値から属するarchiveを決め、どれにも属さない局面は保存しない",
    "3: 件数上限を超えたら優先度の最も低い局面を退避する",
    "4: rollout回数に応じて新規性を下げ、同じ局面ばかり選ばれないようにする"
  ],
  "フィールド": [
    "policy: 登録閾値と優先度の重み",
    "entries_: 局面SFENをキーとする保存済み局面（辞書順）"
  ]
} */
class PositionArchive {
  public:
    /* {
      "責務": "PositionArchive: 方針を検証して空のarchiveを作る",
      "処理": ["1: policyを検証する", "2: 空の保存領域を作る"],
      "引数": ["policy: 登録閾値・重み・件数上限"],
      "戻り値": [],
      "エラー": ["閾値・重みが範囲外、または件数上限が0の場合はstd::invalid_argument"]
    } */
    explicit PositionArchive(ArchivePolicy policy = {});

    /* {
      "責務": "add_observation: 1件の観測を検証して保存、または既存局面へ統合する",
      "処理": [
        "1: 観測の局面・出典・値域を検証する",
        "2: 既存の局面なら出現回数を加算し、不一致・損失は最大値を残す",
        "3: 閾値から所属archiveを決め、所属が無ければ保存しない（既存なら削除する）",
        "4: 件数上限を超えたら優先度の最も低い局面を退避する"
      ],
      "引数": ["observation: 出典付きの観測"],
      "戻り値": [],
      "エラー": [
        "局面がSFENの4欄形式でない、出典IDが空、出現回数が0、値が[0,1]外はstd::invalid_argument",
        "出現回数の合計がuint64_tを超える場合はstd::overflow_error"
      ],
      "副作用": ["archiveの内容を変更する"]
    } */
    void add_observation(const ArchiveObservation& observation);

    /* {
      "責務": "record_rollout: 起点局面からbranch rolloutを1回行ったことを記録し、新規性を下げる",
      "処理": ["1: 局面を探す", "2: 見つかれば rollout_count を1増やす"],
      "引数": ["position_sfen: rollout元の局面"],
      "戻り値": ["recorded: 記録できたらtrue。局面が無い（未登録または退避済み）ならfalse"],
      "エラー": [],
      "副作用": ["該当局面のrollout_countを変更する"]
    } */
    [[nodiscard]] bool record_rollout(const std::string& position_sfen);

    /* {
      "責務": "priority: 保存済み局面の優先度（新規性×各根拠の重み付き和）を返す",
      "処理": [
        "1: 新規性を 1 / sqrt(1 + rollout_count) で求める",
        "2: 珍しさを 1 / sqrt(occurrence_count) で求める",
        "3: 珍しさ・不一致・弱点の重み付き和に新規性を掛ける"
      ],
      "引数": ["entry: 評価する保存済み局面"],
      "戻り値": ["priority: 0以上の優先度。重みが全て0なら0"],
      "エラー": [],
      "副作用": []
    } */
    [[nodiscard]] double priority(const ArchiveEntry& entry) const;

    /* {
      "責務": "find: 局面SFENから保存済みの局面を探す",
      "処理": ["1: 辞書から局面を探す"],
      "引数": ["position_sfen: 探す局面"],
      "戻り値": ["entry: 見つかった局面へのポインタ。無ければnullptr"],
      "エラー": [],
      "副作用": []
    } */
    [[nodiscard]] const ArchiveEntry* find(const std::string& position_sfen) const;

    /* {
      "責務": "entries_in: 指定したarchiveに属する局面を辞書順で返す",
      "処理": ["1: 保存済み局面を辞書順に走査する", "2: 指定archiveの所属フラグが立つ局面を集める"],
      "引数": ["kind: 取り出すarchiveの種類"],
      "戻り値": ["entries: 指定archiveに属する局面の写し"],
      "エラー": [],
      "副作用": []
    } */
    [[nodiscard]] std::vector<ArchiveEntry> entries_in(ArchiveKind kind) const;

    /* {
      "責務": "select_branch_roots: 優先度の高い局面を、branch rolloutの起点として上位から選ぶ",
      "処理": [
        "1: 全保存済み局面の優先度を求める",
        "2: 優先度の降順、同点は辞書順で並べる",
        "3: 先頭からcount件を返す"
      ],
      "引数": ["count: 選ぶ起点の最大数。0なら空"],
      "戻り値": ["roots: 起点の一覧。保存数が足りなければ全件"],
      "エラー": [],
      "副作用": ["保存内容は変更しない"]
    } */
    [[nodiscard]] std::vector<BranchRoot> select_branch_roots(std::size_t count) const;

    /* {
      "責務": "size: 保存済み局面の件数を返す",
      "処理": ["1: 保存領域の件数を返す"],
      "引数": [],
      "戻り値": ["size: 保存済み局面数"],
      "エラー": [],
      "副作用": []
    } */
    [[nodiscard]] std::size_t size() const;

  private:
    /* {
      "責務": "enforce_capacity: 件数上限を超えた分だけ、優先度の低い局面を退避する",
      "処理": ["1: 件数が上限以下なら何もしない", "2: 優先度が最も低い局面を1件ずつ削除する。同点は辞書順で先頭の局面"],
      "引数": [],
      "戻り値": [],
      "エラー": [],
      "副作用": ["保存領域から局面を削除する"]
    } */
    void enforce_capacity();

    ArchivePolicy policy_;
    std::map<std::string, ArchiveEntry> entries_;
};

/* {
  "責務": "plan_branch_rollouts: 起点ごとにbranch rollout依頼を作る",
  "処理": [
    "1: depthとbranch_countが1以上か検証する",
    "2: 起点ごとに依頼を1件作る"
  ],
  "引数": [
    "roots: 起点局面の一覧",
    "depth: 起点からの最大手数（1以上）",
    "branch_count: 起点から派生させる対局数（1以上）"
  ],
  "戻り値": ["requests: 起点の順序を保った依頼一覧"],
  "エラー": ["depthまたはbranch_countが0の場合はstd::invalid_argument"],
  "副作用": []
} */
[[nodiscard]] std::vector<BranchRolloutRequest> plan_branch_rollouts(std::span<const BranchRoot> roots,
                                                                     std::size_t depth, std::size_t branch_count);

} /* namespace kadoka::archive */
