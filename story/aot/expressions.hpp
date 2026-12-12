#pragma once

#include "story/execution.hpp"

#include <map>
#include <ostream>
#include <string>
#include <vector>

namespace x3fl::story::aot {

std::string binaryExpression(std::ostream& out, Opcode op, const std::string& a, const std::string& b,
                             const std::string& failure);
bool emitLoop(std::ostream& out, std::span<const Instruction> code, PC base, std::vector<bool>& entry,
              std::vector<bool>& candidates);

// Leaf and short-circuit paths can answer a dynamic call without constructing a Story frame.
std::string scalarMethod(std::span<const Instruction> code, unsigned arity, const std::string& name,
                         const std::map<PC, std::string>& direct);

// Compile each common scalar expression shape once. Slots and integer
// constants become parameters, control flow stays in the calling region.
class Expressions {
    std::map<std::string, unsigned> functions;
    std::ostream& header;
    std::ostream& source;

public:
    Expressions(std::ostream& header, std::ostream& source) : header(header), source(source) {}

    unsigned emit(std::ostream& out, std::span<const Instruction> block);
};
} // namespace x3fl::story::aot
