#pragma once

// {
//   責務: [Strategy I/F（合法手の中から1手を選ぶ部品）と、入力 DecisionRequest・出力 Decision を提供する],
//   依存: [engine（SearchLimits、SearchHistoryView。既存の型をそのまま使う）]
// }

#include "kadoka/engine.hpp"

#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>

namespace kadoka::ai_technique {

/*
{
  "責務": { "GameContext": "対局の単位を表し、reset_game へ渡す" },
  "フィールド": { "game_id": "対局の識別子。学習データの対局単位の分割にも使う" }
}
*/
struct GameContext {
    std::string game_id{};
};

/*
{
  "責務": { "DecisionRequest": "1手の決定に必要な入力（局面、合法手、制限、履歴、乱数の種）をまとめる" },
  "フィールド": {
    "state": "探索対象の局面。寿命は呼び出し側が保証する（借用）",
    "legal_moves": "Game Adapter が生成した合法手の列。空なら decide は呼ばれない",
    "limits": "時間・ノード・深さの制限。既存の SearchLimits をそのまま使う",
    "history": "履歴の読み取り専用ビュー。履歴を使わない手法は無視してよい",
    "seed": "乱数の種。同じ入力と種で同じ結果を返す（再現性）"
  },
  "補足": ["参照メンバを持つため、代入はできない"]
}
*/
template <typename State, typename Move> struct DecisionRequest {
    const State& state;
    std::span<const Move> legal_moves{};
    kadoka::shogi::SearchLimits limits{};
    kadoka::shogi::SearchHistoryView history{};
    std::uint64_t seed{0};
};

/*
{
  "責務": { "Decision": "Strategy が返す1手の決定と、その診断情報を表す" },
  "フィールド": {
    "move": "選んだ手。必ず legal_moves の要素である（違う場合は decide が例外にする）",
    "score": "手の評価。単位は手法ごとに異なるため比較には使わない（#208 仮: センチポーン相当の整数換算。換算は #208 で定める）",
    "confidence": "確信度。値があれば [0, 1] の有限値（#208 仮: 範囲は #205 の決定。確定は #212）。値がない手法は empty",
    "nodes": "評価したノード数。推論コストの記録に使う",
    "depth": "到達した深さ。浅い探索では 0 でよい",
    "info": "診断の文字列。UI に出すための短い説明"
  },
  "補足": ["投了、宣言、持将棋の提案などの EngineAction は Strategy から返さない。Adapter が扱う"]
}
*/
template <typename Move> struct Decision {
    Move move{};
    double score{0.0};
    std::optional<double> confidence{};
    std::uint64_t nodes{0};
    unsigned depth{0};
    std::string info{};
};

/*
{
  "責務": { "Strategy": "合法手の中から1手を選ぶ差し替え可能な部品の基底を表す（実行時に差し替える型消去の形）" },
  "処理": [
    "technique_id は手法の識別子（形式: family.technique@version）を返す",
    "decide は合法手が空なら例外にする。空でなければ decide_impl を呼び、結果の手と値を検査して返す",
    "reset_game は対局の開始時に対局単位の状態を初期化する。既定では何もしない",
    "checkpoint_id は Learning で使う checkpoint の識別子を返す。既定は empty（Pure / Reference）"
  ],
  "補足": [
    "Move は == で比較できること。shogi の Move は == を持たないため、StrategyEngine の実装（#208 残り）で扱う",
    "manifest() は Technique Manifest v1（#209）の実装後に追加する（#209）",
    "対局中は checkpoint を固定する。更新は次の checkpoint から効く"
  ]
}
*/
template <typename State, typename Move> class Strategy {
  public:
    using Request = DecisionRequest<State, Move>;
    using Result = Decision<Move>;

    virtual ~Strategy() = default;

    /*
    {
      "責務": { "technique_id": "手法の識別子を返す" },
      "戻り値": { "id": "形式 family.technique@version の文字列" }
    }
    */
    [[nodiscard]] virtual std::string technique_id() const = 0;

    /*
    {
      "責務": { "decide": "与えられた合法手から1手を選ぶ公開の入口" },
      "処理": [
        "legal_moves が空なら std::invalid_argument を投げる",
        "decide_impl で手を選ぶ",
        "選んだ手が legal_moves に無ければ std::invalid_argument を投げる",
        "confidence があれば [0, 1] の有限値であることを確かめる（#208 仮: 範囲は #212 で確定）",
        "score が有限値であることを確かめる"
      ],
      "引数": { "request": "局面、合法手、制限、履歴、乱数の種をまとめた入力" },
      "戻り値": { "decision": "検査を通った1手の決定" },
      "副作用": { "手法の内部状態": "decide_impl の副作用に従う" },
      "エラー": {
        "std::invalid_argument": "合法手が空、選んだ手が合法手に無い、confidence や score が範囲外"
      }
    }
    */
    [[nodiscard]] Result decide(const Request& request) {
        // 合法手が無い局面は決定できないため拒否する（終局扱いは Adapter が行う）
        if (request.legal_moves.empty()) {
            throw std::invalid_argument("decide requires at least one legal move");
        }
        Result result = decide_impl(request);
        // 選んだ手が合法手の要素であることを確かめる
        bool found = false;
        for (const Move& move : request.legal_moves) {
            if (move == result.move) {
                found = true;
                break;
            }
        }
        if (!found) {
            throw std::invalid_argument("decision move is not one of the legal moves");
        }
        // 評価値は有限でなければ比較できないため拒否する
        if (!std::isfinite(result.score)) {
            throw std::invalid_argument("decision score must be finite");
        }
        // 確信度は [0, 1] の有限値だけを許す（#208 仮: 範囲は #212 で確定）
        if (result.confidence.has_value()) {
            const double value = *result.confidence;
            if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
                throw std::invalid_argument("decision confidence must be finite and within [0, 1]");
            }
        }
        return result;
    }

    /*
    {
      "責務": { "reset_game": "対局の開始時に、対局単位の状態を初期化する" },
      "処理": ["既定では何もしない（Learning 以外の手法は実装不要）"],
      "引数": { "context": "対局の単位を表す情報" }
    }
    */
    virtual void reset_game(const GameContext& context) {
        // 既定では対局単位の状態を持たないため、何もしない
        static_cast<void>(context);
    }

    /*
    {
      "責務": { "checkpoint_id": "Learning で使う checkpoint の識別子を返す" },
      "処理": ["既定では empty を返す（Pure / Reference は checkpoint を持たない）"],
      "戻り値": { "id": "checkpoint の識別子。持たない手法は empty" }
    }
    */
    [[nodiscard]] virtual std::optional<std::string> checkpoint_id() const {
        return std::nullopt;
    }

  protected:
    /*
    {
      "責務": { "decide_impl": "手法固有の選択を行う。派生クラスが実装する" },
      "処理": ["request.legal_moves の要素から1手を選び、評価と診断を添えて返す"],
      "引数": { "request": "局面、合法手、制限、履歴、乱数の種をまとめた入力" },
      "戻り値": { "decision": "選んだ手と評価。検査は decide 側で行う" },
      "補足": ["legal_moves は空でない状態で呼ばれる"]
    }
    */
    [[nodiscard]] virtual Result decide_impl(const Request& request) = 0;
};

} // namespace kadoka::ai_technique
