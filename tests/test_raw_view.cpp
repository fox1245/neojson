#include <gtest/gtest.h>
#include <neojson/raw_view.hpp>

#include <cstdint>
#include <limits>
#include <string>
#include <utility>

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

}  // namespace
