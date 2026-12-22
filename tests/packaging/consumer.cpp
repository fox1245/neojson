#include <neojson/json.hpp>
#include <neojson/raw_view.hpp>

#include <string>
#include <string_view>
#include <utility>

static_assert(NEOJSON_VERSION_MAJOR == 0 && NEOJSON_VERSION_MINOR == 2 && NEOJSON_VERSION_PATCH == 1,
              "unexpected NEOJSON_VERSION_* macros");
static_assert(sizeof(neojson::raw_view) == sizeof(void*), "raw_view must be pointer-sized");

int main() {
    if (std::string_view(NEOJSON_VERSION_STRING) != "0.2.1") {
        return 1;
    }

    const std::string input =
        R"({"service":"neojson-packaging-smoke","version":"0.2.1","items":[1,2,3,4,5],"meta":{"active":true,"note":"hello world from installed neojson target"}})";

    if (!neojson::json::accept(input)) {
        return 2;
    }

    neojson::json doc = neojson::json::parse(input);
    const auto& ro = std::as_const(doc);
    if (ro.at("service").get<std::string>() != "neojson-packaging-smoke") {
        return 3;
    }
    if (ro.at("items").size() != 5 || !ro.at("meta").at("active").get<bool>()) {
        return 4;
    }

    const std::string dumped = ro.dump();
    if (neojson::json::parse(dumped) != ro) {
        return 5;
    }

    doc.materialize();
    doc.merge_patch(neojson::json::parse(R"({"meta":{"active":false}})"));
    if (doc.at("meta").at("active").get<bool>()) {
        return 6;
    }

    const neojson::json patched = doc.patch(neojson::json::parse(R"([{"op":"replace","path":"/version","value":"0.2.1-rc"}])"));
    if (patched.at("version").get<std::string>() != "0.2.1-rc") {
        return 7;
    }

    auto raw = neojson::raw_doc::parse(input, neojson::raw_parse_options{64u, true, true});
    if (!raw || raw.doc.root().get("service").as_string() != "neojson-packaging-smoke" ||
        raw.doc.retained_bytes() > neojson::raw_doc::retained_size_bound(input.size())) {
        return 8;
    }
    void* raw_handle = raw.doc.release_handle();
    const neojson::raw_view fast_root = neojson::raw_doc::fast_root_from_handle(raw_handle);
    auto m_it = fast_root.members();
    auto m_cur = neojson::raw_view::obj_iter::from_raw(m_it.raw_cursor(), m_it.remaining());
    const neojson::raw_member first = m_cur.peek();
    m_cur.advance();
    const bool ok_cursor = (first.key == "service" && first.value.as_string() == "neojson-packaging-smoke" &&
                            m_cur.remaining() == 3u && !fast_root.has_duplicate_keys_fast());
    raw.doc = neojson::raw_doc::adopt_handle(raw_handle);
    if (!ok_cursor) {
        return 9;
    }

    const neojson::thread_cache_limits limits = neojson::get_thread_cache_limits();
    neojson::set_thread_cache_limits(limits);
    neojson::trim_thread_caches();

    return 0;
}
