#pragma once

#include "kadoka/engine.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::hitomodoki {

/*
{
  "責務": { "HitomodokiConfig": "ヒトモドキの履歴文脈と手の採点に使う設定を保持する" },
  "フィールド": {
    "context_length": "直近何局面まで文脈として読むか。0 は現在局面のみ（position-only A/B の基準、#315）",
    "decay": "古い着手ほど重みを減らす係数。(0, 1] の範囲（#315 暫定値）",
    "repeat_penalty_cp": "文脈窓の中に既出の局面へ戻る手へ課す減点（cp、#315 暫定値）",
    "trend_weight_percent": "文脈の評価推移を局面評価へ加える割合（百分率、#315 暫定値）"
  },
  "補足": [
    "本版は学習を含まない。数値は #315 の完了条件（学習・調整）が入るまでの暫定値である",
    "学習で決める予定の数値は、リーグ対局の結果から手動で更新する入口を別途作るまで、既定値のまま使う"
  ]
}
*/
struct HitomodokiConfig {
    std::size_t context_length{8};
    double decay{0.5};
    std::int32_t repeat_penalty_cp{300};
    std::int32_t trend_weight_percent{20};
};

/*
{
  "責務": { "SequenceToken": "1 手の因果的な記録（手番、材料の増減、既出局面への回帰）を保持する" },
  "フィールド": {
    "mover": "この手を指した側",
    "gain_cp": "この手による手番側の材料差の増減（手番側視点、cp）。捕獲や成りで変わる",
    "returns_to_seen": "着手後の局面が、この手より前の履歴に既にあったかどうか"
  },
  "補足": ["token i は history[i] から history[i + 1] への手だけを使う。未来の局面は参照しない"]
}
*/
struct SequenceToken {
    Color mover{Color::Black};
    std::int32_t gain_cp{0};
    bool returns_to_seen{false};
};

/*
{
  "責務": { "HitomodokiArm": "根の 1 手について、採点の内訳（静的評価、既出回帰の減点、最終点）を保持する" },
  "フィールド": {
    "move": "根の合法手",
    "static_cp": "着手後の局面の固定評価（根視点、cp）",
    "repeated": "着手後の局面が文脈窓の中に既出だったかどうか",
    "score_cp": "減点後の採点（根視点、cp）"
  }
}
*/
struct HitomodokiArm {
    Move move{};
    std::int32_t static_cp{0};
    bool repeated{false};
    std::int32_t score_cp{0};
};

/*
{
  "責務": { "HitomodokiDecision": "1 回の判断の結果と、Policy・Value の内訳を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "value_cp": "根局面の Value（根視点、cp）。固定評価に文脈の評価推移を加えた値",
    "trend_cp": "文脈窓の評価推移（根視点、cp）。窓が空なら 0",
    "arms": "根の合法手ごとの採点。合法手の列挙順と一致する",
    "stop": "停止理由（none・terminal・no_legal_moves のいずれか）"
  }
}
*/
struct HitomodokiDecision {
    SearchResult result{};
    std::int32_t value_cp{0};
    double trend_cp{0.0};
    std::vector<HitomodokiArm> arms;
    std::string stop;
};

/*
{
  "責務": { "tokenize_history": "履歴の連続する局面から因果的な手の記録の列を作る" },
  "処理": [
    "i 番目の token は history[i] から history[i + 1] への 1 手だけで作る",
    "材料差は Core の MaterialEvaluator の手番側視点の差で求める",
    "既出判定は history[0..i] に同じ局面（手数を除く）があるかで求める"
  ],
  "引数": { "history": "初期局面から現在局面までの局面列。空または 1 局面なら token は作らない" },
  "戻り値": { "tokens": "長さ history.size() - 1 以下の token 列。時系列順" },
  "副作用": { "なし": "履歴は変更しない" },
  "補足": ["prefix の token 列は、全体の token 列の先頭と一致する（未来情報を使わない性質の試験に使う）"]
}
*/
[[nodiscard]] std::vector<SequenceToken> tokenize_history(std::span<const Position> history);

/*
{
  "責務": { "sequence_trend_cp": "直近の token 列から、根の手番視点の評価推移を指数減衰の重みで平均する" },
  "処理": [
    "末尾から context_length 個の token を取り、新しいものほど重みが大きい（重みは decay の累乗）",
    "根側の手は +、相手側の手は - の符号で gain_cp を重み付けして足す",
    "重みの和で割る。token が無ければ 0"
  ],
  "引数": {
    "tokens": "時系列順の token 列",
    "config": "文脈窓と減衰の設定",
    "root": "根局面の手番"
  },
  "戻り値": { "trend_cp": "根視点の評価推移（cp）" },
  "副作用": { "なし": "token 列は変更しない" },
  "エラー": { "std::invalid_argument": "decay が (0, 1] の範囲外" }
}
*/
[[nodiscard]] double sequence_trend_cp(const std::vector<SequenceToken>& tokens, const HitomodokiConfig& config,
                                       Color root);

/*
{
  "責務": { "decide_hitomodoki": "履歴を因果的に読み、根の合法手を採点して最善手を決める判断本体" },
  "処理": [
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "合法手は Core の generate_legal_moves だけを使う",
    "各手の着手後の局面を、根視点の固定評価で採点する",
    "文脈窓（末尾 context_length 局面）に既出の局面へ戻る手には repeat_penalty_cp を課す",
    "Value は根局面の固定評価に、文脈の評価推移を trend_weight_percent で加えた値",
    "採点が最大の手を返す。同点は列挙順で先頭の手"
  ],
  "引数": {
    "history": "実対局の局面履歴。末尾が探索対象の局面",
    "config": "文脈窓・減衰・減点・推移の設定"
  },
  "戻り値": { "decision": "手、Value、内訳、停止理由" },
  "副作用": { "なし": "履歴と局面は変更しない。乱数を使わないため同じ入力は同じ結果になる" },
  "エラー": { "std::invalid_argument": "履歴が空、decay が (0, 1] の範囲外、または trend_weight_percent が負" }
}
*/
[[nodiscard]] HitomodokiDecision decide_hitomodoki(std::span<const Position> history, const HitomodokiConfig& config);

/*
{
  "責務": { "HitomodokiLeagueRecord": "リーグ対局で試した 1 つの設定と、その得点を保持する（手動調整の入力、#315）" },
  "フィールド": {
    "config": "試した設定",
    "points": "得点。勝ち 1、引き分け 0.5、負け 0 の合計",
    "games": "対局数"
  },
  "補足": ["自動では読まれない。select_config_from_league を人が呼んだときだけ使う"]
}
*/
struct HitomodokiLeagueRecord {
    HitomodokiConfig config{};
    double points{0.0};
    std::uint32_t games{0};
};

/*
{
  "責務": { "select_config_from_league": "リーグ対局の得点から、現在の設定より勝率の高い設定を手動で選ぶ" },
  "処理": [
    "対局数が min_games 以上の記録だけを候補にする",
    "候補の得点率（points / games）が最大の設定を探す",
    "現在の設定の得点率より高い候補が無ければ、現在の設定をそのまま返す",
    "同点の候補は先頭のものを選ぶ"
  ],
  "引数": {
    "current": "今使っている設定",
    "records": "リーグ対局で試した設定の記録",
    "min_games": "候補にするために必要な最少の対局数（1 以上）"
  },
  "戻り値": { "selected": "選ばれた設定。変わらなければ current と同じ" },
  "副作用": { "なし": "current や記録は変更しない。エンジンからは呼ばれず、自動では設定を変えない" },
  "エラー": {
    "std::invalid_argument": "min_games が 0、記録の得点が負または対局数を超える、または current の設定が不正"
  }
}
*/
[[nodiscard]] HitomodokiConfig select_config_from_league(const HitomodokiConfig& current,
                                                         std::span<const HitomodokiLeagueRecord> records,
                                                         std::uint32_t min_games);

/*
{
  "責務": { "HitomodokiEngine": "履歴を因果的に読んで手を選ぶ名前付きの Engine（ヒトモドキ、#315）" },
  "処理": [
    "履歴つきの探索要求は decide_hitomodoki に渡す",
    "履歴なしの探索は、現在局面だけを履歴とみなす（現在局面のみの退化）"
  ],
  "フィールド": { "config_": "文脈と採点の設定" },
  "補足": [
    "本版は学習を含まない。Transformer・事前学習・リーグ調整は #315 の未完了項目",
    "木を作らず node_limit と time_limit は使わない。depth_limit も使わない"
  ]
}
*/
class HitomodokiEngine final : public Engine {
  public:
    /*
    {
      "責務": { "HitomodokiEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "文脈と採点の設定。既定値は #315 の暫定値" },
      "エラー": { "std::invalid_argument": "decay が (0, 1] の範囲外、または trend_weight_percent が負" }
    }
    */
    explicit HitomodokiEngine(HitomodokiConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "hitomodoki" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。現在局面だけを履歴とみなす" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限（使わない）" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴を読むため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

  private:
    HitomodokiConfig config_;
};

} // namespace kadoka::shogi::hitomodoki
