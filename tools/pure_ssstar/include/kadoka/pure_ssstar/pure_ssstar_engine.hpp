#pragma once

/*
{
  "責務": "SSS*の純粋アルゴリズムを将棋の固定深さ木に接続し、Engine と ParticipantRegistry の個体として提供する",
  "依存": [
    "kadoka_shogi_core（合法手・終局・千日手・局面遷移）",
    "kadoka_shogi_alpha_beta（評価関数の境界と MaterialEvaluator）",
    "kadoka_best_manifest（競技個体 Registry）"
  ]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/pure_ssstar/ssstar_core.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::pure_ssstar {

// 個体の識別名（Registry の family・Engine の name に使う）。
inline constexpr const char* kEngineName = "pure_ssstar";

// 既定の探索の深さ（depth_limit が空のとき）。αβの既定値と同じ。
inline constexpr unsigned kDefaultDepth = 3;

// 既定のノード展開上限（node_limit が空のとき）。
inline constexpr std::uint64_t kEngineNodeLimit = 1000000; // 仮の値（#483）

// 既定の保持ノード数上限。超えると完了した深さの結果へ戻す（メモリ上限の代わり）。
inline constexpr std::size_t kEngineMaxArenaNodes = 300000; // 仮の値（#483）

/*
{
  "責務": { "ShogiSsstarTree": "将棋の合法手と履歴から固定深さのゲーム木を作り、SSS*に葉の値を渡す" },
  "フィールド": {
    "evaluator_": "葉の局面を評価する評価関数（参照。寿命は呼び出し側が保証する）",
    "max_depth_": "固定の探索深さ",
    "history_": "根までの履歴（末尾は根の局面）",
    "nodes_": "作った局面の記録。添字が NodeId"
  },
  "補足": [
    "深さ1の節は根の手番の相手の局面。偶数深さが根視点の最大化節",
    "千日手は履歴と経路から Core の adjudicate_repetition で判定する"
  ]
}
*/
class ShogiSsstarTree final : public SsstarTree {
  public:
    /*
    {
      "責務": { "ShogiSsstarTree": "履歴と根の局面から固定深さの木を作る準備をする" },
      "引数": {
        "history": "初期局面から根までの履歴（末尾は根と一致すること）",
        "root": "探索の根の局面",
        "max_depth": "固定の探索深さ（1以上）",
        "evaluator": "葉の評価関数（呼び出し中に寿命が尽きないこと）"
      },
      "副作用": ["根の記録を作る"],
      "エラー": ["max_depth が 0 なら std::invalid_argument"]
    }
    */
    ShogiSsstarTree(std::span<const shogi::Position> history, const shogi::Position& root, unsigned max_depth,
                    const alpha_beta::Evaluator& evaluator);

    /*
    {
      "責務": { "root": "根の節の識別子（0）を返す" },
      "戻り値": { "根": "0" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] NodeId root() const override;

    /*
    {
      "責務": { "is_max": "節の深さが偶数なら根視点の最大化節として返す" },
      "引数": { "node": "調べる節の識別子" },
      "戻り値": { "最大化": "深さが偶数なら true" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] bool is_max(NodeId node) const override;

    /*
    {
      "責務": { "leaf_value": "節が葉なら根視点の整数値を返す（終局・千日手・深さ上限の順に判定する）" },
      "引数": { "node": "調べる節の識別子" },
      "戻り値": { "値": "葉なら根視点の値。内部節なら空" },
      "処理": [
        "Core の終局判定で、終局なら詰み点（距離を含む）か0を返す",
        "千日手なら Draw は0、連続王手の反則は負けの詰み点を返す",
        "深さ上限なら評価関数の値を根視点に直して返す"
      ],
      "副作用": ["判定結果を節の記録にキャッシュする"],
      "エラー": ["Core の判定が例外を投げた時はそのまま伝える"]
    }
    */
    [[nodiscard]] std::optional<std::int32_t> leaf_value(NodeId node) override;

    /*
    {
      "責務": { "children": "内部節の合法手ごとの子局面を作り、その識別子の列を返す" },
      "引数": { "node": "内部節の識別子" },
      "戻り値": { "子": "着手順の子節の識別子の列" },
      "処理": ["Core の合法手生成で手を列挙する", "各手の局面を作って記録する"],
      "副作用": ["子節の記録を追加する"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] std::vector<NodeId> children(NodeId node) override;

    /*
    {
      "責務": { "move_of": "子節の着手を返す" },
      "引数": { "node": "根の子の識別子" },
      "戻り値": { "着手": "その節へ至る着手。根は空" },
      "副作用": ["なし"],
      "エラー": ["範囲外の識別子は std::out_of_range"]
    }
    */
    [[nodiscard]] std::optional<shogi::Move> move_of(NodeId node) const;

  private:
    /*
    {
      "責務": { "Node": "木の1節（局面・親・着手・深さ・葉の判定結果）を保持する" },
      "フィールド": {
        "position": "節の局面",
        "parent": "親の識別子。根は0",
        "move": "親から着手した手。根は空",
        "depth": "根からの深さ",
        "known": "葉の判定を済ませたか",
        "leaf": "葉なら値、内部節なら空"
      }
    }
    */
    struct Node {
        shogi::Position position;
        NodeId parent = 0;
        std::optional<shogi::Move> move{};
        unsigned depth = 0;
        bool known = false;
        std::optional<std::int32_t> leaf{};
    };

    /*
    {
      "責務": { "path_history": "節までの局面列（履歴＋根の子から節まで）を作る" },
      "引数": { "node": "経路の末端の節" },
      "戻り値": { "path": "初期局面から節までの局面列" },
      "処理": ["履歴をコピーする", "根の子から節までの局面を順に追加する"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] std::vector<shogi::Position> path_history(NodeId node) const;

    /*
    {
      "責務": { "compute_leaf": "節の葉判定と葉の値を計算して記録する" },
      "引数": { "node": "判定する節の識別子" },
      "処理": [
        "終局なら、負けた側の視点で詰み点（距離 = 深さ）を決める。Ongoing 以外で負けが定まらないなら0",
        "千日手なら Draw は0、連続王手の反則は反則した側の負けの詰み点を返す",
        "深さ上限なら評価値を根視点に直す"
      ],
      "副作用": ["節の known と leaf を変える"],
      "エラー": ["なし"]
    }
    */
    void compute_leaf(NodeId node);

    std::vector<Node> nodes_{};
    std::vector<shogi::Position> history_{};
    unsigned max_depth_ = 0;
    const alpha_beta::Evaluator& evaluator_;
};

/*
{
  "責務": { "PureSsstarEngine": "SSS*を固定深さで反復し、完了した深さの最善手を返す Engine の個体" },
  "フィールド": { "evaluator_": "固定の評価関数（MaterialEvaluator。対照のαβと同じ）" },
  "補足": [
    "履歴つきの探索を実装し history_aware は true",
    "時間上限・ノード上限・メモリ上限に達した深さの結果は捨て、完了した最後の深さの結果を返す",
    "学習を使わないため seed と checkpoint は無い"
  ]
}
*/
class PureSsstarEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "name": "個体の名前（pure_ssstar）を返す" },
      "戻り値": { "名前": "pure_ssstar" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているので true を返す" },
      "戻り値": { "履歴": "true" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴なしの局面を、その局面だけの履歴として履歴つき探索へ渡す" },
      "引数": {
        "position": "探索する局面",
        "limits": "探索の上限"
      },
      "戻り値": { "result": "探索結果" },
      "副作用": ["なし"],
      "エラー": ["search(request) と同じ"]
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "search": "履歴つき探索要求を処理し、完了した最後の深さの最善手を返す" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "result": "最善手・評価値・消費ノード数・完了した深さ・停止理由の説明" },
      "処理": [
        "履歴の検証（空・末尾の不一致は拒否）",
        "合法手が無ければ投了を返す",
        "先頭の合法手を fallback として確保する",
        "深さ1から順に SSS* を実行し、完了した結果だけ採用する",
        "予算・締切に達したら止める"
      ],
      "副作用": ["なし（局面と履歴は読むだけ）"],
      "エラー": [
        "履歴が空、または末尾が局面と一致しなければ std::invalid_argument",
        "深さ・ノード上限が 0 なら std::invalid_argument"
      ]
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    alpha_beta::MaterialEvaluator evaluator_{};
};

/*
{
  "責務": { "pure_ssstar_participant": "pure_ssstar の競技個体を、固定設定のhashつきで作る" },
  "戻り値": { "participant": "family=pure_ssstar・classical・raw の登録可能な個体（ID生成済み）" },
  "処理": [
    "探索設定（SSS*・深さ・ノード上限・評価関数）を正規化してhashにする",
    "個体の各項目を設定する",
    "個体IDを生成して返す"
  ],
  "副作用": ["なし"],
  "エラー": ["hash計算が不正UTF-8で失敗した時は std::invalid_argument"]
}
*/
[[nodiscard]] best::Participant pure_ssstar_participant();

} // namespace kadoka::pure_ssstar
