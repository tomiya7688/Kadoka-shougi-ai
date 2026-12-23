#pragma once

#include "kadoka/dataset/dataset_splitter.hpp"
#include "kadoka/mining/mistake_collector.hpp"
#include "kadoka/training/bad_move_label.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::training {

// {
//   責務: [BadMoveTeacherRecord: 対局記録の1局面分の観測を表す。悪手ラベル生成と後続評価の突き合わせに使う],
//   フィールド: [game_id: 対局の識別子] [ply: 手数] [eval_before_cp: 着手前の評価値（手番側の向きでcp）]
//              [eval_after_cp: 着手後の評価値（同じ向き）] [material_loss: 駒損量] [king_safety_drop_cp: 玉の安全度の低下量（cp）]
//              [confidence: 悪手候補の入力の信頼度（0以上1以下）] [provenance: 入力の由来]
//              [observed_collapse: 後続評価で崩壊したか（未観測は nullopt。未観測は負例にも不一致にも使わない）]
//              [observed_confidence: 後続評価の信頼度（0以上1以下。observed_collapse が有る時だけ使う）],
//   補足: [(game_id, ply) は一意でなければならない]
// }
struct BadMoveTeacherRecord {
    std::string game_id;
    std::uint64_t ply = 0;
    double eval_before_cp = 0.0;
    double eval_after_cp = 0.0;
    double material_loss = 0.0;
    double king_safety_drop_cp = 0.0;
    double confidence = 0.0;
    std::string provenance;
    std::optional<bool> observed_collapse;
    double observed_confidence = 0.0;
};

// {
//   責務: [BadMoveTeacherConfig: 教師データ生成の閾値・分割・不一致収集・出所の設定を保持する],
//   フィールド: [thresholds: 悪手候補の閾値（既定値は BadMoveThresholds に従う）]
//              [mistake_thresholds: 不一致の収集と優先度の閾値（既定値は MistakeThresholds に従う）]
//              [ratios: 学習・検証・テストへの分割比率] [seed: 分割の乱数初期値（既定 198 は本Issue番号。再現用の固定値）]
//              [dataset_id: 出所に記録するデータセットID（空不可）] [dataset_revision: 出所に記録するデータセットの版（空不可）],
//   補足: [分割の既定比率は SplitRatios の 0.8 / 0.1 / 0.1 に従う]
// }
struct BadMoveTeacherConfig {
    BadMoveThresholds thresholds{};
    mining::MistakeThresholds mistake_thresholds{};
    kadoka::dataset::SplitRatios ratios{};
    std::uint64_t seed = 198;
    std::string dataset_id = "katai_bad_move_teacher_v1";
    std::string dataset_revision = "v1";
};

// {
//   責務: [BadMoveTeacherRow: 悪手候補1件の教師行を表す（学習の目標 badness は深刻度）],
//   フィールド: [game_id: 対局の識別子] [ply: 手数] [split: 所属する分割（学習・検証・テスト）]
//              [target_badness: 教師の badness（深刻度。0以上1未満）] [reasons: 候補になった条件の集合]
//              [confidence: 入力の信頼度] [provenance: 入力の由来],
//   補足: [候補にならなかった局面は行にしない（負例にしない）]
// }
struct BadMoveTeacherRow {
    std::string game_id;
    std::uint64_t ply = 0;
    kadoka::dataset::SplitName split = kadoka::dataset::SplitName::training;
    double target_badness = 0.0;
    std::vector<std::string> reasons;
    double confidence = 0.0;
    std::string provenance;
};

// {
//   責務: [BadMoveTeacherSet: 教師データ生成の結果を表す],
//   フィールド: [rows: 悪手候補の教師行（入力順）] [unlabeled_count: 候補にならず教師を作らなかった局面数（負例ではない）]
//              [hard_mining: 不一致（false negative / false positive）の収集結果] [split: 対局単位の分割結果]
// }
struct BadMoveTeacherSet {
    std::vector<BadMoveTeacherRow> rows;
    std::size_t unlabeled_count = 0;
    mining::CollectionResult hard_mining;
    kadoka::dataset::SplitResult split;
};

// {
//   責務: [build_bad_move_teacher: 対局記録から悪手の教師データ（候補の教師行・対局単位の分割・不一致の収集）を作る],
//   処理: [1: 設定の出所IDと対局IDを検査し、(game_id, ply) の重複を拒否する]
//        [2: 各記録を悪手候補の入力にして generate_bad_move_labels で候補を作る]
//        [3: 候補になった記録だけを教師行にし、深刻度を target_badness とする]
//        [4: 全記録を対局単位で split_by_game により分割し、各行へ割り当てる]
//        [5: 後続評価の観測がある記録について、候補を「危険」・非候補を「安全」として collect_mistakes で不一致を収集する],
//   引数: [records: 対局記録の局面一覧] [config: 教師データ生成の設定],
//   戻り値: [set: 教師行・件数・不一致の収集結果・分割結果],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 出所IDや対局IDが空、(game_id, ply) が重複、信頼度や観測値が不正、または閾値・比率・不一致閾値が範囲外の場合]
// }
BadMoveTeacherSet build_bad_move_teacher(std::span<const BadMoveTeacherRecord> records,
                                         const BadMoveTeacherConfig& config);

} // namespace kadoka::shogi::training
