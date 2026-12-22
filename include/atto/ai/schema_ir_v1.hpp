#pragma once
// Consumer for the shared typed AI schema IR
// (atto-common-source/tools/typed-ai-schema-ir).
//
// A descriptor is the canonical JSON emitted by the IR crate:
//   {"ir":"atto-typed-ai-schema-ir/v1","version":1,"digest":"<16 hex>",
//    "limits":{...},"fields":[{"name":"age","kind":"integer"},...]}
// parse_descriptor_json validates the shape, the reference limits,
// field names and kinds, and recomputes the FNV-1a digest over the
// canonical text encoding before accepting anything. On failure the
// output descriptor is left unchanged. No heap allocation, no
// recursion: fixed-size arrays only, matching typed_decode_v1.hpp.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include "atto/ai/typed_decode_v1.hpp"

namespace atto::ai {
inline constexpr std::size_t schema_ir_max_fields = 32;
inline constexpr std::size_t schema_ir_max_name = 64;
inline constexpr std::uint32_t schema_ir_version = 1;
inline constexpr std::string_view schema_ir_id = "atto-typed-ai-schema-ir/v1";

struct SchemaField {
    std::array<char, schema_ir_max_name> name{};
    std::size_t length{};
    Kind kind{Kind::integer};
    std::string_view view() const { return std::string_view(name.data(), length); }
};

struct SchemaLimits {
    std::uint64_t max_fields{};
    std::uint64_t max_name{};
    std::uint64_t max_string{};
    std::uint64_t max_input{};
    std::uint64_t max_prompt{};
    std::uint64_t max_chunks{};
    std::uint64_t max_attempts{};
    std::uint64_t max_deadline_ms{};
};

struct Descriptor {
    std::array<SchemaField, schema_ir_max_fields> fields{};
    std::size_t count{};
    std::array<char, 16> digest_hex{};
    SchemaLimits limits{};
};

inline bool schema_ir_valid_name(std::string_view name) {
    if (name.empty() || name.size() > schema_ir_max_name) return false;
    if (!alpha(name.front())) return false;
    for (char c : name) {
        if (!alpha(c) && !digit(c) && c != '_') return false;
    }
    return true;
}

inline bool schema_ir_kind_from_name(std::string_view name, Kind& out) {
    if (name == "integer") { out = Kind::integer; return true; }
    if (name == "boolean") { out = Kind::boolean; return true; }
    if (name == "string") { out = Kind::string; return true; }
    return false;
}

inline std::string_view schema_ir_kind_name(Kind kind) {
    switch (kind) {
        case Kind::integer: return "integer";
        case Kind::boolean: return "boolean";
        case Kind::string: return "string";
    }
    return "integer";
}

inline std::uint8_t schema_ir_kind_discriminant(Kind kind) {
    switch (kind) {
        case Kind::integer: return 0;
        case Kind::boolean: return 1;
        case Kind::string: return 2;
    }
    return 0;
}

namespace detail {
struct CanonicalBuffer {
    std::array<char, 4096> bytes{};
    std::size_t length{};
    bool append(std::string_view text) {
        if (length + text.size() > bytes.size()) return false;
        for (char c : text) bytes[length++] = c;
        return true;
    }
    bool append_u64(std::uint64_t value) {
        char digits[20]{};
        std::size_t n = 0;
        do {
            digits[n++] = static_cast<char>('0' + (value % 10u));
            value /= 10u;
        } while (value != 0);
        for (std::size_t i = n; i-- > 0;) {
            if (!append(std::string_view(&digits[i], 1))) return false;
        }
        return true;
    }
};

inline bool canonical_bytes(const Descriptor& descriptor, CanonicalBuffer& out) {
    if (!out.append(schema_ir_id)) return false;
    if (!out.append("\n")) return false;
    if (!out.append("version=")) return false;
    if (!out.append_u64(schema_ir_version)) return false;
    if (!out.append("\n")) return false;
    for (std::size_t i = 0; i < descriptor.count; ++i) {
        const SchemaField& field = descriptor.fields[i];
        if (!out.append_u64(static_cast<std::uint64_t>(field.length))) return false;
        if (!out.append(":")) return false;
        if (!out.append(field.view())) return false;
        if (!out.append("=")) return false;
        if (!out.append_u64(schema_ir_kind_discriminant(field.kind))) return false;
        if (!out.append("\n")) return false;
    }
    if (!out.append("limits=")) return false;
    const SchemaLimits& l = descriptor.limits;
    if (!out.append_u64(l.max_fields)) return false;
    if (!out.append(",")) return false;
    if (!out.append_u64(l.max_name)) return false;
    if (!out.append(",")) return false;
    if (!out.append_u64(l.max_string)) return false;
    if (!out.append(",")) return false;
    if (!out.append_u64(l.max_input)) return false;
    if (!out.append(",")) return false;
    if (!out.append_u64(l.max_prompt)) return false;
    if (!out.append(",")) return false;
    if (!out.append_u64(l.max_chunks)) return false;
    if (!out.append(",")) return false;
    if (!out.append_u64(l.max_attempts)) return false;
    if (!out.append(",")) return false;
    if (!out.append_u64(l.max_deadline_ms)) return false;
    if (!out.append("\n")) return false;
    return true;
}

inline void fnv1a_hex(std::string_view bytes, std::array<char, 16>& out) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (char c : bytes) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(c));
        hash *= 0x100000001b3ULL;
    }
    const char* hex = "0123456789abcdef";
    for (std::size_t i = 0; i < 16; ++i) {
        const std::uint64_t shift = static_cast<std::uint64_t>(60 - 4 * i);
        out[i] = hex[(hash >> shift) & 0xfu];
    }
}

struct JsonCursor {
    std::string_view input;
    std::size_t pos{};
    char peek() const { return pos < input.size() ? input[pos] : '\0'; }
    void ws() {
        while (pos < input.size() &&
               (peek() == ' ' || peek() == '\t' || peek() == '\r' || peek() == '\n')) {
            ++pos;
        }
    }
    bool take(char c) {
        ws();
        if (peek() != c) return false;
        ++pos;
        return true;
    }
    bool expect_key(std::string_view key) {
        if (!take('"')) return false;
        if (input.substr(pos, key.size()) != key) return false;
        pos += key.size();
        return take('"') && take(':');
    }
    // Canonical descriptors contain no escapes in any string value
    // (snake_case names, hex digest, IR id); reject backslashes.
    bool string_into(std::array<char, schema_ir_max_name>& out, std::size_t& length) {
        if (!take('"')) return false;
        length = 0;
        while (pos < input.size() && peek() != '"') {
            const char c = peek();
            if (c == '\\' || static_cast<unsigned char>(c) < 0x20u) return false;
            if (length >= out.size()) return false;
            out[length++] = c;
            ++pos;
        }
        return pos < input.size() && take('"');
    }
    bool string_equals(std::string_view expected) {
        if (!take('"')) return false;
        if (input.substr(pos, expected.size()) != expected) return false;
        pos += expected.size();
        return take('"');
    }
    bool number(std::uint64_t& out) {
        ws();
        if (!digit(peek())) return false;
        std::uint64_t value = 0;
        while (digit(peek())) {
            const std::uint64_t d = static_cast<std::uint64_t>(peek() - '0');
            if (value > (UINT64_MAX - d) / 10u) return false;
            value = value * 10u + d;
            ++pos;
        }
        out = value;
        return true;
    }
};
} // namespace detail

// Parse and validate a canonical descriptor. On success `out` holds
// the descriptor and its digest has been recomputed and matched.
// On any failure `out` is left unchanged.
inline Status parse_descriptor_json(std::string_view json, Descriptor& out) {
    detail::JsonCursor cursor{json, 0};
    Descriptor parsed{};
    if (!cursor.take('{')) return Status::syntax;
    if (!cursor.expect_key("ir")) return Status::syntax;
    if (!cursor.string_equals(schema_ir_id)) return Status::schema;
    if (!cursor.take(',')) return Status::syntax;
    if (!cursor.expect_key("version")) return Status::syntax;
    std::uint64_t version = 0;
    if (!cursor.number(version) || version != schema_ir_version) return Status::schema;
    if (!cursor.take(',')) return Status::syntax;
    if (!cursor.expect_key("digest")) return Status::syntax;
    {
        std::array<char, schema_ir_max_name> digest{};
        std::size_t length = 0;
        if (!cursor.string_into(digest, length) || length != 16) return Status::schema;
        for (std::size_t i = 0; i < length; ++i) {
            const char c = digest[i];
            if (!digit(c) && !(c >= 'a' && c <= 'f')) return Status::schema;
        }
        parsed.digest_hex = std::array<char, 16>{};
        for (std::size_t i = 0; i < 16; ++i) parsed.digest_hex[i] = digest[i];
    }
    if (!cursor.take(',')) return Status::syntax;
    if (!cursor.expect_key("limits")) return Status::syntax;
    if (!cursor.take('{')) return Status::syntax;
    std::uint64_t* limit_values[8] = {
        &parsed.limits.max_fields, &parsed.limits.max_name, &parsed.limits.max_string,
        &parsed.limits.max_input, &parsed.limits.max_prompt, &parsed.limits.max_chunks,
        &parsed.limits.max_attempts, &parsed.limits.max_deadline_ms,
    };
    const char* limit_keys[8] = {"max_fields", "max_name", "max_string", "max_input",
                                 "max_prompt", "max_chunks", "max_attempts", "max_deadline_ms"};
    for (std::size_t i = 0; i < 8; ++i) {
        if (!cursor.expect_key(limit_keys[i])) return Status::syntax;
        if (!cursor.number(*limit_values[i])) return Status::syntax;
        if (i + 1 < 8 && !cursor.take(',')) return Status::syntax;
    }
    if (!cursor.take('}')) return Status::syntax;
    if (parsed.limits.max_fields != 32 || parsed.limits.max_name != 64 ||
        parsed.limits.max_string != 1024 || parsed.limits.max_input != 16384 ||
        parsed.limits.max_prompt != 8192 || parsed.limits.max_chunks != 128 ||
        parsed.limits.max_attempts != 8 || parsed.limits.max_deadline_ms != 60000) {
        return Status::schema;
    }
    if (!cursor.take(',')) return Status::syntax;
    if (!cursor.expect_key("fields")) return Status::syntax;
    if (!cursor.take('[')) return Status::syntax;
    cursor.ws();
    if (cursor.peek() == ']') return Status::schema; // empty descriptor
    while (true) {
        if (parsed.count >= schema_ir_max_fields) return Status::schema;
        if (!cursor.take('{')) return Status::syntax;
        if (!cursor.expect_key("name")) return Status::syntax;
        SchemaField field{};
        if (!cursor.string_into(field.name, field.length)) return Status::syntax;
        if (!schema_ir_valid_name(field.view())) return Status::schema;
        for (std::size_t j = 0; j < parsed.count; ++j) {
            if (parsed.fields[j].view() == field.view()) return Status::schema;
        }
        if (!cursor.take(',')) return Status::syntax;
        if (!cursor.expect_key("kind")) return Status::syntax;
        {
            std::array<char, schema_ir_max_name> kind_text{};
            std::size_t length = 0;
            if (!cursor.string_into(kind_text, length)) return Status::syntax;
            if (!schema_ir_kind_from_name(std::string_view(kind_text.data(), length), field.kind)) {
                return Status::schema;
            }
        }
        if (!cursor.take('}')) return Status::syntax;
        parsed.fields[parsed.count++] = field;
        if (!cursor.take(',')) break;
    }
    if (!cursor.take(']')) return Status::syntax;
    if (!cursor.take('}')) return Status::syntax;
    cursor.ws();
    if (cursor.pos != cursor.input.size()) return Status::syntax;
    detail::CanonicalBuffer canonical{};
    if (!detail::canonical_bytes(parsed, canonical)) return Status::schema;
    std::array<char, 16> recomputed{};
    detail::fnv1a_hex(std::string_view(canonical.bytes.data(), canonical.length), recomputed);
    if (recomputed != parsed.digest_hex) return Status::schema;
    out = parsed;
    return Status::ok;
}

// Convert a validated descriptor into decoder fields. The returned
// string_views borrow from `descriptor`, which must outlive the Plan.
inline std::size_t descriptor_to_fields(const Descriptor& descriptor, Field* out) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < descriptor.count && count < schema_ir_max_fields; ++i) {
        out[count].name = descriptor.fields[i].view();
        out[count].kind = descriptor.fields[i].kind;
        ++count;
    }
    return count;
}
} // namespace atto::ai
