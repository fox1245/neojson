#ifndef NEOJSON_RAW_VIEW_HPP_
#define NEOJSON_RAW_VIEW_HPP_

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace neojson {

namespace detail {

namespace raw_tag {
inline constexpr std::size_t node_size = 16u;
inline constexpr std::size_t tag_offset = 0u;
inline constexpr std::size_t uni_offset = sizeof(std::uint64_t);

inline constexpr std::uint8_t type_mask = 0x07u;
inline constexpr std::uint8_t tag_mask = 0xFFu;
inline constexpr unsigned tag_bits = 8u;

inline constexpr std::uint8_t type_null = 2u;
inline constexpr std::uint8_t type_bool = 3u;
inline constexpr std::uint8_t type_num = 4u;
inline constexpr std::uint8_t type_str = 5u;
inline constexpr std::uint8_t type_arr = 6u;
inline constexpr std::uint8_t type_obj = 7u;

inline constexpr std::uint8_t sub_true = 1u << 3u;
inline constexpr std::uint8_t sub_uint = 0u << 3u;
inline constexpr std::uint8_t sub_sint = 1u << 3u;
inline constexpr std::uint8_t sub_real = 2u << 3u;

inline constexpr std::uint8_t uint_tag = type_num | sub_uint;
inline constexpr std::uint8_t sint_tag = type_num | sub_sint;
inline constexpr std::uint8_t real_tag = type_num | sub_real;
inline constexpr std::uint8_t int_mask = static_cast<std::uint8_t>(tag_mask & (~sub_sint));

// Byte-level loads avoid strict-aliasing and inactive-union UB against yyjson_val
// while compiling to single load instructions under optimization.
inline std::uint64_t load_tag(const unsigned char* n) noexcept {
    std::uint64_t v = 0u;
    std::memcpy(&v, n + tag_offset, sizeof(v));
    return v;
}

template <typename T>
inline T load_uni(const unsigned char* n) noexcept {
    T v{};
    std::memcpy(&v, n + uni_offset, sizeof(v));
    return v;
}

inline bool is_container(const unsigned char* n) noexcept {
    return (static_cast<std::uint8_t>(load_tag(n)) & 0x06u) == 0x06u;
}

inline const unsigned char* next_node(const unsigned char* n) noexcept {
    if (is_container(n)) {
        return n + load_uni<std::size_t>(n);
    }
    return n + node_size;
}

// Precondition: obj points to an object node with 2 <= len <= 16.
inline bool check_small_object_unique(const unsigned char* obj, const std::size_t len) noexcept {
    const unsigned char* k = obj + node_size;
    if (len == 2u) {
        const std::size_t l0 = static_cast<std::size_t>(load_tag(k) >> tag_bits);
        const char* s0 = load_uni<const char*>(k);
        const unsigned char* k1 = next_node(k + node_size);
        const std::size_t l1 = static_cast<std::size_t>(load_tag(k1) >> tag_bits);
        if (l0 != l1) {
            return true;
        }
        if (l0 == 0u) {
            return false;
        }
        const char* s1 = load_uni<const char*>(k1);
        if (s0[0] != s1[0] || s0[l0 - 1u] != s1[l0 - 1u]) {
            return true;
        }
        return l0 > 2u && std::memcmp(s0 + 1u, s1 + 1u, l0 - 2u) != 0;
    }
    std::uint64_t bloom = 0u;
    std::uint64_t sigs[16];
    std::size_t lens[16];
    const char* ptrs[16];
    for (std::size_t i = 0u; i < len; ++i) {
        const std::size_t klen = static_cast<std::size_t>(load_tag(k) >> tag_bits);
        const char* kstr = load_uni<const char*>(k);
        const std::uint64_t fl =
            klen != 0u
                ? ((static_cast<std::uint64_t>(static_cast<unsigned char>(kstr[0])) << 8u) |
                   static_cast<unsigned char>(kstr[klen - 1u]))
                : 0u;
        const std::uint64_t sig = (static_cast<std::uint64_t>(klen) << 16u) | fl;
        const std::uint64_t bit = std::uint64_t{1} << ((sig * 0x9E3779B97F4A7C15ULL) >> 58u);
        if ((bloom & bit) != 0u) {
            for (std::size_t j = 0u; j < i; ++j) {
                if (sigs[j] == sig && lens[j] == klen &&
                    (klen <= 2u || std::memcmp(ptrs[j] + 1u, kstr + 1u, klen - 2u) == 0)) {
                    return false;
                }
            }
        }
        bloom |= bit;
        sigs[i] = sig;
        lens[i] = klen;
        ptrs[i] = kstr;
        if (i + 1u < len) {
            k = next_node(k + node_size);
        }
    }
    return true;
}

}  // namespace raw_tag
}  // namespace detail

class raw_doc;
struct raw_member;

// Pointer-sized (8 B on 64-bit, 4 B on ILP32/wasm32) immutable value-returning
// view directly over the flat parsed node layout. Does not expose yyjson.h or
// trigger lazy/DocArena materialization. The owning raw_doc must outlive all
// raw_view instances and string_views returned from it.
class raw_view {
public:
    raw_view() noexcept = default;

    bool valid() const noexcept { return ptr_ != nullptr; }

    bool is_null() const noexcept {
        return ptr_ != nullptr &&
               (static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) &
                detail::raw_tag::type_mask) == detail::raw_tag::type_null;
    }
    bool is_bool() const noexcept {
        return ptr_ != nullptr &&
               (static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) &
                detail::raw_tag::type_mask) == detail::raw_tag::type_bool;
    }
    bool is_string() const noexcept {
        return ptr_ != nullptr &&
               (static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) &
                detail::raw_tag::type_mask) == detail::raw_tag::type_str;
    }
    bool is_number() const noexcept {
        return ptr_ != nullptr &&
               (static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) &
                detail::raw_tag::type_mask) == detail::raw_tag::type_num;
    }
    // Matches yyjson_is_int: true for both signed and unsigned integers.
    bool is_int() const noexcept {
        return ptr_ != nullptr &&
               (static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) &
                detail::raw_tag::int_mask) == detail::raw_tag::uint_tag;
    }
    bool is_sint() const noexcept {
        return ptr_ != nullptr &&
               static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) ==
                   detail::raw_tag::sint_tag;
    }
    bool is_uint() const noexcept {
        return ptr_ != nullptr &&
               static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) ==
                   detail::raw_tag::uint_tag;
    }
    bool is_real() const noexcept {
        return ptr_ != nullptr &&
               static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) ==
                   detail::raw_tag::real_tag;
    }
    bool is_array() const noexcept {
        return ptr_ != nullptr &&
               (static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) &
                detail::raw_tag::type_mask) == detail::raw_tag::type_arr;
    }
    bool is_object() const noexcept {
        return ptr_ != nullptr &&
               (static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_)) &
                detail::raw_tag::type_mask) == detail::raw_tag::type_obj;
    }

    std::string_view as_string() const noexcept {
        if (ptr_ == nullptr) {
            return {};
        }
        const std::uint64_t t = detail::raw_tag::load_tag(ptr_);
        if ((static_cast<std::uint8_t>(t) & detail::raw_tag::type_mask) !=
            detail::raw_tag::type_str) {
            return {};
        }
        const char* s = detail::raw_tag::load_uni<const char*>(ptr_);
        return s != nullptr
                   ? std::string_view(s, static_cast<std::size_t>(t >> detail::raw_tag::tag_bits))
                   : std::string_view{};
    }
    bool as_bool() const noexcept {
        if (ptr_ == nullptr) {
            return false;
        }
        const std::uint8_t t = static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_));
        return (t & detail::raw_tag::type_mask) == detail::raw_tag::type_bool &&
               (t & detail::raw_tag::sub_true) != 0u;
    }
    std::int64_t as_int() const noexcept {
        return is_int() ? detail::raw_tag::load_uni<std::int64_t>(ptr_) : 0;
    }
    std::uint64_t as_uint() const noexcept {
        return is_int() ? detail::raw_tag::load_uni<std::uint64_t>(ptr_) : 0u;
    }
    double as_double() const noexcept {
        if (ptr_ == nullptr) {
            return 0.0;
        }
        const std::uint8_t tag = static_cast<std::uint8_t>(detail::raw_tag::load_tag(ptr_));
        if (tag == detail::raw_tag::real_tag) {
            return detail::raw_tag::load_uni<double>(ptr_);
        }
        if (tag == detail::raw_tag::sint_tag) {
            return static_cast<double>(detail::raw_tag::load_uni<std::int64_t>(ptr_));
        }
        if (tag == detail::raw_tag::uint_tag) {
            return static_cast<double>(detail::raw_tag::load_uni<std::uint64_t>(ptr_));
        }
        return 0.0;
    }

    std::size_t size() const noexcept {
        if (ptr_ == nullptr) {
            return 0u;
        }
        const std::uint64_t t = detail::raw_tag::load_tag(ptr_);
        const std::uint8_t type = static_cast<std::uint8_t>(t) & detail::raw_tag::type_mask;
        return (type == detail::raw_tag::type_obj || type == detail::raw_tag::type_arr)
                   ? static_cast<std::size_t>(t >> detail::raw_tag::tag_bits)
                   : 0u;
    }

    raw_view get(std::string_view key) const noexcept {
        if (ptr_ == nullptr) {
            return {};
        }
        const std::uint64_t t = detail::raw_tag::load_tag(ptr_);
        if ((static_cast<std::uint8_t>(t) & detail::raw_tag::type_mask) !=
            detail::raw_tag::type_obj) {
            return {};
        }
        std::size_t n = static_cast<std::size_t>(t >> detail::raw_tag::tag_bits);
        const unsigned char* k = ptr_ + detail::raw_tag::node_size;
        const std::size_t key_len = key.size();
        const char* const key_data = key.data();
        while (n-- > 0u) {
            const std::size_t klen =
                static_cast<std::size_t>(detail::raw_tag::load_tag(k) >> detail::raw_tag::tag_bits);
            const char* kstr = detail::raw_tag::load_uni<const char*>(k);
            if (klen == key_len && (key_len == 0u || std::memcmp(kstr, key_data, key_len) == 0)) {
                return raw_view(k + detail::raw_tag::node_size);
            }
            k = detail::raw_tag::next_node(k + detail::raw_tag::node_size);
        }
        return {};
    }

    raw_view at(std::size_t index) const noexcept {
        if (ptr_ == nullptr) {
            return {};
        }
        const std::uint64_t t = detail::raw_tag::load_tag(ptr_);
        if ((static_cast<std::uint8_t>(t) & detail::raw_tag::type_mask) !=
            detail::raw_tag::type_arr) {
            return {};
        }
        const std::size_t n = static_cast<std::size_t>(t >> detail::raw_tag::tag_bits);
        if (index >= n) {
            return {};
        }
        const unsigned char* cur = ptr_ + detail::raw_tag::node_size;
        while (index-- > 0u) {
            cur = detail::raw_tag::next_node(cur);
        }
        return raw_view(cur);
    }

    class obj_iter {
    public:
        obj_iter() noexcept = default;
        bool has_next() const noexcept { return rem_ != 0u; }
        raw_member peek() const noexcept;
        void advance() noexcept {
            if (rem_ != 0u) {
                const unsigned char* v = cur_ + detail::raw_tag::node_size;
                cur_ = (--rem_ != 0u) ? detail::raw_tag::next_node(v) : nullptr;
            }
        }
        raw_member next() noexcept;
        const void* raw_cursor() const noexcept { return cur_; }
        std::size_t remaining() const noexcept { return rem_; }
        static obj_iter from_raw(const void* cur, std::size_t rem) noexcept {
            return (cur != nullptr && rem != 0u)
                       ? obj_iter(static_cast<const unsigned char*>(cur), rem)
                       : obj_iter{};
        }
        bool operator==(const obj_iter& other) const noexcept {
            return cur_ == other.cur_ && rem_ == other.rem_;
        }
        bool operator!=(const obj_iter& other) const noexcept { return !(*this == other); }

    private:
        obj_iter(const unsigned char* cur, std::size_t rem) noexcept : cur_(cur), rem_(rem) {}
        const unsigned char* cur_ = nullptr;
        std::size_t rem_ = 0u;
        friend class raw_view;
    };

    class arr_iter {
    public:
        arr_iter() noexcept = default;
        bool has_next() const noexcept { return rem_ != 0u; }
        raw_view peek() const noexcept { return raw_view(cur_); }
        void advance() noexcept {
            if (rem_ != 0u) {
                const unsigned char* v = cur_;
                cur_ = (--rem_ != 0u) ? detail::raw_tag::next_node(v) : nullptr;
            }
        }
        raw_view next() noexcept {
            const raw_view out = peek();
            advance();
            return out;
        }
        const void* raw_cursor() const noexcept { return cur_; }
        std::size_t remaining() const noexcept { return rem_; }
        static arr_iter from_raw(const void* cur, std::size_t rem) noexcept {
            return (cur != nullptr && rem != 0u)
                       ? arr_iter(static_cast<const unsigned char*>(cur), rem)
                       : arr_iter{};
        }
        bool operator==(const arr_iter& other) const noexcept {
            return cur_ == other.cur_ && rem_ == other.rem_;
        }
        bool operator!=(const arr_iter& other) const noexcept { return !(*this == other); }

    private:
        arr_iter(const unsigned char* cur, std::size_t rem) noexcept : cur_(cur), rem_(rem) {}
        const unsigned char* cur_ = nullptr;
        std::size_t rem_ = 0u;
        friend class raw_view;
    };

    obj_iter members() const noexcept {
        if (ptr_ == nullptr) {
            return {};
        }
        const std::uint64_t t = detail::raw_tag::load_tag(ptr_);
        if ((static_cast<std::uint8_t>(t) & detail::raw_tag::type_mask) !=
            detail::raw_tag::type_obj) {
            return {};
        }
        const std::size_t n = static_cast<std::size_t>(t >> detail::raw_tag::tag_bits);
        return n != 0u ? obj_iter(ptr_ + detail::raw_tag::node_size, n) : obj_iter{};
    }

    arr_iter elements() const noexcept {
        if (ptr_ == nullptr) {
            return {};
        }
        const std::uint64_t t = detail::raw_tag::load_tag(ptr_);
        if ((static_cast<std::uint8_t>(t) & detail::raw_tag::type_mask) !=
            detail::raw_tag::type_arr) {
            return {};
        }
        const std::size_t n = static_cast<std::size_t>(t >> detail::raw_tag::tag_bits);
        return n != 0u ? arr_iter(ptr_ + detail::raw_tag::node_size, n) : arr_iter{};
    }

    const void* raw_ptr() const noexcept { return ptr_; }
    static raw_view from_raw_ptr(const void* p) noexcept {
        return raw_view(static_cast<const unsigned char*>(p));
    }

    std::string dump() const;
    bool has_duplicate_keys() const;
    bool has_duplicate_keys_fast() const {
        if (ptr_ == nullptr || !detail::raw_tag::is_container(ptr_)) {
            return false;
        }
        const unsigned char* cur = ptr_;
        const unsigned char* const end = cur + detail::raw_tag::load_uni<std::size_t>(cur);
        while (cur < end) {
            const std::uint64_t t = detail::raw_tag::load_tag(cur);
            if ((static_cast<std::uint8_t>(t) & detail::raw_tag::type_mask) ==
                detail::raw_tag::type_obj) {
                const std::size_t n = static_cast<std::size_t>(t >> detail::raw_tag::tag_bits);
                if (n > 1u) {
                    if (n <= 16u) {
                        if (!detail::raw_tag::check_small_object_unique(cur, n)) {
                            return true;
                        }
                    } else {
                        if (raw_view(cur).has_duplicate_keys()) {
                            return true;
                        }
                        cur = detail::raw_tag::next_node(cur);
                        continue;
                    }
                }
            }
            cur += detail::raw_tag::node_size;
        }
        return false;
    }

private:
    explicit raw_view(const unsigned char* p) noexcept : ptr_(p) {}
    const unsigned char* ptr_ = nullptr;
    friend class raw_doc;
};

static_assert(sizeof(raw_view) == sizeof(void*), "raw_view must be pointer-sized");

struct raw_member {
    std::string_view key;
    raw_view value;
};

inline raw_member raw_view::obj_iter::peek() const noexcept {
    if (cur_ == nullptr) {
        return {{}, raw_view{}};
    }
    const unsigned char* k = cur_;
    const std::size_t klen =
        static_cast<std::size_t>(detail::raw_tag::load_tag(k) >> detail::raw_tag::tag_bits);
    const char* kstr = detail::raw_tag::load_uni<const char*>(k);
    return {kstr != nullptr ? std::string_view(kstr, klen) : std::string_view{},
            raw_view(k + detail::raw_tag::node_size)};
}

inline raw_member raw_view::obj_iter::next() noexcept {
    const raw_member m = peek();
    advance();
    return m;
}

enum class raw_parse_code : std::uint8_t {
    ok = 0,
    syntax = 1,
    depth_exceeded = 2,
    memory_allocation = 3
};

struct raw_parse_options {
    std::size_t max_depth = 1100u;
    bool reject_bom = false;
    // When true, ThreadLargeCache slab reuse is capped at 1.5x request size so
    // retained_bytes() <= raw_doc::retained_size_bound(input.size()) always holds.
    bool strict_memory_bound = false;
};

struct raw_parse_result;

// Pointer-sized move-only owner for a parsed flat JSON document.
class raw_doc {
public:
    raw_doc() noexcept = default;
    ~raw_doc() noexcept { reset(); }
    raw_doc(raw_doc&& other) noexcept : doc_(other.doc_) { other.doc_ = nullptr; }
    raw_doc& operator=(raw_doc&& other) noexcept {
        if (this != &other) {
            reset();
            doc_ = other.doc_;
            other.doc_ = nullptr;
        }
        return *this;
    }
    raw_doc(const raw_doc&) = delete;
    raw_doc& operator=(const raw_doc&) = delete;

    static raw_parse_result parse(std::string_view input,
                                  const raw_parse_options& options = {}) noexcept;

    bool valid() const noexcept { return doc_ != nullptr; }
    raw_view root() const noexcept { return fast_root_from_handle(doc_); }
    std::size_t val_count() const noexcept;
    bool has_duplicate_keys() const { return root().has_duplicate_keys_fast(); }
    std::size_t retained_bytes() const noexcept { return retained_bytes_from_handle(doc_); }

    // Conservative upper bound on retained_bytes() for parses using
    // strict_memory_bound = true.
    static std::size_t retained_size_bound(std::size_t source_bytes) noexcept;

    // Raw handle interop for ABI-frozen wrappers.
    void* release_handle() noexcept {
        void* h = doc_;
        doc_ = nullptr;
        return h;
    }
    static raw_doc adopt_handle(void* handle) noexcept {
        raw_doc d;
        d.doc_ = handle;
        return d;
    }
    static raw_view fast_root_from_handle(const void* handle) noexcept {
        if (handle == nullptr) {
            return {};
        }
        const unsigned char* r = nullptr;
        std::memcpy(&r, handle, sizeof(r));
        return raw_view(r);
    }
    static raw_view root_from_handle(const void* handle) noexcept;
    static std::size_t retained_bytes_from_handle(const void* handle) noexcept;
    static void destroy_handle(void* handle) noexcept;

private:
    void reset() noexcept {
        if (doc_ != nullptr) {
            destroy_handle(doc_);
            doc_ = nullptr;
        }
    }
    void* doc_ = nullptr;
};

static_assert(sizeof(raw_doc) == sizeof(void*), "raw_doc must be pointer-sized");

struct raw_parse_result {
    raw_doc doc;
    raw_parse_code code = raw_parse_code::syntax;
    bool used_native_simd = false;

    explicit operator bool() const noexcept { return code == raw_parse_code::ok && doc.valid(); }
};

// Iterative structural equality: compares numbers by exact mathematical value
// (1.0 == 1, -0.0 == 0.0 == 0, no loss of precision above 2^53), arrays in order,
// and objects by unique key-value mapping (duplicate keys in an object return false).
bool raw_equal(raw_view lhs, raw_view rhs);
// Returns false on invalid UTF-8 (leaving `out` empty); empty valid input writes "\"\"".
bool raw_quote(std::string_view input, std::string& out);

}  // namespace neojson

#endif  // NEOJSON_RAW_VIEW_HPP_
