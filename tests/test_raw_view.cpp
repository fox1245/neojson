#include <gtest/gtest.h>
#include <neojson/raw_view.hpp>

#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using neojson::raw_doc;
using neojson::raw_parse_code;
using neojson::raw_parse_options;
using neojson::raw_view;

static_assert(sizeof(raw_view) == sizeof(void*), "raw_view must be pointer-sized");
static_assert(sizeof(raw_doc) == sizeof(void*), "raw_doc must be pointer-sized");

TEST(RawViewTest, TypesNumbersAndStrings) {
    const std::string src =
        R"({"null":null,"t":true,"f":false,"u":18446744073709551615,"s":-9223372036854775808,"d":3.5,"str":"h\u00e9\nllo","arr":[1,2,3],"obj":{"k":"v"}})";
    auto res = raw_doc::parse(src);
    ASSERT_TRUE(res);
    raw_view root = res.doc.root();
    ASSERT_TRUE(root.is_object());
    EXPECT_EQ(root.size(), 9u);

    EXPECT_TRUE(root.get("null").is_null());
    EXPECT_TRUE(root.get("t").is_bool());
    EXPECT_TRUE(root.get("t").as_bool());
    EXPECT_TRUE(root.get("f").is_bool());
    EXPECT_FALSE(root.get("f").as_bool());

    EXPECT_TRUE(root.get("u").is_number());
    EXPECT_TRUE(root.get("u").is_int());
    EXPECT_TRUE(root.get("u").is_uint());
    EXPECT_FALSE(root.get("u").is_sint());
    EXPECT_EQ(root.get("u").as_uint(), std::numeric_limits<std::uint64_t>::max());
    EXPECT_GT(root.get("u").as_double(), 0.0);

    EXPECT_TRUE(root.get("s").is_number());
    EXPECT_TRUE(root.get("s").is_int());
    EXPECT_TRUE(root.get("s").is_sint());
    EXPECT_FALSE(root.get("s").is_uint());
    EXPECT_EQ(root.get("s").as_int(), std::numeric_limits<std::int64_t>::min());
    EXPECT_LT(root.get("s").as_double(), 0.0);

    EXPECT_TRUE(root.get("d").is_number());
    EXPECT_TRUE(root.get("d").is_real());
    EXPECT_FALSE(root.get("d").is_int());
    EXPECT_DOUBLE_EQ(root.get("d").as_double(), 3.5);

    EXPECT_TRUE(root.get("str").is_string());
    EXPECT_EQ(root.get("str").as_string(), "hé\nllo");
    EXPECT_FALSE(root.get("missing").valid());

    raw_view arr = root.get("arr");
    ASSERT_TRUE(arr.is_array());
    EXPECT_EQ(arr.size(), 3u);
    EXPECT_EQ(arr.at(0).as_uint(), 1u);
    EXPECT_EQ(arr.at(2).as_uint(), 3u);
    EXPECT_FALSE(arr.at(3).valid());

    std::string order;
    for (auto it = root.members(); it.has_next();) {
        order += it.next().key;
    }
    EXPECT_EQ(order, "nulltfusdstrarrobj");

    std::uint64_t sum = 0;
    for (auto it = arr.elements(); it.has_next();) {
        sum += it.next().as_uint();
    }
    EXPECT_EQ(sum, 6u);

    auto roundtrip = raw_doc::parse(root.dump());
    ASSERT_TRUE(roundtrip);
    EXPECT_TRUE(neojson::raw_equal(root, roundtrip.doc.root()));
}

TEST(RawViewTest, BomAndDepthAndSyntax) {
    EXPECT_EQ(raw_doc::parse("").code, raw_parse_code::syntax);
    EXPECT_EQ(raw_doc::parse("{} {}").code, raw_parse_code::syntax);
    EXPECT_EQ(raw_doc::parse("[1,]").code, raw_parse_code::syntax);
    EXPECT_EQ(raw_doc::parse("{\"x\":\"\xC0\xAF\"}").code, raw_parse_code::syntax);
    EXPECT_EQ(raw_doc::parse("\"\\ud800\"").code, raw_parse_code::syntax);

    const std::string bom = "\xEF\xBB\xBF{\"a\":1}";
    raw_parse_options strict;
    strict.reject_bom = true;
    EXPECT_EQ(raw_doc::parse(bom, strict).code, raw_parse_code::syntax);
    EXPECT_TRUE(raw_doc::parse(bom));

    raw_parse_options d0;
    d0.max_depth = 0u;
    EXPECT_TRUE(raw_doc::parse("null", d0));
    EXPECT_EQ(raw_doc::parse("[]", d0).code, raw_parse_code::depth_exceeded);
    EXPECT_EQ(raw_doc::parse("{}", d0).code, raw_parse_code::depth_exceeded);

    raw_parse_options d2;
    d2.max_depth = 2u;
    EXPECT_TRUE(raw_doc::parse("[{}]", d2));
    EXPECT_EQ(raw_doc::parse("[[{}]]", d2).code, raw_parse_code::depth_exceeded);

    // >= kMinLen (512) depth enforcement
    const std::string deep_large = std::string(600, '[') + std::string(600, ']');
    raw_parse_options d100;
    d100.max_depth = 100u;
    EXPECT_EQ(raw_doc::parse(deep_large, d100).code, raw_parse_code::depth_exceeded);

    const std::string ok_large = R"({"msg":")" + std::string(1200, 'a') + R"("})";
    EXPECT_TRUE(raw_doc::parse(ok_large, d100));
}

TEST(RawViewTest, DuplicateKeysAndEqualityAndQuote) {
    EXPECT_TRUE(raw_doc::parse(R"({"x":1,"x":2})").doc.has_duplicate_keys());
    EXPECT_TRUE(raw_doc::parse(R"({"nested":[{"a/b":0,"a\u002fb":1}]})").doc.has_duplicate_keys());
    EXPECT_FALSE(raw_doc::parse(R"({"a":1,"b":{"a":2}})").doc.has_duplicate_keys());

    // > 16 keys exercising unordered_set branch
    std::string many_unique = "{";
    for (int i = 0; i < 24; ++i) {
        if (i) many_unique += ',';
        many_unique += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
    }
    EXPECT_FALSE(raw_doc::parse(many_unique + "}").doc.has_duplicate_keys());
    EXPECT_TRUE(raw_doc::parse(many_unique + R"(,"k17":99})").doc.has_duplicate_keys());

    auto a = raw_doc::parse(R"({"z":1,"a":[true,1.0,{"x":"y"}]})");
    auto b = raw_doc::parse(R"({"a":[true,1,{"x":"y"}],"z":1})");
    auto c = raw_doc::parse(R"({"a":[false,1,{"x":"y"}],"z":1})");
    ASSERT_TRUE(a && b && c);
    EXPECT_TRUE(neojson::raw_equal(a.doc.root(), b.doc.root()));
    EXPECT_FALSE(neojson::raw_equal(a.doc.root(), c.doc.root()));

    // Numeric edge cases: -0.0 == 0.0 == 0, UINT64_MAX != 2^64 double rounding.
    EXPECT_TRUE(neojson::raw_equal(raw_doc::parse("-0.0").doc.root(), raw_doc::parse("0").doc.root()));
    EXPECT_TRUE(neojson::raw_equal(raw_doc::parse("-0.0").doc.root(), raw_doc::parse("0.0").doc.root()));
    EXPECT_FALSE(neojson::raw_equal(
        raw_doc::parse("18446744073709551615").doc.root(),
        raw_doc::parse("18446744073709551616.0").doc.root()));

    // Duplicate-key symmetry: duplicate keys compare unequal both directions.
    auto dup1 = raw_doc::parse(R"({"x":1,"x":1})");
    auto no_dup = raw_doc::parse(R"({"x":1,"y":2})");
    EXPECT_FALSE(neojson::raw_equal(dup1.doc.root(), no_dup.doc.root()));
    EXPECT_FALSE(neojson::raw_equal(no_dup.doc.root(), dup1.doc.root()));
    EXPECT_FALSE(neojson::raw_equal(dup1.doc.root(), dup1.doc.root()));

    // > 16-key object equality (hash map branch).
    std::string many_rev = "{";
    for (int i = 23; i >= 0; --i) {
        if (i != 23) many_rev += ',';
        many_rev += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
    }
    many_rev += "}";
    EXPECT_TRUE(neojson::raw_equal(
        raw_doc::parse(many_unique + "}").doc.root(),
        raw_doc::parse(many_rev).doc.root()));

    std::string out;
    EXPECT_TRUE(neojson::raw_quote(std::string_view{}, out));
    EXPECT_EQ(out, "\"\"");
    EXPECT_FALSE(neojson::raw_quote("\xC0\xAF", out));
    EXPECT_TRUE(out.empty());
    const std::string with_nul("a\0b\n\"\\", 7);
    ASSERT_TRUE(neojson::raw_quote(with_nul, out));
    auto quoted = raw_doc::parse(out);
    ASSERT_TRUE(quoted);
    EXPECT_EQ(quoted.doc.root().as_string(), with_nul);
}

TEST(RawViewTest, RetainedSizeBoundHoldsAfterPrimingLargeCache) {
    // Prime ThreadLargeCache with a 1 MiB document.
    const std::string primer = R"({"blob":")" + std::string(1024u * 1024u, 'p') + R"("})";
    {
        auto p = raw_doc::parse(primer);
        ASSERT_TRUE(p);
    }

    raw_parse_options opts;
    opts.reject_bom = true;
    opts.strict_memory_bound = true;

    std::string dense_arr = "[";
    for (int i = 0; i < 600; ++i) {
        if (i) dense_arr += ',';
        dense_arr += '0';
    }
    dense_arr += "]";

    const std::string payloads[] = {
        "null",
        "{}",
        R"({"id":"c","delta":{"content":"hi"}})",
        R"({"id":"bench","content":")" + std::string(1200, 'x') + R"("})",
        dense_arr,
        R"({"big":")" + std::string(64u * 1024u, 'z') + R"("})",
    };
    for (const auto& s : payloads) {
        auto res = raw_doc::parse(s, opts);
        ASSERT_TRUE(res) << "len=" << s.size();
        const std::size_t actual = res.doc.retained_bytes();
        const std::size_t bound = raw_doc::retained_size_bound(s.size());
        EXPECT_GT(actual, 0u);
        EXPECT_LE(actual, bound) << "len=" << s.size() << " actual=" << actual << " bound=" << bound;
    }

    // Handle release/adopt roundtrip and move semantics.
    auto res = raw_doc::parse(R"({"revision":7})", opts);
    ASSERT_TRUE(res);
    raw_view borrowed = res.doc.root();
    void* handle = res.doc.release_handle();
    EXPECT_FALSE(res.doc.valid());
    EXPECT_EQ(raw_doc::root_from_handle(handle).get("revision").as_uint(), 7u);
    raw_doc adopted = raw_doc::adopt_handle(handle);
    EXPECT_TRUE(adopted.valid());
    raw_doc moved = std::move(adopted);
    EXPECT_FALSE(adopted.valid());
    EXPECT_EQ(borrowed.get("revision").as_uint(), 7u);
    EXPECT_EQ(moved.root().get("revision").as_uint(), 7u);
}

TEST(RawViewTest, HybridDispatchThreshold) {
    const std::string small = R"({"id":"c","delta":{"content":"hello world"}})";
    auto r_small = raw_doc::parse(small);
    ASSERT_TRUE(r_small);
    EXPECT_FALSE(r_small.used_native_simd);

    const std::string large = R"({"id":"bench-chat","choices":[{"message":{"content":")" +
                              std::string(1200, 'x') + R"("}}]})";
    auto r_large = raw_doc::parse(large);
    ASSERT_TRUE(r_large);
#if (defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__)) && \
    !defined(__EMSCRIPTEN__) && !defined(__WASM__)
    // On x86-64 AVX2 / ARM64 NEON hosts, >= 512 B payloads take the native SIMD parser.
    if (r_large.used_native_simd) {
        EXPECT_EQ(r_large.doc.root().get("choices").at(0).get("message").get("content").as_string().size(), 1200u);
    }
#endif
}

TEST(RawViewTest, PublicCursorHelpersAndFastRoot) {
    // Null handle and empty iterator safety.
    EXPECT_FALSE(raw_doc::fast_root_from_handle(nullptr).valid());
    EXPECT_FALSE(raw_doc::root_from_handle(nullptr).valid());
    raw_view::obj_iter empty_obj_it = raw_view::obj_iter::from_raw(nullptr, 5u);
    EXPECT_FALSE(empty_obj_it.has_next());
    EXPECT_FALSE(empty_obj_it.peek().value.valid());
    empty_obj_it.advance();
    EXPECT_EQ(empty_obj_it.remaining(), 0u);
    EXPECT_EQ(empty_obj_it.raw_cursor(), nullptr);

    raw_view::arr_iter empty_arr_it = raw_view::arr_iter::from_raw(nullptr, 3u);
    EXPECT_FALSE(empty_arr_it.has_next());
    EXPECT_FALSE(empty_arr_it.peek().valid());
    empty_arr_it.advance();
    EXPECT_EQ(empty_arr_it.remaining(), 0u);
    EXPECT_EQ(empty_arr_it.raw_cursor(), nullptr);

    // Small (< 512 B) and large (>= 512 B) fast_root vs root_from_handle parity + cursor roundtrip.
    const std::string small_src = R"({"nested":{"a":1},"arr":[10,{"b":20},30],"tail":true})";
    const std::string large_src = R"({"pad":")" + std::string(700, 'q') + R"(","arr":[1,2,3],"end":9})";
    for (const std::string& src : {small_src, large_src}) {
        auto res = raw_doc::parse(src);
        ASSERT_TRUE(res);
        void* h = res.doc.release_handle();
        EXPECT_EQ(raw_doc::fast_root_from_handle(h).raw_ptr(), raw_doc::root_from_handle(h).raw_ptr());
        res.doc = raw_doc::adopt_handle(h);
    }

    auto res = raw_doc::parse(small_src);
    ASSERT_TRUE(res);
    raw_view root = res.doc.root();
    auto oit = root.members();
    EXPECT_EQ(oit.remaining(), 3u);
    auto oit_zero = raw_view::obj_iter::from_raw(oit.raw_cursor(), 0u);
    EXPECT_FALSE(oit_zero.has_next());
    EXPECT_EQ(oit_zero.raw_cursor(), nullptr);

    std::string keys;
    raw_view::obj_iter cur_obj = raw_view::obj_iter::from_raw(oit.raw_cursor(), oit.remaining());
    while (cur_obj.has_next()) {
        const auto m1 = cur_obj.peek();
        const auto m2 = cur_obj.peek();
        EXPECT_EQ(m1.key, m2.key);
        EXPECT_EQ(m1.value.raw_ptr(), m2.value.raw_ptr());
        keys += m1.key;
        cur_obj.advance();
        cur_obj = raw_view::obj_iter::from_raw(cur_obj.raw_cursor(), cur_obj.remaining());
    }
    EXPECT_EQ(keys, "nestedarrtail");
    EXPECT_EQ(cur_obj.remaining(), 0u);
    EXPECT_EQ(cur_obj.raw_cursor(), nullptr);

    raw_view arr = root.get("arr");
    auto ait = arr.elements();
    EXPECT_EQ(ait.remaining(), 3u);
    auto ait_zero = raw_view::arr_iter::from_raw(ait.raw_cursor(), 0u);
    EXPECT_FALSE(ait_zero.has_next());
    raw_view::arr_iter cur_arr = raw_view::arr_iter::from_raw(ait.raw_cursor(), ait.remaining());
    EXPECT_EQ(cur_arr.peek().as_uint(), 10u);
    cur_arr.advance();
    cur_arr = raw_view::arr_iter::from_raw(cur_arr.raw_cursor(), cur_arr.remaining());
    EXPECT_EQ(cur_arr.peek().get("b").as_uint(), 20u);
    cur_arr.advance();
    EXPECT_EQ(cur_arr.peek().as_uint(), 30u);
    cur_arr.advance();
    EXPECT_FALSE(cur_arr.has_next());
    EXPECT_EQ(cur_arr.raw_cursor(), nullptr);
}

TEST(RawViewTest, HasDuplicateKeysFastMatchesOutOfLine) {
    struct Case {
        std::string json;
        bool expected_dup;
    };
    auto make_obj = [](int n, bool dup_last) {
        std::string s = "{";
        for (int i = 0; i < n; ++i) {
            if (i > 0) s += ',';
            s += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
        }
        if (dup_last) {
            s += ",\"k0\":999";
        }
        s += "}";
        return s;
    };

    std::vector<Case> cases = {
        {"null", false},
        {"{}", false},
        {R"({"":1})", false},
        {R"({"":1,"":2})", true},
        {R"({"a":1,"b":2})", false},
        {R"({"a":1,"a":2})", true},
        {R"({"ab":1,"ac":2})", false},
        {R"({"ab":1,"ab":2})", true},
        {R"({"foo":1,"fbo":2,"fco":3})", false},
        {R"({"foo":1,"fbo":2,"foo":3})", true},
        {"{\"a\\u0000b\":1,\"a\\u0000c\":2}", false},
        {"{\"a\\u0000b\":1,\"a\\u0000b\":2}", true},
    };
    for (int n = 1; n <= 16; ++n) {
        cases.push_back({make_obj(n, false), false});
        cases.push_back({make_obj(n, true), true});
    }
    cases.push_back({make_obj(24, false), false});
    cases.push_back({make_obj(24, true), true});

    // Nested >16-key object containing unique and duplicate inner objects.
    std::string nested_prefix = "{";
    for (int i = 0; i < 20; ++i) {
        nested_prefix += "\"p" + std::to_string(i) + "\":" + std::to_string(i) + ",";
    }
    cases.push_back({nested_prefix + R"("inner":{"x":1,"y":2},"after":{"z":3}})", false});
    cases.push_back({nested_prefix + R"("inner":{"x":1,"x":2},"after":{"z":3}})", true});
    cases.push_back({nested_prefix + R"("inner":{"x":1},"after":{"z":3,"z":4}})", true});
    // Sibling after a >16-key object ensures subtree skip lands cleanly.
    cases.push_back({"[" + make_obj(20, false) + R"(,{"dup":1,"dup":2}])", true});
    cases.push_back({"[" + make_obj(20, false) + R"(,{"u1":1,"u2":2}])", false});

    // 16 distinct keys sharing identical (length, first, last) to force Bloom/interior checks.
    std::string same_fl_unique = "{";
    for (int i = 0; i < 16; ++i) {
        if (i > 0) same_fl_unique += ',';
        same_fl_unique += "\"a";
        same_fl_unique.push_back(static_cast<char>('a' + i));
        same_fl_unique += "z\":" + std::to_string(i);
    }
    cases.push_back({same_fl_unique + "}", false});
    cases.push_back({same_fl_unique + R"(,"amz":42})", true});

    // Exhaustive len=3..16 edge cases: empty key, embedded NUL, high-bit UTF-8 bytes.
    cases.push_back({R"({"":0,"a":1,"b":2})", false});
    cases.push_back({R"({"":0,"a":1,"":2})", true});
    cases.push_back({"{\"a\\u0000b\":1,\"a\\u0000c\":2,\"a\\u0000d\":3}", false});
    cases.push_back({"{\"a\\u0000b\":1,\"a\\u0000c\":2,\"a\\u0000b\":3}", true});
    cases.push_back({R"({"\u00e9a":1,"\u00e9b":2,"\u00e9c":3})", false});
    cases.push_back({R"({"\u00e9a":1,"\u00e9b":2,"\u00e9a":3})", true});

    // Nested >16-key object inside another >16-key object.
    cases.push_back({nested_prefix + R"("deep":)" + make_obj(20, false) + "}", false});
    cases.push_back({nested_prefix + R"("deep":)" + make_obj(20, true) + "}", true});

    for (const auto& tc : cases) {
        auto res = raw_doc::parse(tc.json);
        ASSERT_TRUE(res) << tc.json;
        EXPECT_EQ(res.doc.root().has_duplicate_keys_fast(), tc.expected_dup) << tc.json;
        EXPECT_EQ(res.doc.root().has_duplicate_keys(), tc.expected_dup) << tc.json;
        EXPECT_EQ(res.doc.has_duplicate_keys(), tc.expected_dup) << tc.json;
    }
}

TEST(RawViewTest, PlainAllocatorPathUnder512Bytes) {
    // Token-dense < 512 B payload triggers plain_realloc() growth.
    std::string dense_small = "[";
    for (int i = 0; i < 200; ++i) {
        if (i > 0) dense_small += ',';
        dense_small += '1';
    }
    dense_small += ']';
    const std::string b511 = R"({"p":")" + std::string(503, 'a') + R"("})";
    const std::string b512 = R"({"p":")" + std::string(504, 'a') + R"("})";
    ASSERT_EQ(b511.size(), 511u);
    ASSERT_EQ(b512.size(), 512u);

    const std::string payloads[] = {
        "null",
        "{}",
        R"({"id":"c","delta":{"content":"hi"}})",
        R"({"id":"bench-chat","object":"chat.completion.chunk","created":1,"model":"bench-model","choices":[{"index":0,"delta":{"content":"benchmark-ok:xxxxxxxxxxxx"},"finish_reason":null}]})",
        R"({"pad":")" + std::string(450, 'p') + R"("})",
        dense_small,
        b511,
    };
    for (const bool strict : {false, true}) {
        raw_parse_options opts;
        opts.reject_bom = true;
        opts.strict_memory_bound = strict;
        for (const auto& s : payloads) {
            ASSERT_LT(s.size(), 512u);
            auto res = raw_doc::parse(s, opts);
            ASSERT_TRUE(res) << "len=" << s.size();
            EXPECT_FALSE(res.used_native_simd);
            const std::size_t actual = res.doc.retained_bytes();
            const std::size_t bound = raw_doc::retained_size_bound(s.size());
            EXPECT_GT(actual, 0u);
            EXPECT_LE(actual, bound) << "strict=" << strict << " len=" << s.size();

            void* h = res.doc.release_handle();
            EXPECT_EQ(raw_doc::retained_bytes_from_handle(h), actual);
            raw_doc adopted = raw_doc::adopt_handle(h);
            EXPECT_EQ(adopted.retained_bytes(), actual);
            void* h2 = adopted.release_handle();
            raw_doc::destroy_handle(h2);
        }
        auto r512 = raw_doc::parse(b512, opts);
        ASSERT_TRUE(r512);
        EXPECT_LE(r512.doc.retained_bytes(), raw_doc::retained_size_bound(b512.size()));
    }
    // Exhausted iterator next() is a safe no-op returning invalid.
    raw_view::obj_iter done_obj;
    EXPECT_FALSE(done_obj.next().value.valid());
    raw_view::arr_iter done_arr;
    EXPECT_FALSE(done_arr.next().valid());
}

}  // namespace
