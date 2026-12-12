#pragma once

#include "frame_state.hpp"

#include <algorithm>

namespace x3fl::recording {
inline bool changed(Word a, Word b) {
    return a != b;
}

inline bool changed(Vec3 a, Vec3 b) {
    return a.x != b.x || a.y != b.y || a.z != b.z;
}

inline bool changed(Quaternion a, Quaternion b) {
    return a.w != b.w || a.x != b.x || a.y != b.y || a.z != b.z;
}

inline bool changed(const Basis& a, const Basis& b) {
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned j = 0; j < 3; ++j) {
            if (a.rows[i][j] != b.rows[i][j]) {
                return true;
            }
        }
    }
    return false;
}

template <std::size_t N> bool changed(const std::array<Word, N>& a, const std::array<Word, N>& b) {
    return a != b;
}

inline bool changed(const std::string& a, const std::string& b) {
    // ORIGINAL_BEHAVIOR: The capture cache owns a copy, yet the original tests string pointer identity.
    return !a.empty() || !b.empty();
}

inline bool changed(const std::optional<std::string>& a, const std::optional<std::string>& b) {
    return a.has_value() || b.has_value();
}

inline bool changed(const std::vector<Word>& a, const std::vector<Word>& b) {
    // ORIGINAL_BUG: Per-emitter timestamps are refreshed only when the emitter count changes.
    return a.size() != b.size();
}

inline void writeField(save::Writer& out, Word v) {
    out.u32(v);
}

inline void readField(save::Reader& in, Word& v) {
    v = static_cast<Word>(in.u32());
}

inline void writeField(save::Writer& out, Vec3 v) {
    out.u32(v.x);
    out.u32(v.y);
    out.u32(v.z);
}

inline void readField(save::Reader& in, Vec3& v) {
    readField(in, v.x);
    readField(in, v.y);
    readField(in, v.z);
}

inline void writeField(save::Writer& out, Quaternion v) {
    out.u32(v.w);
    out.u32(v.x);
    out.u32(v.y);
    out.u32(v.z);
}

inline void readField(save::Reader& in, Quaternion& v) {
    readField(in, v.w);
    readField(in, v.x);
    readField(in, v.y);
    readField(in, v.z);
}

inline void writeField(save::Writer& out, const Basis& v) {
    for (const auto& row : v.rows) {
        for (unsigned j = 0; j < 3; ++j) {
            out.u32(row[j]);
        }
    }
}

inline void readField(save::Reader& in, Basis& v) {
    for (auto& row : v.rows) {
        for (unsigned j = 0; j < 3; ++j) {
            readField(in, row[j]);
        }
    }
}

template <std::size_t N> void writeField(save::Writer& out, const std::array<Word, N>& v) {
    for (Word x : v) {
        out.u32(x);
    }
}

template <std::size_t N> void readField(save::Reader& in, std::array<Word, N>& v) {
    for (Word& x : v) {
        readField(in, x);
    }
}

inline void writeField(save::Writer& out, const std::string& value) {
    auto s = std::string_view(value.c_str());
    out.u32(out.checkedSize(s.size()));
    out.cookie(s);
}

// B3D_ReadReplayString. Linux 0x0806d710 | Windows inlined in 0x0048fa90
inline void readField(save::Reader& in, std::string& value) {
    value.clear();
    auto n = in.u32();
    while (n && in.good()) {
        unsigned count = std::min(n, 65536u);
        auto bytes = in.bytes(count);
        if (!bytes.empty()) {
            value.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }
        n -= count;
    }
    if (auto end = value.find('\0'); end != value.npos) {
        value.resize(end);
    }
}

inline void writeField(save::Writer& out, const std::optional<std::string>& value) {
    if (value) {
        writeField(out, *value);
    } else {
        out.u32(0);
    }
}

inline void readField(save::Reader& in, std::optional<std::string>& value) {
    std::string text;
    readField(in, text);
    if (text.empty()) {
        value.reset();
    } else {
        value = std::move(text);
    }
}

inline void writeField(save::Writer& out, const std::vector<Word>& times) {
    out.u32(out.checkedCount(times.size()));
    for (Word time : times) {
        out.u32(time);
    }
}

inline void readField(save::Reader& in, std::vector<Word>& times) {
    times.clear();
    for (Word n = static_cast<Word>(in.u32()); n > 0 && in.good(); --n) {
        times.push_back(static_cast<Word>(in.u32()));
    }
}

template <class T> unsigned differences(const T& before, const T& after) {
    unsigned mask = 0;
    T::fields([&](unsigned flag, auto field) {
        if (changed(before.*field, after.*field)) {
            mask |= flag;
        }
    });
    return mask;
}

template <class T>
void writeDelta(save::Writer& out, std::string_view tag, Word id, unsigned mask, const T& current) {
    out.cookie(tag);
    out.u32(id);
    out.u32(mask);
    T::fields([&](unsigned flag, auto field) {
        if (mask & flag) {
            writeField(out, current.*field);
        }
    });
}

template <class T> void readDelta(save::Reader& in, unsigned mask, T& current) {
    T::fields([&](unsigned flag, auto field) {
        if (mask & flag) {
            readField(in, current.*field);
        }
    });
}

template <class T> T& entry(system::HashTable<T>& table, Word key) {
    if (auto* found = table.find(key)) {
        return *found;
    }
    table.add(key, {});
    return *table.find(key);
}
} // namespace x3fl::recording
