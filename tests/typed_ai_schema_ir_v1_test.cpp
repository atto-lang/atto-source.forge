// Forge consumes the shared typed AI schema IR
// (atto-common-source/tools/typed-ai-schema-ir): a canonical
// descriptor JSON is parsed, its FNV-1a digest recomputed and
// matched, and its fields lowered into a decoder Plan. The golden
// vector below is the IR crate's: age/name/active, version 1,
// digest d5bca124da619f88. Host-only, no allocation.
#include "atto/ai/schema_ir_v1.hpp"
#include <cstdlib>
#include <cstdio>
#include <new>
#include <cstring>
using namespace atto::ai;
static bool forbid_alloc = false;
void* operator new(std::size_t n) {
    if (forbid_alloc) std::abort();
    if (auto p = std::malloc(n)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
static unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "failed line %d: %s\n", __LINE__, #x); std::abort(); } } while (false)

static constexpr std::string_view golden =
    R"({"ir":"atto-typed-ai-schema-ir/v1","version":1,"digest":"d5bca124da619f88","limits":{"max_fields":32,"max_name":64,"max_string":1024,"max_input":16384,"max_prompt":8192,"max_chunks":128,"max_attempts":8,"max_deadline_ms":60000},"fields":[{"name":"age","kind":"integer"},{"name":"name","kind":"string"},{"name":"active","kind":"boolean"}]})";
static constexpr std::string_view good = R"({"name":"Alice","active":true,"age":42})";

static void replace_into(std::string_view text, std::string_view from, std::string_view to,
                         char* buffer, std::size_t& length) {
    const std::size_t at = text.find(from);
    CHECK(at != std::string_view::npos);
    length = 0;
    for (std::size_t i = 0; i < at; ++i) buffer[length++] = text[i];
    for (char c : to) buffer[length++] = c;
    for (std::size_t i = at + from.size(); i < text.size(); ++i) buffer[length++] = text[i];
    buffer[length] = '\0';
}

int main() {
    forbid_alloc = true;
    Descriptor descriptor{};
    CHECK(parse_descriptor_json(golden, descriptor) == Status::ok);
    CHECK(descriptor.count == 3);
    CHECK(descriptor.fields[0].view() == "age" && descriptor.fields[0].kind == Kind::integer);
    CHECK(descriptor.fields[1].view() == "name" && descriptor.fields[1].kind == Kind::string);
    CHECK(descriptor.fields[2].view() == "active" && descriptor.fields[2].kind == Kind::boolean);
    CHECK(std::string_view(descriptor.digest_hex.data(), descriptor.digest_hex.size()) == "d5bca124da619f88");
    CHECK(descriptor.limits.max_input == 16384 && descriptor.limits.max_deadline_ms == 60000);

    // The descriptor lowers into a decoder Plan that decodes the
    // example record, in declaration order.
    Field fields[schema_ir_max_fields]{};
    CHECK(descriptor_to_fields(descriptor, fields) == 3);
    const Plan plan(fields, 3);
    Record out{};
    CHECK(decode(good, plan, false, out) == Status::ok);
    CHECK(out.count == 3 && out.values[0].integer == 42 && out.values[2].boolean);
    CHECK(std::string_view(out.values[1].string.data(), out.values[1].length) == "Alice");

    // A failed parse leaves the output descriptor unchanged.
    Descriptor sentinel{};
    sentinel.count = 99;
    char buffer[1024]{};
    std::size_t length = 0;
    replace_into(golden, "d5bca124da619f88", "d5bca124da619f89", buffer, length);
    CHECK(parse_descriptor_json(std::string_view(buffer, length), sentinel) == Status::schema);
    CHECK(sentinel.count == 99);
    replace_into(golden, "\"version\":1", "\"version\":2", buffer, length);
    CHECK(parse_descriptor_json(std::string_view(buffer, length), sentinel) == Status::schema);
    replace_into(golden, "\"max_input\":16384", "\"max_input\":16383", buffer, length);
    CHECK(parse_descriptor_json(std::string_view(buffer, length), sentinel) == Status::schema);
    replace_into(golden, "\"kind\":\"string\"", "\"kind\":\"float\"", buffer, length);
    CHECK(parse_descriptor_json(std::string_view(buffer, length), sentinel) == Status::schema);
    replace_into(golden, "\"name\":\"name\"", "\"name\":\"Age\"", buffer, length);
    CHECK(parse_descriptor_json(std::string_view(buffer, length), sentinel) == Status::schema);
    replace_into(golden, "\"name\":\"active\"", "\"name\":\"age\"", buffer, length);
    CHECK(parse_descriptor_json(std::string_view(buffer, length), sentinel) == Status::schema);
    CHECK(sentinel.count == 99);

    // Structural rejections: trailing data, empty fields, wrong IR id.
    {
        std::size_t i = 0;
        for (char c : golden) buffer[i++] = c;
        buffer[i++] = 'x';
        CHECK(parse_descriptor_json(std::string_view(buffer, i), sentinel) != Status::ok);
    }
    CHECK(parse_descriptor_json(R"({"ir":"atto-typed-ai-schema-ir/v1","version":1,"digest":"0000000000000000","limits":{"max_fields":32,"max_name":64,"max_string":1024,"max_input":16384,"max_prompt":8192,"max_chunks":128,"max_attempts":8,"max_deadline_ms":60000},"fields":[]})", sentinel) == Status::schema);
    CHECK(parse_descriptor_json(R"({"ir":"other/v1","version":1,"digest":"d5bca124da619f88","limits":{"max_fields":32,"max_name":64,"max_string":1024,"max_input":16384,"max_prompt":8192,"max_chunks":128,"max_attempts":8,"max_deadline_ms":60000},"fields":[{"name":"age","kind":"integer"}]})", sentinel) == Status::schema);
    CHECK(sentinel.count == 99);

    // Field order is part of the digest: swapping two fields must
    // fail even though the same fields are present.
    {
        std::string_view swapped =
            R"({"ir":"atto-typed-ai-schema-ir/v1","version":1,"digest":"d5bca124da619f88","limits":{"max_fields":32,"max_name":64,"max_string":1024,"max_input":16384,"max_prompt":8192,"max_chunks":128,"max_attempts":8,"max_deadline_ms":60000},"fields":[{"name":"name","kind":"string"},{"name":"age","kind":"integer"},{"name":"active","kind":"boolean"}]})";
        CHECK(parse_descriptor_json(swapped, sentinel) == Status::schema);
    }
    std::fprintf(stderr, "typed_ai_schema_ir_v1: %u checks passed\n", checks);
    return 0;
}
