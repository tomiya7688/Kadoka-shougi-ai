#pragma once

/* {"責務": "誰かのメモ帳（#441）の局面アーカイブの内部契約を提供する。粗い鍵（CoarseCellKey）と完全な履歴鍵（ExactHistoryKey）を分け、代表（CellRecord）を cell ごとに Pareto 基準で保つ純粋な記録構造と、seed 付きの再訪選択を持つ", "依存": []} */

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::memo {

/* {"責務": "RecordSource: 代表の由来を表す。自己生成と外部seedは別の分割に保存し、結果を混ぜない", "値": {"SelfGenerated": "誰かのメモ帳自身が探索して得た記録", "ExternalSeed": "他AIの棋譜などから取り込んだ記録（seed archive）"}} */
enum class RecordSource {
    SelfGenerated,
    ExternalSeed,
};

/* {"責務": "Outcome: 代表の終局結果を表す。Pareto 比較では価値（outcomeValue）の大きい方を良いとする", "値": {"Win": "勝ち（価値 2）", "Draw": "引き分け（価値 1）", "Unknown": "未終局または未確定（価値 0）", "Loss": "負け（価値 -1）"}} */
enum class Outcome {
    Win,
    Draw,
    Unknown,
    Loss,
};

/* {"責務": "outcomeValue: Outcome を Pareto 比較用の整数の価値に変換する", "引数": {"outcome": "終局結果"}, "戻り値": "Win=2, Draw=1, Unknown=0, Loss=-1 の価値", "副作用": "なし"} */
int outcomeValue(Outcome outcome);

/* {"責務": "CoarseCellKey: 盤面の粗い特徴から作る cell の鍵。同一性や勝敗の証明には使わない", "フィールド": {"abstraction_version": "抽象化の版。版が違う鍵は比較しない（coverage を版ごとに比べるため）", "features": "固定順の粗い特徴列（駒配置の分類、玉位置の区域、持駒の有無などの具体的な定義は #441 で未確定のため、呼び出し側が与える）"}, "補足": "features は衝突の確認のため必ず完全な列として保存する。ハッシュだけでは同一判定をしない"} */
struct CoarseCellKey {
    std::uint32_t abstraction_version = 0;
    std::vector<std::uint32_t> features{};
};

/* {"責務": "sameCoarseCell: 2つの粗い鍵が版と特徴列の全てで一致するかを判定する（ハッシュの一致では判定しない）", "引数": {"lhs": "比較する鍵", "rhs": "比較する鍵"}, "戻り値": "版と特徴列が全て一致すれば true", "副作用": "なし"} */
bool sameCoarseCell(const CoarseCellKey& lhs, const CoarseCellKey& rhs);

/* {"責務": "ExactHistoryKey: 完全な局面と全着手列の同一性を表す鍵。千日手や履歴依存の判定を区別するため盤面だけの鍵にしない", "フィールド": {"identity": "既存の経路履歴（FullMovePathHistory の identity）に相当する文字列。空は不正（#217 の履歴契約が確定するまでの仮の表現）"}} */
struct ExactHistoryKey {
    std::string identity{};
};

/* {"責務": "CellRecord: archive の代表1件。到達経路、訪問、再訪の成否、新規性、費用、由来を保持する", "フィールド": {"coarse_key": "粗い鍵", "exact_history_key": "完全な履歴鍵", "trajectory": "到達経路（USI 形式の着手列）", "parent": "親 cell の粗い鍵のハッシュ（起点なら空）", "visits": "訪問回数", "novelty": "新規性（0 以上の有限値）", "return_attempts": "再訪の試行回数", "return_success": "再訪の成功回数（return_success <= return_attempts）", "cost": "再訪の費用（0 以上の有限値）", "outcome": "終局結果", "opponent_policy_version": "探索時の相手方策の版", "frontier_count": "未試行の応答（フロンティア）の数", "source": "由来（自己生成 / 外部seed）", "provenance": "出典と生成方法の記録（空は不正）"}} */
struct CellRecord {
    CoarseCellKey coarse_key{};
    ExactHistoryKey exact_history_key{};
    std::vector<std::string> trajectory{};
    std::optional<std::uint64_t> parent{};
    std::uint64_t visits = 0;
    double novelty = 0.0;
    std::uint64_t return_attempts = 0;
    std::uint64_t return_success = 0;
    double cost = 0.0;
    Outcome outcome = Outcome::Unknown;
    std::uint32_t opponent_policy_version = 0;
    std::uint32_t frontier_count = 0;
    RecordSource source = RecordSource::SelfGenerated;
    std::string provenance{};
};

/* {"責務": "ArchiveOptions: archive の容量と鍵のハッシュ関数を保持する", "フィールド": {"capacity_per_cell": "1 cell に保持する代表の上限（1 以上、既定 4）。理由: 費用・成果・新規性が互いに支配されない代表を数件残し、相手依存の経路を1件に潰さないため（#441 の複数代表の Pareto 保持）", "max_cells": "source ごとの cell の上限（1 以上、既定 1024）。理由: 無制限の成長を防ぐガード。実際の容量予算は容量管理の検証（#441、永続化形式は #498）で決めるまで、この既定値を根拠に性能を主張しない", "hash_fn": "粗い鍵のハッシュ関数。未指定なら内部の FNV-1a。衝突の試験に差し替える（#441）", "evict_when_full": "cell 数が上限の時、再訪価値が新しい代表より低い cell を退避するか（既定 false）。起点（着手列が空）の cell は退避しない"}} */
struct ArchiveOptions {
    std::size_t capacity_per_cell = 4;
    std::size_t max_cells = 1024;
    std::function<std::uint64_t(const CoarseCellKey&)> hash_fn{};
    bool evict_when_full = false;
};

/* {"責務": "InsertStatus: 代表の挿入結果を表す", "値": {"Added": "新しい cell または空きのある cell に追加した", "Replaced": "Pareto 基準で劣る代表を置き換えた", "RejectedDominated": "既存の代表に劣るため保存しなかった", "RejectedCapacity": "cell 数の上限に達したため新規 cell を作れなかった"}} */
enum class InsertStatus {
    Added,
    Replaced,
    RejectedDominated,
    RejectedCapacity,
};

/* {"責務": "archive: 由来ごとに分けた局面アーカイブ。cell ごとに代表を Pareto 基準で保ち、seed 付きで再訪する代表を選ぶ", "不変条件": ["粗い鍵のハッシュが衝突しても、版と特徴列が一致しない代表は同じ cell にしない", "同じ cell の代表どうしは互いに支配されない（Pareto 基準）", "代表の数は cell ごとに capacity_per_cell 以下、cell 数は source ごとに max_cells 以下"]} */
class Archive {
  public:
    /* {"責務": "Archive: 容量と鍵のハッシュ関数を設定して空の archive を作る", "引数": {"options": "容量とハッシュ関数の設定"}, "戻り値": "なし（コンストラクタ）", "エラー": "capacity_per_cell または max_cells が 0 の時は std::invalid_argument を投げる", "副作用": "なし"} */
    explicit Archive(ArchiveOptions options);

    /* {"責務": "insert: 代表1件を由来ごとの分割へ挿入し、Pareto 基準で保つか否かを決める", "引数": {"record": "挿入する代表"}, "戻り値": "挿入結果（InsertStatus）", "エラー": "不正な record（空の identity・provenance、負または非有限の novelty・cost、return_success > return_attempts）は std::invalid_argument を投げる", "副作用": "archive の内容を変更する。粗い鍵の衝突を collisionCount へ数える"} */
    InsertStatus insert(const CellRecord& record);

    /* {"責務": "recordReturn: 指定した代表の再訪の試行と成否を記録する。相手応手で失敗した再訪も試行として数える", "引数": {"source": "由来", "coarse_key": "cell の粗い鍵", "exact_history_key": "代表の完全な履歴鍵", "success": "再訪が成功したか"}, "戻り値": "代表が見つかって記録できたなら true、見つからなければ false", "副作用": "return_attempts と（成功なら）return_success を1増やす"} */
    bool recordReturn(RecordSource source, const CoarseCellKey& coarse_key, const ExactHistoryKey& exact_history_key,
                      bool success);

    /* {"責務": "recordVisit: 指定した代表が探索のために選ばれたことを記録する（訪問回数を1増やす）", "引数": {"source": "由来", "coarse_key": "cell の粗い鍵", "exact_history_key": "代表の完全な履歴鍵"}, "戻り値": "代表が見つかって記録できたなら true、見つからなければ false", "副作用": "visits を1増やす"} */
    bool recordVisit(RecordSource source, const CoarseCellKey& coarse_key, const ExactHistoryKey& exact_history_key);

    /* {"責務": "selectRevisit: 指定した由来の代表から、未試行のフロンティアが多く訪問の少ない代表を seed 付きの重み抽選で1件選ぶ", "引数": {"source": "選択する由来（他方の由来は対象外）", "seed": "抽選の seed（同じ seed と同じ archive なら同じ結果）"}, "戻り値": "選んだ代表。対象が無ければ空", "副作用": "なし"} */
    std::optional<CellRecord> selectRevisit(RecordSource source, std::uint64_t seed) const;

    /* {"責務": "representatives: 指定した cell の代表一覧を取得する（試験と監視用）", "引数": {"source": "由来", "coarse_key": "粗い鍵"}, "戻り値": "代表の複製の一覧（cell が無ければ空）", "副作用": "なし"} */
    std::vector<CellRecord> representatives(RecordSource source, const CoarseCellKey& coarse_key) const;

    /* {"責務": "recordFrontier: 指定した代表の未試行の応答数（frontier_count）を更新する", "引数": {"source": "由来", "coarse_key": "粗い鍵", "exact_history_key": "完全な履歴鍵", "frontier_count": "未試行の応答数"}, "戻り値": "代表があれば true", "副作用": "frontier_count を置き換える"} */
    bool recordFrontier(RecordSource source, const CoarseCellKey& coarse_key, const ExactHistoryKey& exact_history_key,
                        std::uint32_t frontier_count);

    /* {"責務": "allRecords: 指定した由来の全代表を決まった順（ハッシュ順、追加順）で返す（選択・保存・監視用）", "引数": {"source": "由来"}, "戻り値": "代表の複製の一覧", "副作用": "なし"} */
    std::vector<CellRecord> allRecords(RecordSource source) const;

    /* {"責務": "evictionCount: 容量のために退避した cell の数を返す", "引数": {}, "戻り値": "退避した cell 数", "副作用": "なし"} */
    std::uint64_t evictionCount() const;

    /* {"責務": "setEvictWhenFull: 上限に達した時の退避の有無を切り替える（checkpoint の読込後に設定を戻す）", "引数": {"evict": "退避するか"}, "戻り値": "なし", "副作用": "設定を変更する"} */
    void setEvictWhenFull(bool evict);

    /* {"責務": "cellCount: 指定した由来の cell 数を返す", "引数": {"source": "由来"}, "戻り値": "cell 数", "副作用": "なし"} */
    std::size_t cellCount(RecordSource source) const;

    /* {"責務": "collisionCount: 粗い鍵のハッシュが同じで版または特徴列が違う挿入の回数を返す（抽象化の退化の監視用）", "引数": {}, "戻り値": "衝突の回数", "副作用": "なし"} */
    std::uint64_t collisionCount() const;

  private:
    using BucketKey = std::pair<int, std::uint64_t>;

    /* {"責務": "hashOf: 粗い鍵のハッシュを返す（hash_fn が未指定なら FNV-1a）", "引数": {"key": "粗い鍵"}, "戻り値": "64 bit のハッシュ値", "副作用": "なし"} */
    std::uint64_t hashOf(const CoarseCellKey& key) const;

    /* {"責務": "findRepresentative: 由来・粗い鍵・完全な履歴鍵が一致する代表を探す（更新用）", "引数": {"source": "由来", "coarse_key": "粗い鍵", "exact_history_key": "完全な履歴鍵"}, "戻り値": "見つかった代表への参照。無ければ nullptr", "副作用": "なし"} */
    CellRecord* findRepresentative(RecordSource source, const CoarseCellKey& coarse_key,
                                   const ExactHistoryKey& exact_history_key);

    /* {"責務": "evictFor: 再訪価値 (frontier+1)/(visits+1) が候補より低い cell を1つ退避する。同じ価値なら再生成費用の小さい cell を先に退避し、起点の cell は残す", "引数": {"record": "入れようとする代表"}, "戻り値": "退避できたら true", "副作用": "cell を削除し cell 数と退避回数を更新する"} */
    bool evictFor(const CellRecord& record);

    ArchiveOptions options_{};
    std::uint64_t evictions_ = 0;
    std::map<BucketKey, std::vector<std::vector<CellRecord>>> cells_{};
    std::size_t cell_counts_[2] = {0, 0};
    std::uint64_t collisions_ = 0;
};

/* {"責務": "RevisitCycleReport: 1回の再訪循環の結果を表す", "フィールド": {"selected": "archive から代表を選べたか（空の archive なら false）", "replay_verified": "復元と照合（局面・履歴・手番）に成功したか", "inserted": "探索で得た候補の挿入結果（候補が無い、または復元に失敗した時は空）", "selected_record": "選ばれた代表の複製（選ばれなければ空）"}} */
struct RevisitCycleReport {
    bool selected = false;
    bool replay_verified = false;
    std::optional<InsertStatus> inserted{};
    std::optional<CellRecord> selected_record{};
};

/* {"責務": "runRevisitCycle: archive から再訪する代表を選び、訓練時の復元と探索を行い、結果を archive へ戻す1回の循環（select→replay→explore→update）を実行する。実戦では呼ばない", "引数": {"archive": "更新する archive", "source": "選択する由来", "seed": "選択の seed", "replay": "代表の局面・履歴・手番を復元して照合する関数。成功なら true（訓練専用。対局中には呼ばない）", "explore": "復元した代表から未踏の応答を探索し、新しい候補を返す関数。候補が無ければ空（探索の予算と seed は #217 の契約が決まるまで呼び出し側が閉じ込める）"}, "戻り値": "循環の報告", "エラー": "explore が返した候補の由来が source と違う時は std::invalid_argument を投げる", "副作用": "visits と再訪の試行・成否を記録し、候補があれば archive へ挿入する"} */
RevisitCycleReport runRevisitCycle(Archive& archive, RecordSource source, std::uint64_t seed,
                                   const std::function<bool(const CellRecord&)>& replay,
                                   const std::function<std::optional<CellRecord>(const CellRecord&)>& explore);

} // namespace kadoka::memo
