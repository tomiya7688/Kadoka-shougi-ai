#include "kadoka/wec/worker_explainer_critic.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::wec {
namespace {

/* {
  "責務": "BudgetExhausted: 計算予算が尽きたことを討論の内部で伝える例外（decide の中でだけ捕まえる）",
  "フィールド": {}
} */
struct BudgetExhausted {};

/* {
  "責務": "contains: 列に手が含まれるかを調べる",
  "引数": { "moves": "手の列", "move": "調べる手" },
  "戻り値": "含まれれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool contains(const std::vector<std::string>& moves, const std::string& move) {
    return std::find(moves.begin(), moves.end(), move) != moves.end();
}

/* {
  "責務": "json_escape: JSON の文字列値として安全な形にする",
  "引数": { "text": "変換する文字列" },
  "戻り値": "引用符を除いたエスケープ済みの文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    return out;
}

/* {
  "責務": "json_string_array: 文字列の列を JSON の配列にする",
  "引数": { "values": "文字列の列" },
  "戻り値": "JSON 配列の文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string json_string_array(const std::vector<std::string>& values) {
    std::string out = "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0)
            out += ",";
        out += "\"" + json_escape(values[i]) + "\"";
    }
    return out + "]";
}

/* {
  "責務": "failure_kind_array: 失敗分類の列を表示名の JSON 配列にする",
  "引数": { "failures": "失敗分類の列" },
  "戻り値": "JSON 配列の文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string failure_kind_array(const std::vector<FailureKind>& failures) {
    std::vector<std::string> names;
    names.reserve(failures.size());
    for (const FailureKind kind : failures)
        names.emplace_back(to_string(kind));
    return json_string_array(names);
}

/* {
  "責務": "failure_kind_from_name: 表示名から失敗分類を復元する。to_string(FailureKind) の逆変換",
  "引数": { "name": "表示名" },
  "戻り値": "失敗分類",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 既知の表示名でない場合"
} */
FailureKind failure_kind_from_name(const std::string_view name) {
    for (int value = static_cast<int>(FailureKind::WorkerUnjustifiable);
         value <= static_cast<int>(FailureKind::LatentRationaleCollapse); ++value) {
        const auto kind = static_cast<FailureKind>(value);
        if (to_string(kind) == name)
            return kind;
    }
    throw std::invalid_argument("未知の失敗分類です");
}

/* {
  "責務": "append_utf8: Unicode の符号位置を UTF-8 の byte 列として末尾へ足す",
  "引数": { "out": "追加先の文字列", "code_point": "符号位置（サロゲートを除く BMP の値）" },
  "戻り値": "なし",
  "副作用": "out へ追記する",
  "エラー": "なし"
} */
void append_utf8(std::string& out, const std::uint32_t code_point) {
    if (code_point < 0x80) {
        out += static_cast<char>(code_point);
    } else if (code_point < 0x800) {
        out += static_cast<char>(0xC0 | (code_point >> 6));
        out += static_cast<char>(0x80 | (code_point & 0x3F));
    } else {
        out += static_cast<char>(0xE0 | (code_point >> 12));
        out += static_cast<char>(0x80 | ((code_point >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code_point & 0x3F));
    }
}

/* {
  "責務": "JsonScalar: 平らな JSON オブジェクトの値（文字列か非負整数）を保持する",
  "フィールド": { "is_number": "非負整数なら true", "text": "文字列の中身、または整数の数字列" }
} */
struct JsonScalar {
    bool is_number = false;
    std::string text;
};

/* {
  "責務": "FlatJsonLineParser: 1行の平らな JSON オブジェクト（値は文字列か非負整数のみ）を厳格に読む",
  "処理": "前後の空白を許す。キーの重複、未対応の値、末尾の余分な文字、制御文字を含む文字列を拒否する",
  "フィールド": { "line_": "読む対象の1行", "pos_": "読み位置" }
} */
class FlatJsonLineParser {
  public:
    /* {
      "責務": "FlatJsonLineParser: 読む対象の1行を受け取る",
      "引数": { "line": "1行の JSON 文字列（呼び出し中は有効であること）" },
      "戻り値": "パーサ",
      "副作用": "なし",
      "エラー": "なし"
    } */
    explicit FlatJsonLineParser(const std::string_view line) : line_(line) {}

    /* {
      "責務": "parse: 1行を読み、キーから値への対応を返す",
      "戻り値": "キーと値の対応",
      "副作用": "読み位置を進める",
      "エラー": "std::invalid_argument: 形式が不正な場合"
    } */
    std::map<std::string, JsonScalar> parse() {
        std::map<std::string, JsonScalar> object;
        skip_spaces();
        expect('{');
        skip_spaces();
        if (peek() == '}') {
            ++pos_;
        } else {
            while (true) {
                std::string key = parse_string();
                skip_spaces();
                expect(':');
                skip_spaces();
                JsonScalar value = parse_scalar();
                if (object.find(key) != object.end())
                    throw std::invalid_argument("JSON のキーが重複しています");
                object.emplace(std::move(key), std::move(value));
                skip_spaces();
                const char separator = next();
                if (separator == '}')
                    break;
                if (separator != ',')
                    throw std::invalid_argument("JSON の区切りが不正です");
                skip_spaces();
            }
        }
        skip_spaces();
        if (pos_ != line_.size())
            throw std::invalid_argument("JSON の末尾に余分な文字があります");
        return object;
    }

  private:
    /* {
      "責務": "peek: 現在位置の文字を見る。末端では NUL 文字を返す",
      "戻り値": "現在位置の文字、または末端の NUL 文字",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] char peek() const {
        return pos_ < line_.size() ? line_[pos_] : '\0';
    }

    /* {
      "責務": "next: 現在位置の文字を1つ読み、位置を進める",
      "戻り値": "読んだ文字",
      "副作用": "読み位置を1つ進める",
      "エラー": "std::invalid_argument: 末端を越えて読もうとした場合"
    } */
    char next() {
        if (pos_ >= line_.size())
            throw std::invalid_argument("JSON が途中で終わっています");
        return line_[pos_++];
    }

    /* {
      "責務": "expect: 次の文字が指定の記号であることを確かめて読み進める",
      "引数": { "symbol": "期待する記号" },
      "戻り値": "なし",
      "副作用": "読み位置を進める",
      "エラー": "std::invalid_argument: 記号が違う場合"
    } */
    void expect(const char symbol) {
        if (next() != symbol)
            throw std::invalid_argument("JSON の記号が不正です");
    }

    /* {
      "責務": "skip_spaces: 空白と改行の類を読み飛ばす",
      "戻り値": "なし",
      "副作用": "読み位置を進める",
      "エラー": "なし"
    } */
    void skip_spaces() {
        while (pos_ < line_.size() && (line_[pos_] == ' ' || line_[pos_] == '\t' || line_[pos_] == '\r'))
            ++pos_;
    }

    /* {
      "責務": "parse_string: 二重引用符で囲まれた JSON 文字列を読み、エスケープを戻す",
      "戻り値": "文字列の中身（UTF-8）",
      "副作用": "読み位置を進める",
      "エラー": "std::invalid_argument: 閉じていない、制御文字がある、未知のエスケープ、サロゲートの場合"
    } */
    std::string parse_string() {
        expect('"');
        std::string out;
        while (true) {
            const char c = next();
            if (c == '"')
                return out;
            if (static_cast<unsigned char>(c) < 0x20)
                throw std::invalid_argument("JSON の文字列に制御文字があります");
            if (c != '\\') {
                out += c;
                continue;
            }
            const char escape = next();
            switch (escape) {
            case '"':
                out += '"';
                break;
            case '\\':
                out += '\\';
                break;
            case '/':
                out += '/';
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u':
                append_utf8(out, parse_hex4());
                break;
            default:
                throw std::invalid_argument("JSON の未知のエスケープです");
            }
        }
    }

    /* {
      "責務": "parse_hex4: 4桁の16進数を読み、符号位置として返す",
      "戻り値": "符号位置（サロゲートは拒否）",
      "副作用": "読み位置を4つ進める",
      "エラー": "std::invalid_argument: 16進数でない、またはサロゲートの場合"
    } */
    std::uint32_t parse_hex4() {
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = next();
            std::uint32_t digit = 0;
            if (c >= '0' && c <= '9')
                digit = static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f')
                digit = static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                digit = static_cast<std::uint32_t>(c - 'A' + 10);
            else
                throw std::invalid_argument("JSON の16進数が不正です");
            value = value * 16 + digit;
        }
        if (value >= 0xD800 && value <= 0xDFFF)
            throw std::invalid_argument("JSON のサロゲートは扱いません");
        return value;
    }

    /* {
      "責務": "parse_scalar: 文字列または非負整数の値を読む",
      "戻り値": "値。整数は先頭が0で始まる複数桁を拒否する",
      "副作用": "読み位置を進める",
      "エラー": "std::invalid_argument: 値の形式が不正な場合"
    } */
    JsonScalar parse_scalar() {
        JsonScalar value;
        if (peek() == '"') {
            value.text = parse_string();
            return value;
        }
        const std::size_t start = pos_;
        while (pos_ < line_.size() && line_[pos_] >= '0' && line_[pos_] <= '9')
            ++pos_;
        if (pos_ == start)
            throw std::invalid_argument("JSON の値が不正です");
        value.text = std::string(line_.substr(start, pos_ - start));
        if (value.text.size() > 1 && value.text[0] == '0')
            throw std::invalid_argument("JSON の整数の先頭に0は置けません");
        value.is_number = true;
        return value;
    }

    std::string_view line_;
    std::size_t pos_ = 0;
};

/* {
  "責務": "parse_memory_line: 反例記憶の1行（to_jsonl の形式）を失敗記録と件数へ復元する",
  "引数": { "line": "1行の JSON 文字列" },
  "戻り値": "失敗記録と件数の組。件数は1以上",
  "副作用": "なし",
  "エラー": "std::invalid_argument: キーの過不足、型の違い、分類名の未知、件数が1未満、局面パターンか手が空の場合"
} */
std::pair<FailureRecord, std::size_t> parse_memory_line(const std::string_view line) {
    static const std::set<std::string> kKeys = {"pattern_key",    "move",         "kind", "refutation_line",
                                                "counterexample", "final_result", "count"};
    FlatJsonLineParser parser(line);
    const std::map<std::string, JsonScalar> object = parser.parse();
    if (object.size() != kKeys.size())
        throw std::invalid_argument("反例記憶の行のキーが過不足です");
    for (const auto& item : object) {
        if (kKeys.find(item.first) == kKeys.end())
            throw std::invalid_argument("反例記憶の行に未知のキーがあります");
    }

    /* 文字列のキーを取り出す。数値のキーは受け付けない。 */
    const auto text_of = [&object](const std::string& key) -> std::string {
        const auto found = object.find(key);
        if (found == object.end() || found->second.is_number)
            throw std::invalid_argument("反例記憶の文字列のキーが不正です");
        return found->second.text;
    };

    FailureRecord record;
    record.pattern_key = text_of("pattern_key");
    record.move = text_of("move");
    record.kind = failure_kind_from_name(text_of("kind"));
    record.refutation_line = text_of("refutation_line");
    record.counterexample = text_of("counterexample");
    record.final_result = text_of("final_result");
    if (record.pattern_key.empty() || record.move.empty())
        throw std::invalid_argument("反例記憶には局面パターンと手が必要です");

    /* 件数は数字だけからなり、size_t に収まり、1以上でなければならない。 */
    const auto count_found = object.find("count");
    if (count_found == object.end() || !count_found->second.is_number)
        throw std::invalid_argument("反例記憶の件数が不正です");
    const std::uint64_t limit = static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    std::uint64_t count = 0;
    for (const char c : count_found->second.text) {
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (count > (limit - digit) / 10)
            throw std::invalid_argument("反例記憶の件数が大きすぎます");
        count = count * 10 + digit;
    }
    if (count < 1)
        throw std::invalid_argument("反例記憶の件数は1以上が必要です");
    return {std::move(record), static_cast<std::size_t>(count)};
}

} // namespace

// ---- 表示名 ----

std::string_view to_string(const ClaimStatus value) {
    switch (value) {
    case ClaimStatus::Unverified:
        return "unverified";
    case ClaimStatus::Verified:
        return "verified";
    case ClaimStatus::Refuted:
        return "refuted";
    }
    return "unknown";
}

std::string_view to_string(const VerificationTool value) {
    switch (value) {
    case VerificationTool::None:
        return "none";
    case VerificationTool::CoreRuleCheck:
        return "core_rule_check";
    case VerificationTool::TacticalSolver:
        return "tactical_solver";
    case VerificationTool::SearchPv:
        return "search_pv";
    case VerificationTool::ValueDelta:
        return "value_delta";
    case VerificationTool::Counterfactual:
        return "counterfactual";
    case VerificationTool::ActualRollout:
        return "actual_rollout";
    case VerificationTool::TeacherEngine:
        return "teacher_engine";
    case VerificationTool::LaterGameOutcome:
        return "later_game_outcome";
    }
    return "unknown";
}

std::string_view to_string(const RejectTarget value) {
    switch (value) {
    case RejectTarget::None:
        return "none";
    case RejectTarget::ToExplainer:
        return "reject_to_explainer";
    case RejectTarget::ToWorker:
        return "reject_to_worker";
    }
    return "unknown";
}

std::string_view to_string(const FailureKind value) {
    switch (value) {
    case FailureKind::WorkerUnjustifiable:
        return "WORKER_UNJUSTIFIABLE";
    case FailureKind::ExplainerHallucination:
        return "EXPLAINER_HALLUCINATION";
    case FailureKind::ExplanationNotFaithful:
        return "EXPLANATION_NOT_FAITHFUL";
    case FailureKind::CriticFalsePositive:
        return "CRITIC_FALSE_POSITIVE";
    case FailureKind::CriticMissedRefutation:
        return "CRITIC_MISSED_REFUTATION";
    case FailureKind::CriticStyleOverfit:
        return "CRITIC_STYLE_OVERFIT";
    case FailureKind::EasyToExplainBias:
        return "EASY_TO_EXPLAIN_BIAS";
    case FailureKind::AdversarialCollusion:
        return "ADVERSARIAL_COLLUSION";
    case FailureKind::Coadaptation:
        return "COADAPTATION";
    case FailureKind::DebateLoop:
        return "DEBATE_LOOP";
    case FailureKind::ComputeExplosion:
        return "COMPUTE_EXPLOSION";
    case FailureKind::DeadlineReject:
        return "DEADLINE_REJECT";
    case FailureKind::CorrectMoveWrongReason:
        return "CORRECT_MOVE_WRONG_REASON";
    case FailureKind::WrongMovePersuasiveReason:
        return "WRONG_MOVE_PERSUASIVE_REASON";
    case FailureKind::LatentRationaleCollapse:
        return "LATENT_RATIONALE_COLLAPSE";
    }
    return "unknown";
}

std::string_view to_string(const DebateMode value) {
    switch (value) {
    case DebateMode::Full:
        return "full";
    case DebateMode::OneRound:
        return "one_round";
    case DebateMode::DistilledFastPath:
        return "distilled_fast_path";
    }
    return "unknown";
}

std::string_view to_string(const DecisionKind value) {
    switch (value) {
    case DecisionKind::Accepted:
        return "accepted";
    case DecisionKind::FallbackBestSoFar:
        return "fallback_best_so_far";
    case DecisionKind::FallbackFirstLegal:
        return "fallback_first_legal";
    case DecisionKind::NoLegalMove:
        return "no_legal_move";
    }
    return "unknown";
}

// ---- 検証道具とclaimの状態 ----

std::vector<VerificationTool> tools_for(const ClaimKind kind) {
    switch (kind) {
    case ClaimKind::Tactical:
        return {VerificationTool::TacticalSolver, VerificationTool::SearchPv};
    case ClaimKind::Strategic:
        return {VerificationTool::SearchPv, VerificationTool::ValueDelta};
    case ClaimKind::RuleCheck:
        return {VerificationTool::CoreRuleCheck};
    case ClaimKind::Counterfactual:
        return {VerificationTool::Counterfactual, VerificationTool::ActualRollout};
    case ClaimKind::ValueDelta:
        return {VerificationTool::ValueDelta, VerificationTool::TeacherEngine};
    case ClaimKind::Other:
        return {VerificationTool::TeacherEngine, VerificationTool::LaterGameOutcome};
    }
    return {VerificationTool::TeacherEngine};
}

ClaimStatus aggregate_claim_status(const std::vector<ClaimCheck>& checks) {
    bool verified = false;
    for (const ClaimCheck& check : checks) {
        // 言語だけの根拠（None）は、結果が何であっても検証として数えない。
        if (check.tool == VerificationTool::None)
            continue;
        if (check.status == ClaimStatus::Refuted)
            return ClaimStatus::Refuted;
        if (check.status == ClaimStatus::Verified)
            verified = true;
    }
    return verified ? ClaimStatus::Verified : ClaimStatus::Unverified;
}

/* {
  "責務": "validate_explanation: Explanation の共通形の不整合を列挙する",
  "処理": "信頼度の範囲、claim の識別子の空と重複、根拠を作れた説明の必須claim不足、必須claimの predicate 欠落を調べ、見つけた問題を文にして集める",
  "引数": { "explanation": "検査する説明" },
  "戻り値": "問題の文の列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<std::string> validate_explanation(const Explanation& explanation) {
    std::vector<std::string> problems;
    // 信頼度は自己申告だが、範囲外の値は比較の前提を壊すので拒否する。
    if (!std::isfinite(explanation.confidence) || explanation.confidence < 0.0 || explanation.confidence > 1.0)
        problems.push_back("confidence は 0 以上 1 以下の有限値であるべきです");
    std::set<std::string> seen_ids;
    bool has_load_bearing = false;
    for (const Claim& claim : explanation.claims) {
        // 必須claimは、検証道具が読める条件を持たなければ立証の対象にならない。
        if (claim.load_bearing) {
            has_load_bearing = true;
            if (!explanation.cannot_justify && claim.predicate.empty())
                problems.push_back("必須claimに predicate がありません: " + claim.id);
        }
        if (claim.id.empty())
            problems.push_back("claim の識別子が空です");
        else if (!seen_ids.insert(claim.id).second)
            problems.push_back("claim の識別子が重複しています: " + claim.id);
    }
    // 根拠を作れたと申告しながら必須claimが無い説明は、何も立証せずに採用されるため拒否する。
    if (!explanation.cannot_justify && !has_load_bearing)
        problems.push_back("根拠を作れた説明には必須claimが1つ以上必要です");
    return problems;
}

// ---- 反例記憶 ----

void CounterexampleMemory::add(const FailureRecord& record) {
    if (record.pattern_key.empty() || record.move.empty())
        throw std::invalid_argument("反例記憶には局面パターンと手が必要です");
    auto key = std::make_pair(record.pattern_key, record.move);
    auto found = records_.find(key);
    if (found == records_.end()) {
        records_.emplace(std::move(key), Entry{record, 1});
        return;
    }
    // 同じ（パターン, 手）は件数だけ増やし、最初の反証を残す。
    ++found->second.count;
}

std::set<std::string> CounterexampleMemory::refuted_moves(const std::string& pattern_key,
                                                          const std::size_t min_count) const {
    const std::size_t threshold = std::max<std::size_t>(min_count, 1);
    std::set<std::string> moves;
    for (auto it = records_.lower_bound({pattern_key, std::string()});
         it != records_.end() && it->first.first == pattern_key; ++it) {
        if (it->second.count >= threshold)
            moves.insert(it->first.second);
    }
    return moves;
}

std::size_t CounterexampleMemory::count(const std::string& pattern_key, const std::string& move) const {
    const auto found = records_.find({pattern_key, move});
    return found == records_.end() ? 0 : found->second.count;
}

std::size_t CounterexampleMemory::size() const {
    return records_.size();
}

/* {
  "責務": "to_jsonl: 保存中の反例記憶を JSON Lines（1件1行、キー順は決定的）にする",
  "処理": "（パターン, 手）の順に1件ずつ、キーは pattern_key・move・kind・refutation_line・counterexample・final_result・count の7つ",
  "戻り値": "各行が1件の JSON オブジェクトで、各行の末尾は改行。記憶が空なら空文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string CounterexampleMemory::to_jsonl() const {
    std::string out;
    for (const auto& item : records_) {
        const FailureRecord& record = item.second.first;
        out += "{";
        out += "\"pattern_key\":\"" + json_escape(record.pattern_key) + "\",";
        out += "\"move\":\"" + json_escape(record.move) + "\",";
        out += "\"kind\":\"" + std::string(to_string(record.kind)) + "\",";
        out += "\"refutation_line\":\"" + json_escape(record.refutation_line) + "\",";
        out += "\"counterexample\":\"" + json_escape(record.counterexample) + "\",";
        out += "\"final_result\":\"" + json_escape(record.final_result) + "\",";
        out += "\"count\":" + std::to_string(item.second.count);
        out += "}\n";
    }
    return out;
}

/* {
  "責務": "from_jsonl: to_jsonl の形式を厳格に読み、反例記憶を復元する",
  "処理": "空行は読み飛ばす。各行は7つのキーが過不足なく1回ずつ現れる JSON オブジェクトでなければならない。同じ（パターン, 手）が2回現れたら拒否する",
  "引数": { "text": "JSON Lines の文字列" },
  "戻り値": "復元した反例記憶",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 形式が不正、キーの過不足、分類名が未知、件数が1未満、局面パターンか手が空、同じ（パターン, 手）の重複がある場合"
} */
CounterexampleMemory CounterexampleMemory::from_jsonl(const std::string_view text) {
    CounterexampleMemory memory;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (line.find_first_not_of(" \t\r") == std::string_view::npos)
            continue;

        auto [record, count] = parse_memory_line(line);
        auto key = std::make_pair(record.pattern_key, record.move);
        if (memory.records_.find(key) != memory.records_.end())
            throw std::invalid_argument("反例記憶に同じ（パターン, 手）が重複しています");
        memory.records_.emplace(std::move(key), Entry{std::move(record), count});
    }
    return memory;
}

// ---- 討論の制御 ----

DebateController::DebateController(DebateConfig config, std::unique_ptr<WorkerPolicy> worker,
                                   std::unique_ptr<ExplainerPolicy> explainer, std::unique_ptr<CriticPolicy> critic,
                                   std::unique_ptr<ClaimVerifier> verifier, CounterexampleMemory* memory)
    : config_(config), worker_(std::move(worker)), explainer_(std::move(explainer)), critic_(std::move(critic)),
      verifier_(std::move(verifier)), memory_(memory) {
    if (!worker_ || !explainer_ || !critic_ || !verifier_)
        throw std::invalid_argument("討論には Worker・Explainer・Critic・検証道具が必要です");
    if (config_.max_rounds == 0 || config_.max_worker_attempts == 0 || config_.fast_path_min_count == 0)
        throw std::invalid_argument("討論の上限は1以上である必要があります");
}

DebateResult DebateController::decide(const std::string& position_key, const std::vector<std::string>& legal_moves,
                                      const std::vector<std::string>& checkpoint_ids) {
    if (position_key.empty())
        throw std::invalid_argument("局面の識別子が空です");

    DebateResult result;
    DebateTrace& trace = result.trace;
    trace.position_key = position_key;
    trace.mode = config_.mode;
    trace.checkpoint_ids = checkpoint_ids;

    if (legal_moves.empty()) {
        result.decision = DecisionKind::NoLegalMove;
        return result;
    }

    // 1 ラウンド制（OneRound と DistilledFastPath）は説明の突き返しを1回までにする。
    const std::size_t rounds_limit = config_.mode == DebateMode::Full ? config_.max_rounds : 1;

    std::uint64_t spent = 0;
    // 役割1回の呼び出し・検証1回の費用を予算から引く。超えたら BudgetExhausted で討論を打ち切る。
    auto charge = [&](const std::uint64_t units) {
        if (spent + units > config_.budget_units)
            throw BudgetExhausted{};
        spent += units;
        trace.compute_units = spent;
    };

    std::set<std::string> excluded;
    if (memory_ != nullptr) {
        // 過去に手そのものが反証された手は、再利用して最初から除外する。蒸留の高速経路は件数の閾値を満たすものだけ使う。
        const std::size_t min_count = config_.mode == DebateMode::DistilledFastPath ? config_.fast_path_min_count : 1;
        for (const std::string& move : memory_->refuted_moves(position_key, min_count)) {
            if (contains(legal_moves, move)) {
                excluded.insert(move);
                ++trace.reused_refutations;
            }
        }
    }

    // 手そのものが反証された手。説明だけが弱かった手はここに入れない。
    std::set<std::string> refuted = excluded;
    // 期限切れや提案切れの時に best-so-far を選ぶための、合法な提案の記録。
    std::vector<Proposal> seen;
    auto consider = [&](const Proposal& proposal) {
        if (contains(legal_moves, proposal.move))
            seen.push_back(proposal);
    };

    // Explanation Reject / Move Reject / 説明不能 の3通りの結果。
    enum class Step { Accept, RejectToWorker };

    // 1提案について、説明・検証・反証を行い、採用か突き返しを決める。
    auto debate_one = [&](const Proposal& proposal) -> Step {
        std::vector<CriticReport> history;
        std::size_t explanation_rejects = 0;
        charge(config_.cost_per_call);
        Explanation explanation = explainer_->explain(proposal, history);

        while (true) {
            if (explanation.cannot_justify) {
                // 根拠を作れない手は、説明の欠陥ではなく手の選び方の問題として Worker へ戻す。
                ++trace.worker_rejects;
                trace.failures.push_back(FailureKind::WorkerUnjustifiable);
                return Step::RejectToWorker;
            }

            // claimごとに道具で確かめる。言語だけの根拠は検証として数えない。
            std::vector<ClaimCheck> checks;
            std::vector<std::string> failing_ids;
            for (const Claim& claim : explanation.claims) {
                std::vector<ClaimCheck> per_claim;
                for (const VerificationTool tool : tools_for(claim.kind)) {
                    charge(config_.cost_per_call);
                    ClaimCheck check = verifier_->verify(position_key, proposal.move, claim, tool);
                    // 道具の申告に依らず、どの claim の・どの道具の結果かを記録側で固定する。
                    check.claim_id = claim.id;
                    check.tool = tool;
                    per_claim.push_back(check);
                }
                const ClaimStatus status = aggregate_claim_status(per_claim);
                // 反駁された claim は常に問題。必須の claim が未検証でも採用しない。
                if (status == ClaimStatus::Refuted || (claim.load_bearing && status == ClaimStatus::Unverified))
                    failing_ids.push_back(claim.id);
                checks.insert(checks.end(), per_claim.begin(), per_claim.end());
            }

            charge(config_.cost_per_call);
            CriticReport report = critic_->attack(proposal, explanation, checks);
            ++trace.rounds;

            // 反証の筋も反例も無い手の否定は、手が危険だと示していないので説明の欠陥に格下げする。
            if (report.verdict == CriticVerdict::MoveFlaw && report.refutation_line.empty() &&
                report.counterexample.empty()) {
                report.verdict = CriticVerdict::ExplanationFlaw;
                report.refutation_line = "反証の根拠が無い手の否定です";
            }

            const std::vector<std::string> problems = validate_explanation(explanation);
            if (report.verdict == CriticVerdict::Accept && !problems.empty()) {
                // 共通形が崩れた説明は、Criticが通しても採用しない。
                report.verdict = CriticVerdict::ExplanationFlaw;
                report.refutation_line = problems.front();
            }

            if (report.verdict == CriticVerdict::Accept && !failing_ids.empty()) {
                // 反証が見つからなくても、検証で支持されない必須の claim は説明の欠陥として扱う。
                report.verdict = CriticVerdict::ExplanationFlaw;
                report.failing_claim_ids = failing_ids;
                if (report.refutation_line.empty())
                    report.refutation_line = "非言語の検証で支持されない claim があります";
            }

            if (report.verdict == CriticVerdict::Accept) {
                if (explanation_rejects > 0 || trace.worker_rejects > 0 || trace.move_rejects > 0)
                    ++trace.corrections;
                return Step::Accept;
            }

            ++trace.critic_refutations;
            if (report.verdict == CriticVerdict::MoveFlaw) {
                // 手そのものの危険は Move Reject。説明を直しても手は救えないので Worker へ戻し、反例を記憶する。
                ++trace.move_rejects;
                refuted.insert(proposal.move);
                trace.failures.push_back(FailureKind::WrongMovePersuasiveReason);
                if (memory_ != nullptr) {
                    FailureRecord record;
                    record.pattern_key = position_key;
                    record.move = proposal.move;
                    record.kind = FailureKind::WrongMovePersuasiveReason;
                    record.refutation_line = report.refutation_line;
                    record.counterexample = report.counterexample;
                    record.final_result = "reject_to_worker";
                    memory_->add(record);
                }
                return Step::RejectToWorker;
            }

            // 説明の欠陥は Explanation Reject。Explainer に作り直させるが、上限があり無限の口論にはしない。
            ++trace.explanation_rejects;
            ++explanation_rejects;
            const bool refuted_claim = std::any_of(checks.begin(), checks.end(), [](const ClaimCheck& check) {
                return check.status == ClaimStatus::Refuted;
            });
            trace.failures.push_back(refuted_claim ? FailureKind::ExplainerHallucination
                                                   : FailureKind::ExplanationNotFaithful);
            history.push_back(report);
            if (explanation_rejects >= rounds_limit) {
                // 上限に達した口論は決着させず、手を Worker へ戻す。
                ++trace.worker_rejects;
                trace.failures.push_back(FailureKind::DebateLoop);
                return Step::RejectToWorker;
            }
            charge(config_.cost_per_call);
            explanation = explainer_->explain(proposal, history);
        }
    };

    // 期限・提案切れの時の決め方。反証されていない提案の最善、次に未除外の合法手、次に未反証の合法手を選ぶ。
    auto fallback = [&]() {
        const Proposal* best = nullptr;
        for (const Proposal& proposal : seen) {
            if (refuted.count(proposal.move) == 0 && (best == nullptr || proposal.value > best->value))
                best = &proposal;
        }
        if (best != nullptr) {
            result.decision = DecisionKind::FallbackBestSoFar;
            result.move = best->move;
            return;
        }
        result.decision = DecisionKind::FallbackFirstLegal;
        for (const std::set<std::string>* avoided : {&excluded, &refuted}) {
            for (const std::string& move : legal_moves) {
                if (avoided->count(move) == 0) {
                    result.move = move;
                    return;
                }
            }
        }
        // 全ての合法手が反証済みでも、合法手は必ず返す。
        result.move = legal_moves.front();
    };

    try {
        for (std::size_t attempt = 0; attempt < config_.max_worker_attempts; ++attempt) {
            charge(config_.cost_per_call);
            std::optional<Proposal> proposal = worker_->propose(position_key, legal_moves, excluded);
            if (!proposal)
                break;
            ++trace.proposals;
            consider(*proposal);

            // 合法でない手、除外済みの手は根拠を作る前に Worker へ戻す。
            if (!contains(legal_moves, proposal->move) || excluded.count(proposal->move) > 0) {
                ++trace.worker_rejects;
                trace.failures.push_back(FailureKind::WorkerUnjustifiable);
                excluded.insert(proposal->move);
                continue;
            }

            if (debate_one(*proposal) == Step::Accept) {
                result.decision = DecisionKind::Accepted;
                result.move = proposal->move;
                break;
            }
            excluded.insert(proposal->move);
        }
    } catch (const BudgetExhausted&) {
        // 期限切れは途中の結果を捨てず、best-so-far で決める。
        trace.failures.push_back(FailureKind::DeadlineReject);
        result.move.reset();
    }

    if (!result.move)
        fallback();

    trace.first_pass_accepted = result.decision == DecisionKind::Accepted && trace.worker_rejects == 0 &&
                                trace.explanation_rejects == 0 && trace.move_rejects == 0;
    return result;
}

// ---- Critic の選択 ----

void CriticPool::add(CriticSnapshot snapshot) {
    if (snapshot.id.empty() || !snapshot.critic)
        throw std::invalid_argument("Critic の snapshot には識別子と実体が必要です");
    const bool duplicated = std::any_of(snapshots_.begin(), snapshots_.end(),
                                        [&](const CriticSnapshot& item) { return item.id == snapshot.id; });
    if (duplicated)
        throw std::invalid_argument("同じ識別子の Critic が既にあります");
    snapshots_.push_back(std::move(snapshot));
}

std::optional<std::string> CriticPool::pick_for_debate(const std::uint64_t current_generation,
                                                       const std::uint64_t seed) const {
    // 現世代より前の過去世代で、評価専用（held-out）でないものだけを討論に使う。
    std::vector<const CriticSnapshot*> candidates;
    for (const CriticSnapshot& snapshot : snapshots_) {
        if (!snapshot.held_out && snapshot.generation < current_generation)
            candidates.push_back(&snapshot);
    }
    if (candidates.empty())
        return std::nullopt;
    return candidates[seed % candidates.size()]->id;
}

std::optional<std::string> CriticPool::pick_for_promotion(const std::uint64_t seed) const {
    std::vector<const CriticSnapshot*> candidates;
    for (const CriticSnapshot& snapshot : snapshots_) {
        if (snapshot.held_out)
            candidates.push_back(&snapshot);
    }
    if (candidates.empty())
        return std::nullopt;
    return candidates[seed % candidates.size()]->id;
}

std::shared_ptr<CriticPolicy> CriticPool::get(const std::string& id) const {
    for (const CriticSnapshot& snapshot : snapshots_) {
        if (snapshot.id == id)
            return snapshot.critic;
    }
    return nullptr;
}

// ---- Pure/Reference と #323 向けの記録 ----

DebateConfig make_pure_reference_config() {
    DebateConfig config;
    config.mode = DebateMode::OneRound;
    config.max_rounds = 1;
    return config;
}

std::string trace_to_json(const DebateTrace& trace) {
    std::string out = "{";
    out += "\"position_key\":\"" + json_escape(trace.position_key) + "\",";
    out += "\"mode\":\"" + std::string(to_string(trace.mode)) + "\",";
    out += "\"proposals\":" + std::to_string(trace.proposals) + ",";
    out += "\"worker_rejects\":" + std::to_string(trace.worker_rejects) + ",";
    out += "\"explanation_rejects\":" + std::to_string(trace.explanation_rejects) + ",";
    out += "\"move_rejects\":" + std::to_string(trace.move_rejects) + ",";
    out += "\"critic_refutations\":" + std::to_string(trace.critic_refutations) + ",";
    out += "\"corrections\":" + std::to_string(trace.corrections) + ",";
    out += "\"rounds\":" + std::to_string(trace.rounds) + ",";
    out += "\"compute_units\":" + std::to_string(trace.compute_units) + ",";
    out += "\"reused_refutations\":" + std::to_string(trace.reused_refutations) + ",";
    out += std::string("\"first_pass_accepted\":") + (trace.first_pass_accepted ? "true" : "false") + ",";
    out += "\"checkpoint_ids\":" + json_string_array(trace.checkpoint_ids) + ",";
    out += "\"failures\":" + failure_kind_array(trace.failures);
    out += "}";
    return out;
}

} // namespace kadoka::wec
