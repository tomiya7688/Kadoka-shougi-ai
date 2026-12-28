#pragma once

/*
{
  "責務": "案山子のユキナのCNN枝とGNN枝を升単位で融合するゲート、FusionGain、BranchDisagreementの記録を提供する",
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "学習・推論のフレームワークには依存しない。CNN枝とGNN枝の射影済みの特徴を入力とする",
    "Policy/WDLと推論はnetwork.hpp。Rin GraphSchema（#403）への接続は未接続（#404）"
  ]
}
*/

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace kadoka::yukina_fusion {

/*
{
  "責務": { "kPureCnnGnnFusionV1": "Pure #317の比較参加者 pure_cnn_gnn_fusion_v1 の識別子" },
  "補足": ["識別子の値は#317の本文どおり。Registry登録はreport.hpp（#404）"]
}
*/
inline constexpr std::string_view kPureCnnGnnFusionV1 = "pure_cnn_gnn_fusion_v1";

/*
{
  "責務": { "kPureSquareGatedFusionV1": "Pure #317の比較参加者 pure_square_gated_fusion_v1 の識別子" },
  "補足": ["識別子の値は#317の本文どおり。Registry登録はreport.hpp（#404）"]
}
*/
inline constexpr std::string_view kPureSquareGatedFusionV1 = "pure_square_gated_fusion_v1";

/*
{
  "責務": { "kPureDualBranchPolicyValueV1": "Pure #317の比較参加者 pure_dual_branch_policy_value_v1 の識別子" },
  "補足": ["識別子の値は#317の本文どおり。推論の切り替えはreport.hppのparticipant_requestが持つ（#404）"]
}
*/
inline constexpr std::string_view kPureDualBranchPolicyValueV1 = "pure_dual_branch_policy_value_v1";

/*
{
  "責務": { "kPureCnnGnnGuidedSearchV1": "Pure #317の比較参加者 pure_cnn_gnn_guided_search_v1 の識別子" },
  "補足": ["識別子の値は#317の本文どおり。探索はnetwork.hppの1手先読み（#404）"]
}
*/
inline constexpr std::string_view kPureCnnGnnGuidedSearchV1 = "pure_cnn_gnn_guided_search_v1";

/*
{
  "責務": { "kYukinaCnnOnlyV1": "アブレーション参加者 yukina_cnn_only_v1 の識別子（CNN単独枝）" }
}
*/
inline constexpr std::string_view kYukinaCnnOnlyV1 = "yukina_cnn_only_v1";

/*
{
  "責務": { "kYukinaGnnOnlyV1": "アブレーション参加者 yukina_gnn_only_v1 の識別子（GNN単独枝）" }
}
*/
inline constexpr std::string_view kYukinaGnnOnlyV1 = "yukina_gnn_only_v1";

/*
{
  "責務": { "kYukinaFusionV1": "アブレーション参加者 yukina_fusion_v1 の識別子（融合）" }
}
*/
inline constexpr std::string_view kYukinaFusionV1 = "yukina_fusion_v1";

/*
{
  "責務": "参加者識別子が#317で定義された案山子のユキナの比較参加者（Pure・アブレーション）のいずれかかを判定する",
  "処理": ["定義済み7件の識別子と完全一致するかを調べる"],
  "引数": { "participant_id": "判定する参加者識別子" },
  "戻り値": { "known": "定義済みならtrue" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["大文字小文字と前後の空白は区別する（別名は受け付けない）"]
}
*/
[[nodiscard]] bool is_known_yukina_participant(std::string_view participant_id) noexcept;

/*
{
  "責務": { "kSquareCount": "将棋盤の升数（9x9）。CNN枝とGNN枝の升の並びを揃える基準" },
  "補足": ["升の並びは0から80の升ID順で、各升の特徴は連続した領域に行優先で置く"]
}
*/
inline constexpr std::size_t kSquareCount = 81;

/*
{
  "責務": { "kYukinaMCnnChannels": "初期設定Yukina-MのCNN枝のチャンネル数（128ch）。実測前の提案値（#404）" }
}
*/
inline constexpr std::size_t kYukinaMCnnChannels = 128;

/*
{
  "責務": { "kYukinaMGnnDim": "初期設定Yukina-MのGNN枝の埋め込み次元（D=128）。実測前の提案値（#404）" }
}
*/
inline constexpr std::size_t kYukinaMGnnDim = 128;

/*
{
  "責務": { "kYukinaMFusedDim": "初期設定Yukina-Mの融合後の次元（D=192程度）。実測前の提案値（#404）" }
}
*/
inline constexpr std::size_t kYukinaMFusedDim = 192;

/*
{
  "責務": { "SquareGatedFusionOutput": "升ごとの融合結果とゲート値を保持する" },
  "フィールド": {
    "fused": "融合後の特徴。升ID順に、升あたりdim個の値を行優先で並べる（長さ81*dim）",
    "gate": "ゲート値z_s。fusedと同じ配置で、1に近いほどCNN枝の値を使い、0に近いほどGNN枝を使う（長さ81*dim）",
    "square_gate_mean": "升ごとのゲート値の平均（長さ81）。ゲートのheatmapに使う"
  }
}
*/
struct SquareGatedFusionOutput {
    std::vector<double> fused;
    std::vector<double> gate;
    std::vector<double> square_gate_mean;
};

/*
{
  "責務": { "SquareGatedFusion": "同じ升のCNN特徴とGNN特徴をゲートで重み付けして融合する（f_s = z_s * c_s + (1 - z_s) * g_s）" },
  "フィールド": {
    "dim_": "射影後の特徴次元。CNN枝とGNN枝は同じ次元へ射影済みである前提",
    "gate_weight_": "ゲートの重みW。dim行 x 2dim列を行優先で持つ。列はCNN特徴の後にGNN特徴を並べた順",
    "gate_bias_": "ゲートのバイアスb（長さdim）"
  },
  "処理": [
    "コンストラクタで次元と重みの大きさ・有限性を検証する",
    "fuseで升ごとにz_s = sigmoid(W[c_s; g_s] + b)を求める",
    "z_sで両枝を重み付けして融合する"
  ],
  "補足": ["ゲートは次元ごとのベクトルで、升ごとの平均をtelemetryに出す"]
}
*/
class SquareGatedFusion final {
  public:
    /*
    {
      "責務": "SquareGatedFusionを、射影後の次元とゲートの重み・バイアスで構成する",
      "処理": ["次元が1以上か確かめる", "重みの大きさ（dim x 2dim）とバイアスの大きさ（dim）を確かめる", "全ての値が有限か確かめる"],
      "引数": {
        "dim": "射影後の特徴次元（1以上）",
        "gate_weight": "ゲートの重み（dim x 2dim を行優先で並べたもの）",
        "gate_bias": "ゲートのバイアス（長さdim）"
      },
      "副作用": { "内部状態": "重みとバイアスを複製して保持する" },
      "エラー": { "std::invalid_argument": "次元0、大きさの不一致、非有限値のいずれか" }
    }
    */
    SquareGatedFusion(std::size_t dim, std::span<const double> gate_weight, std::span<const double> gate_bias);

    /*
    {
      "責務": "射影済みのCNN特徴とGNN特徴を升ごとにゲート融合する",
      "処理": [
        "両入力の大きさ（81*dim）と有限性を確かめる",
        "升ごとに次元ごとのゲートz_sを求める",
        "z_s * c_s + (1 - z_s) * g_s で融合し、ゲートの升平均を求める"
      ],
      "引数": {
        "cnn": "CNN枝の升特徴（升ID順、升あたりdim個、長さ81*dim）",
        "graph": "GNN枝のSquareNode特徴（同じ配置と長さ）"
      },
      "戻り値": { "output": "融合後の特徴、ゲート値、升ごとのゲート平均" },
      "エラー": { "std::invalid_argument": "入力の大きさが81*dimと違う、または非有限値を含む" }
    }
    */
    [[nodiscard]] SquareGatedFusionOutput fuse(std::span<const double> cnn, std::span<const double> graph) const;

    /*
    {
      "責務": "融合後の特徴の次元を返す",
      "戻り値": { "dim": "射影後の特徴次元" }
    }
    */
    [[nodiscard]] std::size_t dim() const noexcept;

  private:
    std::size_t dim_;
    std::vector<double> gate_weight_;
    std::vector<double> gate_bias_;
};

/*
{
  "責務": { "RatingSet": "FusionGainの計算に使う3つの枠のレーティングを保持する" },
  "フィールド": {
    "yukina": "案山子のユキナ（融合）のレーティング",
    "cnn_only": "CNN単独のレーティング（同予算）",
    "gnn_only": "GNN単独のレーティング（同予算）"
  }
}
*/
struct RatingSet {
    double yukina = 0.0;
    double cnn_only = 0.0;
    double gnn_only = 0.0;
};

/*
{
  "責務": "FusionGainを計算する。融合がCNN単独とGNN単独の良い方をどれだけ上回るかを返す",
  "処理": ["3つの値が有限か確かめる", "CNN単独とGNN単独の大きい方を求める", "融合の値からその大きい方を引く"],
  "引数": { "ratings": "3つの枠のレーティング" },
  "戻り値": { "gain": "FusionGain（正なら融合が単独枝の最良を上回る）" },
  "エラー": { "std::invalid_argument": "いずれかのレーティングが有限でない" },
  "補足": ["同予算での比較が前提。固定時間での比較は呼び出し側で同条件にする"]
}
*/
[[nodiscard]] double fusion_gain(const RatingSet& ratings);

/*
{
  "責務": { "DisagreementRecord": "CNN枝とGNN枝が異なる候補を推した局面を、不一致データの1件として保持する" },
  "フィールド": {
    "position_key": "局面を識別する文字列（SFEN等）",
    "cnn_move": "CNN枝の最善手（USI形式）",
    "gnn_move": "GNN枝の最善手（USI形式）"
  }
}
*/
struct DisagreementRecord {
    std::string position_key;
    std::string cnn_move;
    std::string gnn_move;
};

/*
{
  "責務": "CNN枝とGNN枝の最善手を比べ、不一致なら不一致データの1件を作る",
  "処理": [
    "局面キーが空でないか確かめる",
    "どちらかの枝が候補を持たない（空の手）なら判定しない",
    "両方の手が同じならnulloptを返す",
    "異なる場合は局面と両手を記録する"
  ],
  "引数": {
    "position_key": "局面を識別する文字列",
    "cnn_move": "CNN枝の最善手（空なら候補なし）",
    "gnn_move": "GNN枝の最善手（空なら候補なし）"
  },
  "戻り値": { "record": "不一致なら1件の記録。一致または判定不能ならnullopt" },
  "エラー": { "std::invalid_argument": "局面キーが空" },
  "補足": ["不一致の局面は追加学習・再解析・不確実性の候補に使う（保存先は本関数の対象外）"]
}
*/
[[nodiscard]] std::optional<DisagreementRecord>
make_disagreement_record(const std::string& position_key, const std::string& cnn_move, const std::string& gnn_move);

/*
{
  "責務": "不一致データの集合を、局面キーの重複を除いて保持する（追加学習・再解析の候補の蓄積先）",
  "処理": [
    "add: 局面キーと両手を検証し、同じ局面キーが未登録なら追加する",
    "contains: 局面キーが登録済みかを返す",
    "records: 登録順の不一致データを読み取り専用で返す"
  ],
  "フィールド": {
    "records_": "登録順の不一致データ",
    "keys_": "登録済みの局面キーの集合（重複判定用）"
  },
  "補足": ["保存先（ファイル・DB）は本クラスの対象外（#404）。永続化は呼び出し側が行う", "同じ局面の再登録は無視し、最初の記録を残す"]
}
*/
class DisagreementDataset final {
  public:
    /*
    {
      "責務": "不一致データを1件追加する",
      "処理": ["局面キーが空でないか確かめる", "両手が空でなく、かつ異なるか確かめる", "局面キーが未登録なら登録して追加する"],
      "引数": { "record": "追加する不一致データ" },
      "戻り値": { "added": "新たに追加したらtrue。同じ局面キーが登録済みならfalse" },
      "副作用": { "内部状態": "登録済みの記録と局面キーの集合を更新する" },
      "エラー": { "std::invalid_argument": "局面キーが空、いずれかの手が空、または両手が同じ" }
    }
    */
    bool add(DisagreementRecord record);

    /*
    {
      "責務": "局面キーが登録済みかを返す",
      "引数": { "position_key": "判定する局面キー" },
      "戻り値": { "contained": "登録済みならtrue" }
    }
    */
    [[nodiscard]] bool contains(const std::string& position_key) const;

    /*
    {
      "責務": "登録済みの不一致データの件数を返す",
      "戻り値": { "count": "登録件数" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": "登録済みの不一致データを登録順に読み取り専用で返す",
      "戻り値": { "records": "登録順の不一致データ（参照は次の変更まで有効）" }
    }
    */
    [[nodiscard]] std::span<const DisagreementRecord> records() const noexcept;

  private:
    std::vector<DisagreementRecord> records_;
    std::unordered_set<std::string> keys_;
};

} // namespace kadoka::yukina_fusion
