#include "sharing.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace x3fl::story::aot {

std::size_t Sharing::add(std::string name, std::string body, PC base, bool hot) {
    std::vector<PC> literals;
    std::string pattern;
    pattern.reserve(body.size());
    std::string_view rest(body);
    for (auto pos = rest.find('@'); pos != rest.npos; pos = rest.find('@')) {
        pattern.append(rest.substr(0, pos + 1));
        rest.remove_prefix(pos + 1);
        auto end = rest.data() + rest.size();
        auto [p, ec] = std::from_chars(rest.data(), end, literals.emplace_back());
        if (ec != std::errc{} || p == end || *p != '@') {
            throw std::logic_error("invalid relocatable value in " + name);
        }
        rest.remove_prefix(p + 1 - rest.data());
    }
    pattern.append(rest);

    auto id = functions.size();
    if (auto found = byBody.find(pattern); found != byBody.end()) {
        id = found->second;
    } else {
        functions.push_back({std::move(name), std::move(pattern), {}});
        byBody.emplace(functions.back().body, id);
    }
    auto index = references.size();
    functions[id].hot |= hot;
    functions[id].instances.push_back({index, base, std::move(literals)});
    references.emplace_back();
    return index;
}

void Sharing::emit(std::vector<std::ostringstream>& parts, std::ostream& image) {
    std::size_t offset = 0;
    std::size_t hot = 0, cold = 0;
    const auto fast = std::min<std::size_t>(8, parts.size() - 1);
    for (const auto& function : functions) {
        auto& out = parts[fast && function.hot ? hot++ % fast : fast + cold++ % (parts.size() - fast)];
        out << "PC " << function.name << "(Execution& s,PC pc,PC base,const PC* constants)";
        std::string_view body(function.body);
        std::vector<std::size_t> parameters;
        const auto& literals = function.instances.front().literals;
        for (std::size_t i = 0; i < literals.size(); ++i) {
            auto pos = body.find('@');
            out << body.substr(0, pos);
            body.remove_prefix(pos + 1);
            if (std::ranges::all_of(function.instances, [&](const Instance& instance) {
                    return instance.literals[i] == literals[i];
                })) {
                out << literals[i] << 'u';
            } else {
                out << "constants[" << parameters.size() << ']';
                parameters.push_back(i);
            }
        }
        out << body << '\n';
        if (!offset && !parameters.empty()) {
            image << "static constexpr PC pool[]={\n";
        }
        for (const auto& instance : function.instances) {
            auto pointer = parameters.empty() ? "nullptr" : "pool+" + std::to_string(offset);
            references[instance.index] =
                "{" + function.name + "," + std::to_string(instance.base) + "u," + pointer + "}";
            for (auto i : parameters) {
                image << instance.literals[i] << "u,";
                ++offset;
            }
            if (!parameters.empty()) {
                image << '\n';
            }
        }
    }
    if (offset) {
        image << "};\n";
    }
    for (const auto& function : functions) {
        image << "PC " << function.name << "(Execution&,PC,PC,const PC*);\n";
    }
}

} // namespace x3fl::story::aot
