#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/tadashi/legality_network.hpp"

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::tadashi {

// Registry 上の識別子。Issue #318 の pure_legality_learning_v1 として固定する。
inline constexpr std::string_view kTadashiRegistryId = "pure_legality_learning_v1";

/*
{
  "責務": { "LegalityMode": "League での合法性の扱いを選ぶ" },
  "値": {
    "RawLegality": "提案を事前に合法手で mask しない。違法手はそのまま返し、League が illegal として記録する",
    "SafeFallback": "違法なら再提案し、予算超過時だけ合法手を返す。fallback は別指標として記録する"
  }
}
*/
enum class LegalityMode : std::uint8_t {
    RawLegality,
    SafeFallback,
};

/*
{
  "責務": { "TadashiEngineConfig": "League 個体の提案方式・予算・乱数を保持する" },
  "フィールド": {
    "mode": "RawLegality か SafeFallback",
    "retry_budget": "SafeFallback の1局面あたりの提案数の上限（既定値 #318。実測後に定義する）",
    "seed": "提案の乱数の種。同じ局面・seed なら同じ手を返す",
    "temperature": "提案の softmax の温度（既定値 #318。正であること）"
  }
}
*/
struct TadashiEngineConfig {
    LegalityMode mode{LegalityMode::RawLegality};
    std::size_t retry_budget{4};
    std::uint64_t seed{1};
    float temperature{1.0f};
};

/*
{
  "責務": { "EngineTelemetry": "raw proposal の記録を保持する。フォールバックで合法率を水増ししない" },
  "フィールド": {
    "searches": "search の呼び出し回数",
    "proposals": "モデルが行った提案の総数",
    "first_proposals": "局面ごとの最初の提案の数（raw proposal legality の分母）",
    "first_proposal_legal": "最初の提案が合法だった数。SafeFallback でのみ判定するため、RawLegality では 0 のまま",
    "illegal_proposals": "SafeFallback で違法と判定された提案の数",
    "fallbacks": "予算内に合法が出ず、合法手を返した局面の数（fallback 件数）"
  }
}
*/
struct EngineTelemetry {
    std::size_t searches{0};
    std::size_t proposals{0};
    std::size_t first_proposals{0};
    std::size_t first_proposal_legal{0};
    std::size_t illegal_proposals{0};
    std::size_t fallbacks{0};
};

/*
{
  "責務": { "TadashiEngine": "学習済みネットワークの提案ヘッドから手を選ぶ League 用の Engine" },
  "処理": [
    "RawLegality: 提案ヘッドの softmax から1手をサンプルし、そのまま返す（合法性は runtime が判定する）",
    "SafeFallback: 環境の合法/違法の bit を使い、予算内で再提案する。予算超過時だけ合法手の先頭を返す"
  ],
  "フィールド": {
    "network_": "学習済みネットワーク（値で保持）",
    "config_": "方式・予算・乱数",
    "telemetry_": "提案の記録"
  },
  "補足": [
    "RawLegality は独自の合法手生成を使わない。SafeFallback の判定も bit だけを使う",
    "探索の node 上限と時間上限は使わない。提案数は retry_budget で決まる"
  ]
}
*/
class TadashiEngine final : public Engine {
  public:
    /*
    {
      "責務": { "TadashiEngine": "学習済みネットワークと設定から Engine を作る" },
      "引数": { "network": "学習済みネットワーク", "config": "方式・予算・乱数" },
      "エラー": { "std::invalid_argument": "retry_budget が 0、または温度が 0 以下" }
    }
    */
    TadashiEngine(LegalityNetwork network, TadashiEngineConfig config);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_legality_learning_v1" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "設定の方式で1手を提案して返す" },
      "処理": [
        "局面から決まる乱数で提案ヘッドの softmax からサンプルする",
        "RawLegality は1回の提案を返す。SafeFallback は合法が出るまで retry_budget 回まで再提案する",
        "SafeFallback で予算内に合法が出ない時は、合法手の先頭を返し fallback を記録する"
      ],
      "引数": { "position": "探索対象の局面", "limits": "使わない（提案数は retry_budget で決まる）" },
      "戻り値": { "result": "best_move が提案手。nodes は提案数。info は方式と結果" },
      "副作用": { "telemetry_": "提案と判定の記録が増える" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;
    using Engine::search;

    /*
    {
      "責務": { "telemetry": "提案の記録を読み取り専用で返す" },
      "戻り値": { "telemetry": "記録の参照" }
    }
    */
    [[nodiscard]] const EngineTelemetry& telemetry() const noexcept;

  private:
    LegalityNetwork network_;
    TadashiEngineConfig config_;
    EngineTelemetry telemetry_{};
};

/*
{
  "責務": { "make_tadashi_participant": "設定とネットワークの指紋から ParticipantRegistry の個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 experimental・層 raw にする",
    "方式・予算・seed・温度・ネットワークの指紋を hash に入れ、個体 ID を作る"
  ],
  "引数": { "config": "個体の設定", "network_fingerprint": "チェックポイント本文の指紋（16進）" },
  "戻り値": { "participant": "ID を設定した個体" }
}
*/
[[nodiscard]] best::Participant make_tadashi_participant(const TadashiEngineConfig& config,
                                                         const std::string& network_fingerprint);

/*
{
  "責務": { "register_tadashi_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の Registry", "config": "個体の設定", "network_fingerprint": "チェックポイントの指紋" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_tadashi_participant(best::ParticipantRegistry& registry, const TadashiEngineConfig& config,
                                               const std::string& network_fingerprint);

/*
{
  "責務": { "fingerprint": "テキストの FNV-1a 64bit の指紋を16進で返す（再現性のための識別子。暗号用途ではない）" },
  "引数": { "text": "指紋を取る本文" },
  "戻り値": { "hex": "16進16桁の文字列" }
}
*/
[[nodiscard]] std::string fingerprint(const std::string& text);

/*
{
  "責務": { "OfficialManifest": "公式AI『タダシサノウタ』の宣言。入力・報酬・禁止事項を機械可読にまとめる" },
  "フィールド": {
    "id": "公式の識別子",
    "display_name": "表示名",
    "author": "作者表記（Tomiya）",
    "issue": "Issue 番号",
    "allowed_inputs": "モデルへの入力として許すもの（盤面・持ち駒・手番の観測のみ）",
    "forbidden_inputs": "モデルへ入れない情報（ルール記述、合法手の列、違法理由、勝敗、評価値など）",
    "reward": "学習の報酬（合法 +1、違法 -1 のみ）"
  }
}
*/
struct OfficialManifest {
    std::string id;
    std::string display_name;
    std::string author;
    std::string issue;
    std::vector<std::string> allowed_inputs;
    std::vector<std::string> forbidden_inputs;
    std::string reward;
};

/*
{
  "責務": { "tadashi_official_manifest": "公式AI『タダシサノウタ』の宣言を返す" },
  "戻り値": { "manifest": "宣言の参照（静的な値）" }
}
*/
[[nodiscard]] const OfficialManifest& tadashi_official_manifest();

} // namespace kadoka::shogi::tadashi
