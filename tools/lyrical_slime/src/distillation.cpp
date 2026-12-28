#include "kadoka/lyrical_slime/distillation.hpp"

#include <stdexcept>

namespace kadoka::lyrical_slime {

std::vector<float> distill_heads(BoardMobileNet& student, std::span<const shogi::Position> positions,
                                 const DistillationTeacher& teacher, int epochs, float learning_rate) {
    if (epochs < 1) {
        throw std::invalid_argument("epochs は1以上にしてください");
    }
    std::vector<float> losses;
    for (int epoch = 0; epoch < epochs; ++epoch) {
        float total = 0.0f;
        std::size_t used = 0;
        for (const shogi::Position& position : positions) {
            const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
            if (legal.empty()) {
                continue;
            }
            const TeacherTarget target = teacher.teach(position, legal);
            std::vector<std::size_t> indices;
            for (const shogi::Move& move : legal) {
                indices.push_back(action_index(move, position.side_to_move()));
            }
            total += student.train_heads(student.trunk_features(encode_planes(position)), indices, target.policy,
                                         target.value, learning_rate);
            ++used;
        }
        if (used == 0) {
            throw std::invalid_argument("蒸留に使える局面がありません");
        }
        losses.push_back(total / static_cast<float>(used));
    }
    return losses;
}

} // namespace kadoka::lyrical_slime
