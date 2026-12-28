#pragma once

#include "kadoka/game_ai/game_ai_contract.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::game_ai {

/* {
  "責務": "TetrisAction: 1 ピースの最終配置を表す",
  "フィールド": ["rotation: 形が重ならない回転の番号", "column: 形の左端の列（0 始まり）"]
}
*/
struct TetrisAction {
    int rotation = 0;
    int column = 0;
    friend bool operator==(const TetrisAction&, const TetrisAction&) = default;
};

/* {
  "責務": "TetrisAdapter: 1 手 = 1 ピースの配置のテトリスを ChanceGameAdapter にする",
  "フィールド": [
    "State: 盤面（下の行が 0）、配置するピース（-1 は出現待ちの chance node）、消した行数",
    "Action: TetrisAction。真上から落とす配置だけを扱う",
    "Observation: 全体が見えるため State をそのまま使う",
    "ChanceEvent: 出現するピース（0 から 6 は I O T S Z J L）"
  ],
  "補足": "盤面 10x20、出現は 7 種が独立で等確率、得点は消した行数（回し入れ、先読み、7-bag は扱わない。仮の規則 #208）"
}
*/
struct TetrisAdapter {
    static constexpr int width = 10;
    static constexpr int height = 20;
    struct State {
        std::array<std::uint16_t, height> rows{};
        int piece = -1;
        int lines = 0;
    };
    using Action = TetrisAction;
    using Observation = State;
    using ChanceEvent = int;
    using Shape = std::vector<std::pair<int, int>>;

    /* {
      "責務": "legal_actions: 現在のピースを盤内に収められる配置を返す",
      "処理": ["1: 出現待ちなら空", "2: 全回転と全列で落下先が盤内に収まる配置を集める"],
      "引数": ["state: 状態"],
      "戻り値": "合法手。出現待ちと終局では空",
      "副作用": "なし",
      "エラー": "ピースの番号が範囲外なら std::logic_error"
    }
    */
    [[nodiscard]] std::vector<Action> legal_actions(const State& state) const {
        std::vector<Action> actions;
        if (state.piece < 0)
            return actions;
        const std::vector<Shape> shapes = rotations(state.piece);
        for (int rotation = 0; rotation < static_cast<int>(shapes.size()); ++rotation) {
            const Shape& shape = shapes[static_cast<std::size_t>(rotation)];
            for (int column = 0; column < width; ++column) {
                if (landing_row(state, shape, column) >= 0)
                    actions.push_back({rotation, column});
            }
        }
        return actions;
    }

    /* {
      "責務": "apply: ピースを落として固定し、そろった行を消す",
      "処理": ["1: 合法手かを確かめる", "2: 固定する", "3: 行を消して数え、出現待ちにする"],
      "引数": ["state: 状態", "action: 合法手"],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "合法手でなければ std::invalid_argument"
    }
    */
    [[nodiscard]] State apply(const State& state, const Action& action) const {
        const std::vector<Action> actions = legal_actions(state);
        if (std::find(actions.begin(), actions.end(), action) == actions.end())
            throw std::invalid_argument("テトリスの合法手ではありません");
        const Shape shape = rotations(state.piece)[static_cast<std::size_t>(action.rotation)];
        const int base = landing_row(state, shape, action.column);
        State next = state;
        for (const auto& [x, y] : shape) {
            auto& row = next.rows[static_cast<std::size_t>(base + y)];
            row = static_cast<std::uint16_t>(row | (1u << (action.column + x)));
        }
        int kept = 0;
        for (int row = 0; row < height; ++row) {
            if (next.rows[static_cast<std::size_t>(row)] != (1u << width) - 1)
                next.rows[static_cast<std::size_t>(kept++)] = next.rows[static_cast<std::size_t>(row)];
        }
        next.lines += height - kept;
        for (; kept < height; ++kept)
            next.rows[static_cast<std::size_t>(kept)] = 0;
        next.piece = -1;
        return next;
    }

    /* {
      "責務": "is_terminal: 出現したピースを置けないかを返す",
      "処理": ["1: ピースがあり合法手が無ければ終局"],
      "引数": ["state: 状態"],
      "戻り値": "終局なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] bool is_terminal(const State& state) const {
        return state.piece >= 0 && legal_actions(state).empty();
    }

    /* {
      "責務": "observe: 状態をそのまま返す",
      "処理": ["1: 状態を複写する"],
      "引数": ["state: 状態", "viewer: 視点（未使用）"],
      "戻り値": "状態",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] Observation observe(const State& state, PlayerId /* viewer */) const {
        return state;
    }

    /* {
      "責務": "outcome: 終局までに消した行数を返す",
      "処理": ["1: 終局でなければ例外", "2: 行数を返す"],
      "引数": ["state: 終局状態", "viewer: 0 だけ"],
      "戻り値": "消した行数",
      "副作用": "なし",
      "エラー": "終局でない時や viewer が 0 でない時は std::logic_error"
    }
    */
    [[nodiscard]] double outcome(const State& state, PlayerId viewer) const {
        if (viewer != 0 || !is_terminal(state))
            throw std::logic_error("テトリスの outcome は終局状態の視点 0 だけで呼べます");
        return state.lines;
    }

    /* {
      "責務": "chance_outcomes: 出現待ちなら 7 種のピースを等しい重みで返す",
      "処理": ["1: 出現待ちでなければ空", "2: 0 から 6 を重み 1 で返す"],
      "引数": ["state: 状態"],
      "戻り値": "事象と重み",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::vector<ChanceOutcome<ChanceEvent>> chance_outcomes(const State& state) const {
        std::vector<ChanceOutcome<ChanceEvent>> outcomes;
        for (int piece = 0; state.piece < 0 && piece < 7; ++piece)
            outcomes.push_back({piece, 1});
        return outcomes;
    }

    /* {
      "責務": "apply_chance: 出現したピースを状態に置く",
      "処理": ["1: 出現待ちと番号を確かめる", "2: piece を設定する"],
      "引数": ["state: 状態", "event: ピースの番号"],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "出現待ちでない時や番号が範囲外の時は std::invalid_argument"
    }
    */
    [[nodiscard]] State apply_chance(const State& state, const ChanceEvent& event) const {
        if (state.piece >= 0 || event < 0 || event >= 7)
            throw std::invalid_argument("テトリスの出現事象が不正です");
        State next = state;
        next.piece = event;
        return next;
    }

  private:
    /* {
      "責務": "rotations: ピースの重ならない回転の形を返す",
      "処理": ["1: 基本形を 90 度ずつ回す", "2: 左下を原点にそろえ、同じ形を除く"],
      "引数": ["piece: ピースの番号"],
      "戻り値": "形の一覧",
      "副作用": "なし",
      "エラー": "番号が範囲外なら std::logic_error"
    }
    */
    [[nodiscard]] static std::vector<Shape> rotations(int piece) {
        static const std::array<Shape, 7> base{{{{0, 0}, {1, 0}, {2, 0}, {3, 0}},
                                                {{0, 0}, {1, 0}, {0, 1}, {1, 1}},
                                                {{0, 0}, {1, 0}, {2, 0}, {1, 1}},
                                                {{0, 0}, {1, 0}, {1, 1}, {2, 1}},
                                                {{1, 0}, {2, 0}, {0, 1}, {1, 1}},
                                                {{0, 0}, {1, 0}, {2, 0}, {0, 1}},
                                                {{0, 0}, {1, 0}, {2, 0}, {2, 1}}}};
        if (piece < 0 || piece >= 7)
            throw std::logic_error("テトリスのピース番号が範囲外です");
        std::vector<Shape> result;
        Shape shape = base[static_cast<std::size_t>(piece)];
        for (int turn = 0; turn < 4; ++turn) {
            int min_x = 4;
            int min_y = 4;
            for (auto& cell : shape) {
                cell = {cell.second, -cell.first};
                min_x = std::min(min_x, cell.first);
                min_y = std::min(min_y, cell.second);
            }
            for (auto& cell : shape)
                cell = {cell.first - min_x, cell.second - min_y};
            std::sort(shape.begin(), shape.end());
            if (std::find(result.begin(), result.end(), shape) == result.end())
                result.push_back(shape);
        }
        return result;
    }

    /* {
      "責務": "landing_row: 真上から落とした時の基準の行を返す",
      "処理": ["1: 列が盤外なら -1", "2: 盤の上から下へ衝突するまで下げる", "3: 盤の上にはみ出すなら -1"],
      "引数": ["state: 状態", "shape: 形", "column: 左端の列"],
      "戻り値": "行、置けなければ -1",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static int landing_row(const State& state, const Shape& shape, int column) {
        for (const auto& cell : shape) {
            if (column + cell.first >= width)
                return -1;
        }
        const auto fits = [&](int base) {
            return std::all_of(shape.begin(), shape.end(), [&](const auto& cell) {
                const int row = base + cell.second;
                return row >= height ||
                       (row >= 0 && (state.rows[static_cast<std::size_t>(row)] >> (column + cell.first) & 1) == 0);
            });
        };
        int base = height;
        while (fits(base - 1))
            --base;
        for (const auto& cell : shape) {
            if (base + cell.second >= height)
                return -1;
        }
        return base;
    }
};

} /* namespace kadoka::game_ai */
