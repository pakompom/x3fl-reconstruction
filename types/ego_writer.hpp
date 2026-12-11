#pragma once
#include "../save/stream.hpp"
#include "ego_reader.hpp"

#include <ostream>

namespace x3fl::types {

// EGOFile emits the same fields as semicolon-delimited text or as big-endian binary values.
class EgoWriter {
public:
    explicit EgoWriter(std::ostream& destination, bool binary = false, bool compact = false);

    bool good() const {
        return out_.good();
    }

    void string(std::string_view value);
    void integer(std::int32_t value);
    void shortInteger(std::int16_t value);
    void floating(float value, unsigned precision = 6);
    void fixed(std::int32_t value, unsigned precision = 6);
    void namedInteger(std::int32_t value, Names names);
    void byteFlags(std::uint8_t value, Names names = {});
    void shortFlags(std::uint16_t value, Names names = {});
    void dwordFlags(std::uint32_t value, Names names = {});
    void text(std::string_view value);
    void binaryMarker(std::string_view marker);

private:
    void token(std::string_view value);
    void flags(std::uint32_t value, unsigned width, Names names);
    save::Writer out_;
    bool binary_;
    bool compact_;
};
} // namespace x3fl::types
