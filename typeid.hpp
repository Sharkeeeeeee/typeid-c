/*
 * typeid.hpp - Modern C++17 interface for typeid.h.
 * https://github.com/Sharkeeeeeee/typeid-c
 *
 * USAGE
 *   In exactly ONE .cpp file, define TYPEID_IMPLEMENTATION before including:
 *
 *       #define TYPEID_IMPLEMENTATION
 *       #include "typeid.hpp"
 *
 *   Every other file just includes "typeid.hpp". typeid.h must be on the
 *   include path next to this header.
 *
 * EXAMPLE
 *   tid::TypeID id = tid::TypeID::generate("user");
 *   std::cout << id << "\n";                     // user_01h455vb4pex5vsknk084sn02q
 *
 *   struct UserTag { static constexpr std::string_view prefix = "user"; };
 *   using UserID = tid::TypedID<UserTag>;
 *   UserID u = UserID::parse("user_01h455vb4pex5vsknk084sn02q");
 *   // UserID::parse("post_...") throws tid::Error (prefix mismatch)
 *
 * LICENSE
 *   Apache License 2.0. See LICENSE.
 */
#ifndef TYPEID_HPP
#define TYPEID_HPP

#if !defined(__cplusplus) || (__cplusplus < 201703L && (!defined(_MSVC_LANG) || _MSVC_LANG < 201703L))
#error "typeid.hpp requires C++17 or later"
#endif

/* typeid.h is C: keep C-style casts from tripping strict C++ warnings. */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wcast-qual"
#if defined(__clang__)
#pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
#endif
#endif
#include "typeid.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <array>
#include <chrono>
#if defined(__has_include)
#if __has_include(<version>)
#include <version>
#endif
#endif
#if defined(__cpp_impl_three_way_comparison) && defined(__cpp_lib_three_way_comparison)
#include <compare>
#define TYPEID_HPP_HAS_SPACESHIP 1
#endif
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace tid {

/* Error codes, mirroring typeid_err. */
enum class Errc {
    ok = TYPEID_OK,
    null_argument = TYPEID_ERR_NULL,
    invalid_prefix = TYPEID_ERR_PREFIX,
    invalid_suffix = TYPEID_ERR_SUFFIX,
    overflow = TYPEID_ERR_OVERFLOW,
    invalid_uuid = TYPEID_ERR_UUID,
    buffer_too_small = TYPEID_ERR_BUFFER,
    random_failure = TYPEID_ERR_RANDOM,
    prefix_mismatch = TYPEID_ERR_PREFIX_MISMATCH,
};

/* Thrown by the throwing APIs. code() tells you what went wrong. */
class Error : public std::invalid_argument {
public:
    explicit Error(typeid_err err)
        : std::invalid_argument(typeid_strerror(err)), code_(static_cast<Errc>(err)) {}
    Errc code() const noexcept { return code_; }

private:
    Errc code_;
};

using UUIDBytes = std::array<std::uint8_t, 16>;

namespace detail {
/* constexpr version of typeid_prefix_valid, for compile-time checks. */
constexpr bool prefix_valid(std::string_view p) noexcept {
    if (p.empty()) return true;
    if (p.size() > TYPEID_PREFIX_MAX || p.front() == '_' || p.back() == '_') return false;
    for (char c : p)
        if (c != '_' && (c < 'a' || c > 'z')) return false;
    return true;
}

/* A default-constructed or empty std::string_view may have a null data(),
 * which the C API reads as "argument missing". Give it a valid empty string so
 * the caller gets the error that matches the input (invalid suffix/UUID). */
constexpr const char *sv_data(std::string_view s) noexcept {
    return s.data() ? s.data() : "";
}

inline void check(typeid_err err) {
    if (err != TYPEID_OK) throw Error(err);
}

/* Prefixes are at most 63 chars; copy into a NUL-terminated buffer. */
struct PrefixBuf {
    char data[TYPEID_PREFIX_MAX + 1];
    typeid_err err = TYPEID_OK;
    explicit PrefixBuf(std::string_view p) noexcept {
        if (p.size() > TYPEID_PREFIX_MAX || !typeid_prefix_valid(p.data(), p.size())) {
            err = TYPEID_ERR_PREFIX;
            data[0] = '\0';
            return;
        }
        if (!p.empty()) std::memcpy(data, p.data(), p.size());
        data[p.size()] = '\0';
    }
};
} // namespace detail

/* A TypeID: a type prefix plus a UUID. Cheap to copy (80 bytes). */
class TypeID {
public:
    /* The nil TypeID: empty prefix, all-zero UUID. */
    TypeID() noexcept : raw_{} {}

    /* Wrap a C typeid_t. Its fields are public and may have been filled in by
     * hand, so the prefix is checked: throws tid::Error (invalid_prefix) if it
     * is not NUL-terminated within the array or not a valid prefix. */
    explicit TypeID(const typeid_t &raw) : raw_(raw) {
        const void *nul = std::memchr(raw.prefix, '\0', sizeof raw.prefix);
        if (!nul || !typeid_prefix_valid(raw.prefix, static_cast<std::size_t>(
                                                         static_cast<const char *>(nul) - raw.prefix)))
            throw Error(TYPEID_ERR_PREFIX);
    }

    /* Generate a new TypeID with a fresh random UUIDv7. */
    static TypeID generate(std::string_view prefix = {}) {
        detail::PrefixBuf p(prefix);
        detail::check(p.err);
        TypeID id;
        detail::check(typeid_new(&id.raw_, p.data));
        return id;
    }

    /* Parse a TypeID string. Throws tid::Error on invalid input. */
    static TypeID parse(std::string_view str) {
        TypeID id;
        detail::check(typeid_parse_n(&id.raw_, detail::sv_data(str), str.size()));
        return id;
    }

    /* Parse a TypeID string. Returns std::nullopt on invalid input. */
    static std::optional<TypeID> try_parse(std::string_view str) noexcept {
        TypeID id;
        if (typeid_parse_n(&id.raw_, detail::sv_data(str), str.size()) != TYPEID_OK) return std::nullopt;
        return id;
    }

    /* Parse and require a specific prefix. Throws Errc::prefix_mismatch. */
    static TypeID parse(std::string_view str, std::string_view expected_prefix) {
        TypeID id = parse(str);
        if (id.prefix() != expected_prefix) throw Error(TYPEID_ERR_PREFIX_MISMATCH);
        return id;
    }

    /* Build from a UUID string ("0189...-...", hyphens optional). */
    static TypeID from_uuid(std::string_view prefix, std::string_view uuid) {
        detail::PrefixBuf p(prefix);
        detail::check(p.err);
        UUIDBytes bytes;
        detail::check(typeid_uuid_parse(detail::sv_data(uuid), uuid.size(), bytes.data()));
        TypeID id;
        detail::check(typeid_from_uuid(&id.raw_, p.data, bytes.data()));
        return id;
    }

    /* Build from 16 raw UUID bytes (big-endian). */
    static TypeID from_bytes(std::string_view prefix, const UUIDBytes &uuid) {
        detail::PrefixBuf p(prefix);
        detail::check(p.err);
        TypeID id;
        detail::check(typeid_from_uuid(&id.raw_, p.data, uuid.data()));
        return id;
    }

    std::string_view prefix() const noexcept { return raw_.prefix; }

    std::string suffix() const {
        char buf[TYPEID_SUFFIX_LEN + 1];
        typeid_suffix(&raw_, buf);
        return std::string(buf, TYPEID_SUFFIX_LEN);
    }

    std::string to_string() const {
        char buf[TYPEID_STR_SIZE];
        std::size_t len = 0;
        detail::check(typeid_to_string(&raw_, buf, sizeof buf, &len));
        return std::string(buf, len);
    }

    std::string uuid() const {
        char buf[TYPEID_UUID_STR_SIZE];
        typeid_uuid_string(&raw_, buf);
        return std::string(buf, 36);
    }

    UUIDBytes uuid_bytes() const noexcept {
        UUIDBytes out;
        std::memcpy(out.data(), raw_.uuid, 16);
        return out;
    }

    std::uint64_t timestamp_ms() const noexcept { return typeid_timestamp_ms(&raw_); }

    std::chrono::system_clock::time_point timestamp() const {
        return std::chrono::system_clock::time_point(
            std::chrono::duration_cast<std::chrono::system_clock::duration>(
                std::chrono::milliseconds(timestamp_ms())));
    }

    bool is_nil() const noexcept { return typeid_is_nil(&raw_) != 0; }

    const typeid_t &raw() const noexcept { return raw_; }

    friend bool operator==(const TypeID &a, const TypeID &b) noexcept {
        return typeid_compare(&a.raw_, &b.raw_) == 0;
    }
    friend bool operator!=(const TypeID &a, const TypeID &b) noexcept { return !(a == b); }
    friend bool operator<(const TypeID &a, const TypeID &b) noexcept {
        return typeid_compare(&a.raw_, &b.raw_) < 0;
    }
    friend bool operator>(const TypeID &a, const TypeID &b) noexcept { return b < a; }
    friend bool operator<=(const TypeID &a, const TypeID &b) noexcept { return !(b < a); }
    friend bool operator>=(const TypeID &a, const TypeID &b) noexcept { return !(a < b); }
#ifdef TYPEID_HPP_HAS_SPACESHIP
    /* C++20: three-way comparison; orders by prefix, then UUID. */
    friend std::strong_ordering operator<=>(const TypeID &a, const TypeID &b) noexcept {
        const int c = typeid_compare(&a.raw_, &b.raw_);
        return c < 0 ? std::strong_ordering::less
                     : c > 0 ? std::strong_ordering::greater : std::strong_ordering::equal;
    }
#endif

    friend std::ostream &operator<<(std::ostream &os, const TypeID &id) {
        return os << id.to_string();
    }

private:
    friend class Generator;
    template <typename Tag>
    friend class TypedID;

    /* For values this header built itself (already known to be valid). */
    struct Trusted {};
    TypeID(const typeid_t &raw, Trusted) noexcept : raw_(raw) {}

    typeid_t raw_;
};

/* Monotonic generator: every ID it returns sorts after the previous one,
 * even within the same millisecond. Thread-safe. */
class Generator {
public:
    Generator() noexcept { typeid_gen_init(&gen_); }
    Generator(const Generator &) = delete;
    Generator &operator=(const Generator &) = delete;

    /* A generator private to the calling thread. Its IDs are strictly
     * increasing within that thread, and no other thread ever touches it, so
     * its lock is never contended. Use it instead of one shared Generator when
     * several threads generate IDs at a high rate:
     *
     *   auto id = UserID::generate(tid::Generator::local());
     *
     * IDs from different threads are not ordered relative to each other within
     * the same millisecond. */
    static Generator &local() {
        thread_local Generator gen;
        return gen;
    }

    TypeID next(std::string_view prefix = {}) {
        detail::PrefixBuf p(prefix);
        detail::check(p.err);
        TypeID id;
        std::lock_guard<std::mutex> lock(mutex_);
        detail::check(typeid_gen_next(&gen_, &id.raw_, p.data));
        return id;
    }

private:
    std::mutex mutex_;
    typeid_gen_t gen_;
};

/* A TypeID whose prefix is fixed at compile time, so a UserID can never be
 * passed where an OrderID is expected.
 *
 *   struct UserTag { static constexpr std::string_view prefix = "user"; };
 *   using UserID = tid::TypedID<UserTag>;
 */
template <typename Tag>
class TypedID {
public:
    static constexpr std::string_view prefix_v = Tag::prefix;
    static_assert(detail::prefix_valid(prefix_v),
                  "TypedID prefix must be at most 63 chars of [a-z_], starting and "
                  "ending with a letter");

    /* The nil ID with this type's prefix. */
    TypedID() noexcept : id_(nil_raw(), TypeID::Trusted{}) {}

    static TypedID generate() { return TypedID(TypeID::generate(prefix_v)); }

    static TypedID generate(Generator &gen) { return TypedID(gen.next(prefix_v)); }

    /* Throws tid::Error, including Errc::prefix_mismatch for another type. */
    static TypedID parse(std::string_view str) {
        return TypedID(TypeID::parse(str, prefix_v));
    }

    static std::optional<TypedID> try_parse(std::string_view str) noexcept {
        auto id = TypeID::try_parse(str);
        if (!id || id->prefix() != prefix_v) return std::nullopt;
        return TypedID(*id);
    }

    static TypedID from_uuid(std::string_view uuid) {
        return TypedID(TypeID::from_uuid(prefix_v, uuid));
    }

    static TypedID from_bytes(const UUIDBytes &uuid) {
        return TypedID(TypeID::from_bytes(prefix_v, uuid));
    }

    static constexpr std::string_view prefix() noexcept { return prefix_v; }
    std::string suffix() const { return id_.suffix(); }
    std::string to_string() const { return id_.to_string(); }
    std::string uuid() const { return id_.uuid(); }
    UUIDBytes uuid_bytes() const noexcept { return id_.uuid_bytes(); }
    std::uint64_t timestamp_ms() const noexcept { return id_.timestamp_ms(); }
    std::chrono::system_clock::time_point timestamp() const { return id_.timestamp(); }
    bool is_nil() const noexcept { return id_.is_nil(); }

    /* Untyped view, e.g. for logging or storage layers. */
    const TypeID &untyped() const noexcept { return id_; }

    friend bool operator==(const TypedID &a, const TypedID &b) noexcept { return a.id_ == b.id_; }
    friend bool operator!=(const TypedID &a, const TypedID &b) noexcept { return a.id_ != b.id_; }
    friend bool operator<(const TypedID &a, const TypedID &b) noexcept { return a.id_ < b.id_; }
    friend bool operator>(const TypedID &a, const TypedID &b) noexcept { return a.id_ > b.id_; }
    friend bool operator<=(const TypedID &a, const TypedID &b) noexcept { return a.id_ <= b.id_; }
    friend bool operator>=(const TypedID &a, const TypedID &b) noexcept { return a.id_ >= b.id_; }
#ifdef TYPEID_HPP_HAS_SPACESHIP
    friend std::strong_ordering operator<=>(const TypedID &a, const TypedID &b) noexcept {
        return a.id_ <=> b.id_;
    }
#endif

    friend std::ostream &operator<<(std::ostream &os, const TypedID &id) { return os << id.id_; }

private:
    /* The prefix was validated by the static_assert above. */
    static typeid_t nil_raw() noexcept {
        typeid_t raw{};
        std::memcpy(raw.prefix, prefix_v.data(), prefix_v.size());
        return raw;
    }
    explicit TypedID(const TypeID &id) : id_(id) {}
    TypeID id_;
};

} // namespace tid

namespace std {
template <>
struct hash<tid::TypeID> {
    /* splitmix64 finalizer */
    static std::uint64_t mix(std::uint64_t x) noexcept {
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ULL;
        x ^= x >> 27;
        x *= 0x94d049bb133111ebULL;
        return x ^ (x >> 31);
    }

    std::size_t operator()(const tid::TypeID &id) const noexcept {
        /* The UUID is already (mostly) random, so two 64-bit mixing steps are
         * enough; FNV-1a is kept for the short prefix. */
        const typeid_t &raw = id.raw();
        std::uint64_t hi, lo;
        std::memcpy(&hi, raw.uuid, 8);
        std::memcpy(&lo, raw.uuid + 8, 8);
        std::uint64_t h = 1469598103934665603ULL;
        for (char c : id.prefix()) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
        h = mix(h ^ hi);
        h = mix(h ^ lo);
        return static_cast<std::size_t>(h);
    }
};

template <typename Tag>
struct hash<tid::TypedID<Tag>> {
    std::size_t operator()(const tid::TypedID<Tag> &id) const noexcept {
        return hash<tid::TypeID>()(id.untyped());
    }
};
} // namespace std

#endif /* TYPEID_HPP */
