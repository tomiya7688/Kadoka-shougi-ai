#include "kadoka/ai_package/position_key.hpp"

#include <array>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::ai_package {

namespace {

// 盤上の駒文字（先手は大文字、後手は小文字、成りは '+' を前置する）
constexpr std::string_view kBoardPieces = "PLNSGBRKplnsgbrk";
// 持駒の正準順（先手の駒種、続けて後手の駒種。玉は持駒にならない）
constexpr std::string_view kHandOrder = "RBGSNLPrbgsnlp";
// 持駒の個数として受け付ける上限（不正な巨大値を弾く）
constexpr int kMaxHandCount = 18;

bool is_promotable(char piece) {
    // 成れる駒種だけを受け付ける（金と玉は成らない）
    switch (piece) {
    case 'P':
    case 'L':
    case 'N':
    case 'S':
    case 'B':
    case 'R':
    case 'p':
    case 'l':
    case 'n':
    case 's':
    case 'b':
    case 'r':
        return true;
    default:
        return false;
    }
}

// 盤面欄を検証する。段数9、各段の升数9、成り記号の直後が成れる駒であることを確認する
void validate_board(std::string_view board) {
    std::size_t ranks = 0;
    int cells = 0;
    bool promote_pending = false;
    for (char c : board) {
        if (c == '/') {
            if (promote_pending || cells != 9) {
                throw std::invalid_argument("SFENの盤面段が不正です");
            }
            ++ranks;
            cells = 0;
            continue;
        }
        if (c >= '1' && c <= '9') {
            if (promote_pending) {
                throw std::invalid_argument("成り記号の後に数字は置けません");
            }
            cells += c - '0';
            if (cells > 9) {
                throw std::invalid_argument("SFENの段の升数が9を超えています");
            }
            continue;
        }
        if (c == '+') {
            if (promote_pending) {
                throw std::invalid_argument("成り記号が連続しています");
            }
            promote_pending = true;
            continue;
        }
        if (kBoardPieces.find(c) == std::string_view::npos) {
            throw std::invalid_argument("SFENの盤面に不明な文字があります");
        }
        if (promote_pending && !is_promotable(c)) {
            throw std::invalid_argument("成れない駒に成り記号が付いています");
        }
        promote_pending = false;
        ++cells;
        if (cells > 9) {
            throw std::invalid_argument("SFENの段の升数が9を超えています");
        }
    }
    // 最後の段を数えて、段数9と各段の升数9を確認する
    if (promote_pending || cells != 9) {
        throw std::invalid_argument("SFENの最後の段が不正です");
    }
    ++ranks;
    if (ranks != 9) {
        throw std::invalid_argument("SFENの盤面は9段である必要があります");
    }
}

// 持駒欄を固定順の正準文字列へ変換する。"-" は持駒なし
std::string canonical_hands(std::string_view hands) {
    if (hands == "-") {
        return "-";
    }
    if (hands.empty()) {
        throw std::invalid_argument("持駒欄が空です");
    }
    std::array<int, kHandOrder.size()> counts{};
    int pending = 0;
    bool has_count = false;
    for (char c : hands) {
        // 個数の桁を読み取る（上限を超える値は不正）
        if (c >= '0' && c <= '9') {
            pending = pending * 10 + (c - '0');
            if (pending > kMaxHandCount) {
                throw std::invalid_argument("持駒の個数が上限を超えています");
            }
            has_count = true;
            continue;
        }
        const std::size_t index = kHandOrder.find(c);
        if (index == std::string_view::npos) {
            throw std::invalid_argument("持駒欄に不明な駒種があります");
        }
        counts[index] += has_count ? pending : 1;
        pending = 0;
        has_count = false;
    }
    if (has_count) {
        throw std::invalid_argument("持駒欄の末尾に駒種がありません");
    }
    std::string result;
    for (std::size_t i = 0; i < counts.size(); ++i) {
        if (counts[i] == 0) {
            continue;
        }
        if (counts[i] > 1) {
            result += std::to_string(counts[i]);
        }
        result += kHandOrder[i];
    }
    return result.empty() ? std::string("-") : result;
}

} // namespace

PositionKey PositionKey::from_sfen(std::string_view sfen) {
    // 空白で欄に分ける（連続する空白や空欄は不正）
    std::array<std::string_view, 4> fields{};
    std::size_t field_count = 0;
    std::size_t start = 0;
    while (true) {
        const std::size_t end = sfen.find(' ', start);
        const std::string_view field =
            sfen.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (field.empty() || field_count >= fields.size()) {
            throw std::invalid_argument("SFENの欄が不正です");
        }
        fields[field_count++] = field;
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    if (field_count < 3) {
        throw std::invalid_argument("SFENは盤面・手番・持駒の3欄が必要です");
    }
    // 手数欄は数字だけを許し、学習キーには含めない
    if (field_count == 4) {
        for (char c : fields[3]) {
            if (c < '0' || c > '9') {
                throw std::invalid_argument("SFENの手数欄が数字ではありません");
            }
        }
    }
    validate_board(fields[0]);
    if (fields[1] != "b" && fields[1] != "w") {
        throw std::invalid_argument("SFENの手番はbまたはwです");
    }
    std::string canonical;
    canonical.reserve(sfen.size());
    canonical += fields[0];
    canonical += ' ';
    canonical += fields[1];
    canonical += ' ';
    canonical += canonical_hands(fields[2]);
    return PositionKey(std::move(canonical));
}

PositionKey::PositionKey(std::string canonical) : canonical_(std::move(canonical)) {}

const std::string& PositionKey::value() const noexcept {
    return canonical_;
}

bool PositionKey::side_to_move_is_black() const noexcept {
    // 正準文字列は「盤面 手番 持駒」なので、最初の空白の次が手番
    const std::size_t turn_pos = canonical_.find(' ');
    return turn_pos != std::string::npos && turn_pos + 1 < canonical_.size() && canonical_[turn_pos + 1] == 'b';
}

} // namespace kadoka::shogi::ai_package
