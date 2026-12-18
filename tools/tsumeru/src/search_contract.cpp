#include "kadoka/tsumeru/search_contract.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::tsumeru {

namespace {

/* {
  "責務": { "splitmix64": "値を決定的に混ぜ、同点解消に使う擬似乱数の値を作る" },
  "引数": { "value": "混ぜる値" },
  "戻り値": { "mixed": "混ぜた後の値" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::uint64_t splitmix64(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31U);
}

/* {
  "責務": { "tie_key": "seed と根の手の番号から、同点解消の順序キーを作る" },
  "処理": ["seed と番号を混ぜた値を返す。小さい方を同点の勝ちとする"],
  "引数": {
    "seed": "入力の seed",
    "index": "合法手の列での番号"
  },
  "戻り値": { "key": "順序キー" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::uint64_t tie_key(std::uint64_t seed, std::size_t index) {
    return splitmix64(seed ^ splitmix64(static_cast<std::uint64_t>(index)));
}

} // namespace

/* {
  "責務": { "to_string(StopReason)": "停止理由の名前を返す" },
  "引数": { "reason": "停止理由" },
  "戻り値": { "name": "停止理由の名前" },
  "副作用": "なし",
  "エラー": "定義外の値は unknown"
} */
std::string_view to_string(const StopReason reason) {
    switch (reason) {
    case StopReason::Found:
        return "found";
    case StopReason::Terminal:
        return "terminal";
    case StopReason::NoCandidate:
        return "no_candidate";
    case StopReason::NodeBudgetExhausted:
        return "node_budget_exhausted";
    case StopReason::TimeBudgetExhausted:
        return "time_budget_exhausted";
    case StopReason::Cancelled:
        return "cancelled";
    }
    return "unknown";
}

/* {
  "責務": { "to_string(TraceKind)": "trace の種類の名前を返す" },
  "引数": { "kind": "trace の種類" },
  "戻り値": { "name": "trace の種類の名前" },
  "副作用": "なし",
  "エラー": "定義外の値は unknown"
} */
std::string_view to_string(const TraceKind kind) {
    switch (kind) {
    case TraceKind::Start:
        return "start";
    case TraceKind::Candidate:
        return "candidate";
    case TraceKind::Skipped:
        return "skipped";
    case TraceKind::Stop:
        return "stop";
    }
    return "unknown";
}

/* {
  "責務": { "validate_input": "探索の入力が契約を満たすかを検査する" },
  "処理": [
    "version が空なら拒否する",
    "node_limit が 0 なら拒否する",
    "time_limit が指定され 1ms 未満なら拒否する"
  ],
  "引数": { "input": "検査する入力" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のいずれかに当たる" }
} */
void validate_input(const SearchInput& input) {
    if (input.version.empty()) {
        throw std::invalid_argument("tsumeru version must not be empty");
    }
    if (input.budget.node_limit == 0) {
        throw std::invalid_argument("tsumeru node_limit must be 1 or more");
    }
    if (input.budget.time_limit && input.budget.time_limit->count() < 1) {
        throw std::invalid_argument("tsumeru time_limit must be 1 ms or more");
    }
}

/* {
  "責務": { "search_root": "根の合法手を1つずつ評価し、予算・取消・同点解消を守って最善手と trace を返す" },
  "処理": [
    "入力を検査し、Start を trace に入れる",
    "局面が終局、または合法手が無ければ Terminal で止める",
    "各合法手について、取消・ノード上限・時間上限を順に確かめてから scorer で評価する",
    "評価値が最大の手を選ぶ。同点は seed と手の番号から決まる値の小さい方を選ぶ",
    "評価された候補が無ければ NoCandidate、あれば Found で止める"
  ],
  "引数": {
    "input": "探索の入力",
    "scorer": "根の1手を評価する関数（空は不可）",
    "cancelled": "取消要求を返す関数（空なら取消なし）"
  },
  "戻り値": { "output": "着手・評価値・停止理由・ノード数・seed・version・trace" },
  "副作用": "局面は変更しない。scorer と cancelled を呼ぶ",
  "エラー": { "std::invalid_argument": "入力の検査に失敗した、または scorer が空" }
} */
SearchOutput search_root(const SearchInput& input, const RootScorer& scorer, const CancelCheck& cancelled) {
    validate_input(input);
    if (!scorer) {
        throw std::invalid_argument("tsumeru root scorer must not be empty");
    }

    SearchOutput output;
    output.seed = input.seed;
    output.version = input.version;
    output.trace.push_back(TraceEvent{TraceKind::Start, std::nullopt, std::nullopt, 0});

    const auto started = std::chrono::steady_clock::now();

    // 停止理由と Stop イベントを1か所にまとめる。Cancelled は途中結果を捨てる
    const auto stop = [&output](const StopReason reason) {
        output.stop_reason = reason;
        if (reason == StopReason::Cancelled) {
            output.best_move.reset();
            output.best_score.reset();
        }
        output.trace.push_back(TraceEvent{TraceKind::Stop, std::nullopt, std::nullopt, output.nodes});
        return std::move(output);
    };

    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(input.position);
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        return stop(StopReason::Terminal);
    }
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(input.position);
    if (moves.empty()) {
        return stop(StopReason::Terminal);
    }

    std::optional<std::uint64_t> best_key{};
    for (std::size_t index = 0; index < moves.size(); ++index) {
        if (cancelled && cancelled()) {
            return stop(StopReason::Cancelled);
        }
        if (output.nodes >= input.budget.node_limit) {
            return stop(StopReason::NodeBudgetExhausted);
        }
        if (input.budget.time_limit && std::chrono::steady_clock::now() - started >= *input.budget.time_limit) {
            return stop(StopReason::TimeBudgetExhausted);
        }

        const shogi::Move& move = moves[index];
        const shogi::Position after = input.position.after_move(move);
        ++output.nodes;
        const std::optional<int> score = scorer(input.position, move, after);
        if (!score) {
            output.trace.push_back(TraceEvent{TraceKind::Skipped, move, std::nullopt, output.nodes});
            continue;
        }
        output.trace.push_back(TraceEvent{TraceKind::Candidate, move, score, output.nodes});

        const std::uint64_t key = tie_key(input.seed, index);
        const bool better =
            !output.best_score || *score > *output.best_score || (*score == *output.best_score && key < *best_key);
        if (better) {
            output.best_move = move;
            output.best_score = score;
            best_key = key;
        }
    }

    if (!output.best_move) {
        return stop(StopReason::NoCandidate);
    }
    return stop(StopReason::Found);
}

} // namespace kadoka::tsumeru
