#pragma once

#include "story/execution.hpp"

#include <deque>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace x3fl::story::aot {

// Relative PCs let different Story locations share a function. The emitter
// marks relocatable literals as @value@. Only differing values need storage.
class Sharing {
public:
    Sharing() = default;

    Sharing(const Sharing&) = delete;
    Sharing& operator=(const Sharing&) = delete;

    std::size_t add(std::string name, std::string body, PC base, bool hot);
    void emit(std::vector<std::ostringstream>& parts, std::ostream& image);

    // Available once emit() has assigned offsets into the constant pool.
    const std::string& reference(std::size_t index) const {
        return references.at(index);
    }

    std::size_t functionCount() const {
        return functions.size();
    }

private:
    struct Instance {
        std::size_t index;
        PC base;
        std::vector<PC> literals;
    };

    struct Function {
        std::string name;
        std::string body;
        std::vector<Instance> instances;
        bool hot = false;
    };

    std::deque<Function> functions; // Keeps the body views stable across insertions.
    std::unordered_map<std::string_view, std::size_t> byBody;
    std::vector<std::string> references;
};

} // namespace x3fl::story::aot
