#pragma once

#include "story/runtime.hpp"
#include "system/hash_table.hpp"

namespace x3fl::story {

class RegexpCompiler;
class RegexpMatch;

// ERegexp uses a byte-oriented expression language and retains ten captures for SE_RegSub.
class Regexp {
public:
    static std::optional<Regexp> compile(std::string_view expression);
    bool execute(std::string_view subject);
    std::size_t measureReplacement(std::string_view replacement) const;
    std::string substitute(std::string_view replacement) const;
    std::string substituteGlobal(std::string_view subject, std::string_view replacement);

private:
    friend class RegexpCompiler;
    friend class RegexpMatch;
    std::vector<std::uint8_t> code_;
    std::string required_;
    char first_ = 0;
    bool anchored_ = false;
    std::array<std::string, 10> captures_;
    std::size_t matchEnd_ = 0;
};

class RegexpRegistry {
public:
    void clearLocation() {
        programs_.clearEntries();
    }

    std::optional<NativeResult> dispatch(const Program& program, std::uint16_t command,
                                         std::span<const Value> args);

private:
    system::HashTable<Regexp> programs_;
};

} // namespace x3fl::story
