// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "repair_internal.hpp"
#include "planner.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <locale>
#include <ostream>
#include <sstream>
#include <stdexcept>

#include <openssl/evp.h>
#include <unistd.h>

namespace cliprepair::repair_detail {

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

Digest digest(std::span<const std::uint8_t> bytes)
{
    Digest out{};
    unsigned size = 0;
    require(EVP_Digest(bytes.data(), bytes.size(), out.data(), &size, EVP_sha256(), nullptr) == 1 &&
            size == out.size(), "SHA-256 computation failed.");
    return out;
}

std::string sha256(std::string_view value)
{
    const auto bytes = digest({reinterpret_cast<const std::uint8_t*>(value.data()), value.size()});
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (auto v : bytes) {
        result += hex[v / 16];
        result += hex[v % 16];
    }
    return result;
}

bool is_digest(std::string_view value)
{
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == value.npos;
}

void quote(std::ostream& out, std::string_view value)
{
    constexpr char hex[] = "0123456789abcdef";
    out << '"';
    for (unsigned char ch : value) {
        if (ch == '"' || ch == '\\')
            out << '\\' << static_cast<char>(ch);
        else if (ch < 32)
            out << "\\u00" << hex[ch / 16] << hex[ch % 16];
        else
            out << static_cast<char>(ch);
    }
    out << '"';
}

std::string read_bound_file(SourceFile& file, size_t maximum)
{
    file.verify_stable();
    require(file.size() <= maximum, "Saved file exceeds the supported size.");
    std::string bytes(file.size(), '\0');
    for (size_t offset = 0; offset < bytes.size();) {
        const auto size = pread(file.descriptor(), bytes.data() + offset, bytes.size() - offset, offset);
        if (size < 0 && errno == EINTR)
            continue;
        require(size > 0, "Cannot read the complete saved file.");
        offset += size;
    }
    file.verify_stable();
    return bytes;
}

namespace {

// Compact preorder index. The input text stays pinned in memory for the lifetime of the index.
class Json {
    struct Token { std::uint32_t begin, end, next; };
    static constexpr auto missing = UINT32_MAX;
    std::vector<Token> tokens;
    std::string_view text;
    size_t cursor = 0;

    static bool digit(char ch) { return ch >= '0' && ch <= '9'; }
    char peek() const { return cursor < text.size() ? text[cursor] : '\0'; }

    void whitespace()
    {
        while (peek() == ' ' || peek() == '\t' || peek() == '\r' || peek() == '\n')
            ++cursor;
    }

    bool take(char ch)
    {
        if (cursor >= text.size() || text[cursor] != ch)
            return false;
        ++cursor;
        return true;
    }

    static unsigned hex4(std::string_view value)
    {
        unsigned result{};
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result, 16);
        require(value.size() == 4 && error == std::errc{} && end == value.data() + 4,
                "Invalid JSON Unicode escape.");
        return result;
    }

    static void append_utf8(std::string& str, unsigned cp)
    {
        if (cp < 0x80) {
            str += static_cast<char>(cp);
        } else {
            const unsigned length = cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
            str += static_cast<char>(((0xff00u >> length) & 0xffu) | (cp >> (6 * (length - 1))));
            for (unsigned i = length - 1; i; --i)
                str += static_cast<char>(0x80 | ((cp >> (6 * (i - 1))) & 63));
        }
    }

    std::string parse_string(bool decode)
    {
        require(take('"'), "Expected a JSON string.");
        std::string result;
        while (!take('"')) {
            require(cursor < text.size() && static_cast<unsigned char>(peek()) >= 32, "Invalid JSON string.");
            char ch = text[cursor++];
            if (ch == '\\') {
                ch = peek();
                require(cursor < text.size(), "Incomplete JSON escape.");
                ++cursor;
                switch (ch) {
                case '"': case '\\': case '/': break;
                case 'b': ch = '\b'; break;
                case 'f': ch = '\f'; break;
                case 'n': ch = '\n'; break;
                case 'r': ch = '\r'; break;
                case 't': ch = '\t'; break;
                case 'u': {
                    auto cp = hex4(text.substr(cursor, std::min<size_t>(4, text.size() - cursor)));
                    cursor += 4;
                    if (cp >= 0xd800 && cp <= 0xdbff) {
                        require(take('\\') && take('u'), "Missing JSON low surrogate.");
                        const auto low = hex4(text.substr(cursor, std::min<size_t>(4, text.size() - cursor)));
                        require(low >= 0xdc00 && low <= 0xdfff, "Invalid JSON low surrogate.");
                        cursor += 4;
                        cp = 0x10000 + ((cp - 0xd800) << 10) + low - 0xdc00;
                    }
                    require(cp < 0xdc00 || cp > 0xdfff, "Unexpected JSON low surrogate.");
                    if (decode)
                        append_utf8(result, cp);
                    continue;
                }
                default: throw std::runtime_error("Invalid JSON escape.");
                }
            }
            if (decode)
                result += ch;
        }
        return result;
    }

    void parse_number()
    {
        take('-');
        if (!take('0')) {
            require(peek() >= '1' && peek() <= '9', "Invalid JSON value.");
            while (digit(peek())) ++cursor;
        }
        if (take('.')) {
            require(digit(peek()), "Invalid JSON decimal.");
            while (digit(peek())) ++cursor;
        }
        if (take('e') || take('E')) {
            if (!take('+')) take('-');
            require(digit(peek()), "Invalid JSON exponent.");
            while (digit(peek())) ++cursor;
        }
    }

    void parse(unsigned depth)
    {
        whitespace();
        require(depth < 24 && tokens.size() < 20'000'000, "JSON structure exceeds supported limits.");
        const size_t id = tokens.size();
        tokens.push_back({std::uint32_t(cursor), 0, 0});
        const char ch = peek();
        if (ch == '[' || ch == '{') {
            ++cursor;
            const auto close = ch == '[' ? ']' : '}';
            whitespace();
            if (!take(close)) {
                do {
                    if (ch == '{') {
                        whitespace();
                        require(peek() == '"', "Invalid JSON member name.");
                        parse(depth + 1);
                        whitespace();
                        require(take(':'), "Missing JSON member separator.");
                    }
                    parse(depth + 1);
                    whitespace();
                } while (take(','));
                require(take(close), "Incomplete JSON container.");
            }
        } else if (ch == '"') {
            parse_string(false);
        } else if (text.substr(cursor, 4) == "true" || text.substr(cursor, 4) == "null") {
            cursor += 4;
        } else if (text.substr(cursor, 5) == "false") {
            cursor += 5;
        } else {
            parse_number();
        }
        tokens[id].end = cursor;
        tokens[id].next = tokens.size();
    }

    std::string_view raw(unsigned id) const
    {
        require(id < tokens.size(), "Missing JSON field.");
        const auto t = tokens[id];
        return text.substr(t.begin, t.end - t.begin);
    }

public:
    explicit Json(std::string_view bytes) : text(bytes)
    {
        parse(0);
        whitespace();
        require(cursor == text.size(), "Unexpected data after JSON.");
    }

    unsigned field(unsigned id, std::string_view key, bool optional = false)
    {
        require(raw(id).starts_with('{'), "Expected a JSON object.");
        unsigned found = missing;
        for (auto i = id + 1; i < tokens[id].next;) {
            const auto value = i + 1;
            if (string(i) == key) {
                require(found == missing, "Duplicate JSON field.");
                found = value;
            }
            i = tokens[value].next;
        }
        require(found != missing || optional, "Missing saved analysis field.");
        return found;
    }

    bool null(unsigned id) const { return id == missing || raw(id) == "null"; }
    bool present(unsigned id) const { return id != missing; }

    std::pair<size_t, size_t> location(unsigned id) const
    {
        require(present(id), "Missing JSON field.");
        return {tokens[id].begin, tokens[id].end};
    }

    std::string string(unsigned id)
    {
        require(raw(id).starts_with('"'), "Expected JSON text.");
        cursor = tokens[id].begin;
        return parse_string(true);
    }

    template<class T>
    T number(unsigned id) const
    {
        const auto s = raw(id);
        T number{};
        const auto [end, status] = std::from_chars(s.data(), s.data() + s.size(), number);
        require(status == std::errc{} && end == s.data() + s.size(), "Invalid JSON number.");
        if constexpr (std::is_floating_point_v<T>)
            require(std::isfinite(number), "Nonfinite JSON number.");
        return number;
    }

    bool boolean(unsigned id) const
    {
        const auto value = raw(id);
        require(value == "true" || value == "false", "Expected JSON Boolean.");
        return value == "true";
    }

    template<class F>
    void array(unsigned id, size_t limit, F&& visit) const
    {
        require(raw(id).starts_with('['), "Expected a JSON array.");
        size_t count = 0;
        for (auto i = id + 1; i < tokens[id].next; i = tokens[i].next) {
            require(count++ < limit, "Saved array exceeds its supported size.");
            visit(i);
        }
    }

    template<size_t N>
    std::array<unsigned, N> row(unsigned id) const
    {
        std::array<unsigned, N> result{};
        size_t count = 0;
        array(id, N, [&](auto entry) { result[count++] = entry; });
        require(count == N, "Saved row has incompatible columns.");
        return result;
    }
};

std::optional<Rational> rate(Json& j, unsigned id)
{
    if (j.null(id)) return std::nullopt;
    const Rational result{j.number<int>(j.field(id, "numerator")), j.number<int>(j.field(id, "denominator"))};
    require(result.numerator > 0 && result.denominator > 0, "Invalid saved rational rate.");
    return result;
}

cr_model_v1 model(Json& j, unsigned id)
{
    const auto kind = j.string(j.field(id, "kind"));
    const unsigned type = kind == "fixed" ? CR_FIXED : kind == "rational-alternating" ? CR_ALTERNATING :
        kind == "rational" ? CR_RATIONAL : 0;
    require(type != 0, "Saved analysis has no supported cadence model.");
    return {type, j.number<unsigned>(j.field(id, "period")), j.number<unsigned>(j.field(id, "kept_per_period")),
            j.number<unsigned>(j.field(id, "phase"))};
}

std::vector<std::uint32_t> indices(Json& j, unsigned id, size_t limit)
{
    std::vector<std::uint32_t> values;
    j.array(id, limit, [&](auto i) { values.push_back(j.number<std::uint32_t>(i)); });
    return values;
}

void columns(Json& j, std::string_view key, std::initializer_list<std::string_view> expected)
{
    auto it = expected.begin();
    j.array(j.field(0, key), expected.size(), [&](auto id) {
        require(j.string(id) == *it++, "Saved analysis column layout mismatch.");
    });
    require(it == expected.end(), "Missing saved analysis columns.");
}

bool same_rate(std::optional<Rational> a, std::optional<Rational> b)
{
    return a.has_value() == b.has_value() && (!a || equal_rate(*a, *b));
}

void verify_plan(Json& j, DetectionResult& r)
{
    const auto id = j.field(0, "plan");
    const auto& p = r.plan;
    const auto v = [&](std::string_view key) { return indices(j, j.field(id, key), r.frames.size()); };
    const auto version = j.string(j.field(id, "planner_version"));
    require((version == "0.1.1" || version == "0.1.0") && !j.boolean(j.field(id, "repair_authorized")) &&
        same_rate(p.input_rate, rate(j, j.field(id, "input_rate"))) &&
        same_rate(p.output_rate, rate(j, j.field(id, "output_rate"))) &&
        p.cfr == j.boolean(j.field(id, "verified_cfr")) &&
        p.endpoint_compatible == j.boolean(j.field(id, "endpoint_compatible")) &&
        p.review_required == j.boolean(j.field(id, "review_required")) &&
        p.keep == v("keep_indices") && p.remove == v("remove_indices") &&
        p.conflicts == v("model_conflicts") && p.unresolved == v("unresolved_conflicts") &&
        p.terminal_alternative == v("possible_terminal_padding"), "Saved plan disagrees with its analysis evidence.");
    size_t corrections = 0;
    j.array(j.field(id, "corrections"), p.corrections.size(), [&](auto row) {
        const auto& correction = p.corrections[corrections++];
        const auto drop = j.field(row, "remove");
        require(j.number<unsigned>(j.field(row, "keep")) == correction.keep &&
                j.null(drop) == !correction.remove && (j.null(drop) || j.number<unsigned>(drop) == *correction.remove) &&
                j.boolean(j.field(row, "review_required")), "Saved correction disagrees with its evidence.");
    });
    require(corrections == p.corrections.size(), "Saved corrections are incomplete.");
}

constexpr size_t maximum_saved_analysis = 256 * 1024 * 1024;
constexpr size_t maximum_conflict_decisions = 4096;
constexpr auto manual_field = "manual_conflict_resolution";

struct DecisionLocation {
    size_t begin, end;
    bool present;
};

std::string_view action_name(ConflictAction action)
{
    switch (action) {
    case ConflictAction::keep: return "keep";
    case ConflictAction::remove: return "remove";
    case ConflictAction::unresolved: return "unresolved";
    }
    throw std::runtime_error("Unsupported manual conflict action.");
}

ConflictAction parse_action(const std::string& action)
{
    for (auto candidate : {ConflictAction::keep, ConflictAction::remove, ConflictAction::unresolved})
        if (action == action_name(candidate))
            return candidate;
    throw std::runtime_error("Unsupported manual conflict action.");
}

void verify_decision(const DetectionResult& evidence, const ConflictDecision& decision)
{
    require(decision.problem_group == "duplicate-frames" && decision.problem_group == evidence.settings.group,
            "Manual conflict decision does not belong to the saved problem group.");
    require(decision.frame_index > 0 && std::ranges::binary_search(evidence.plan.unresolved, decision.frame_index),
            "Manual decisions are limited to unresolved frames in the original algorithm plan.");
    action_name(decision.action);
    require(decision.note.size() <= 1024, "Manual conflict note exceeds the supported size.");
}

void apply_decisions(SavedAnalysis& saved)
{
    auto plan = saved.evidence.plan;
    std::map<std::uint32_t, ConflictAction> active;
    for (const auto& decision : saved.decisions) {
        if (decision.action == ConflictAction::unresolved) {
            require(active.erase(decision.frame_index) == 1, "Cannot reset a conflict without a manual decision.");
        } else {
            active[decision.frame_index] = decision.action;
        }
    }
    const auto drop = [&](auto index) {
        const auto found = active.find(index);
        return found != active.end() && found->second == ConflictAction::remove;
    };
    for (const auto& [index, action] : active)
        if (action == ConflictAction::remove)
            plan.remove.push_back(index);
    std::ranges::sort(plan.remove);
    std::erase_if(plan.keep, drop);
    std::erase_if(plan.unresolved, [&](auto index) { return active.contains(index); });
    require(complete_partition(plan, saved.evidence.frames.size()), "The manual plan does not contain a complete frame partition.");
    plan.endpoint_compatible = plan.input_rate && plan.output_rate &&
        compatible_duration(saved.evidence.frames.size(), *plan.input_rate, plan.keep.size(), *plan.output_rate);
    saved.reviewed = std::move(plan);
}

SavedAnalysis read_analysis_bytes(std::string_view raw, DecisionLocation* location = nullptr)
{
    Json j(raw);
    const auto at = [&](std::string_view key) { return j.field(0, key); };
    require(j.string(at("schema")) == "cliprepair.duplicate-frames-analysis", "Unsupported saved analysis schema.");
    for (const auto key : {"schema_version", "algorithm_abi", "frame_data_version", "raster_version",
                          "pair_measurement_version", "cadence_data_version"})
        require(j.number<unsigned>(at(key)) == 1, "Unsupported analysis version.");
    columns(j, "frame_columns", {"index", "pts", "duration_ticks", "flags", "crc32_ieee"});
    columns(j, "pair_columns", {"index", "mean_abs", "p20", "p50", "p90", "p99", "max_abs", "max_excess",
                                "changed_fraction", "candidate", "valid"});
    SavedAnalysis saved;
    saved.digest = sha256(raw);
    auto& r = saved.evidence;
    const auto settings = at("settings");
    r.settings.group = j.string(j.field(settings, "group"));
    r.settings.algorithm = j.string(j.field(settings, "algorithm"));
    require(r.settings.group == "duplicate-frames" && r.settings.algorithm == "auto",
            "Saved analysis requires the automatic duplicate-frame chain.");
    const auto source = at("source");
    auto& s = r.decoded.source;
    r.sha256 = j.string(j.field(source, "sha256"));
    require(is_digest(r.sha256) && j.string(j.field(source, "digest_algorithm")) == "sha256" &&
            j.string(j.field(source, "digest_scope")) == "complete-file", "Missing or invalid complete source SHA-256.");
    s.file_size = j.number<std::uintmax_t>(j.field(source, "file_size_bytes"));
    s.stream_index = j.number<int>(j.field(source, "stream_index"));
    s.width = j.number<int>(j.field(source, "width"));
    s.height = j.number<int>(j.field(source, "height"));
    s.pixel_format = j.string(j.field(source, "pixel_format"));
    require(s.file_size && s.stream_index >= 0 && s.stream_index < 64 && s.width > 0 && s.height > 0 &&
            std::int64_t(s.width) * s.height <= 8192LL * 8192, "Invalid saved stream properties.");
    const auto time = rate(j, j.field(source, "time_base"));
    require(time.has_value(), "Missing source time base.");
    s.time_base = *time;
    s.nominal_frame_rate = rate(j, j.field(source, "nominal_rate"));
    s.average_frame_rate = rate(j, j.field(source, "average_rate"));
    const auto start = j.field(source, "start_pts");
    if (!j.null(start)) s.start_pts = j.number<std::int64_t>(start);
    const auto coverage = at("coverage");
    const auto count = j.number<size_t>(j.field(coverage, "end_frame"));
    require(count >= 3 && count <= maximum_frames &&
            j.string(j.field(coverage, "decode")) == "sequential" &&
            j.number<unsigned>(j.field(coverage, "first_frame")) == 0 &&
            j.number<size_t>(j.field(coverage, "measurement_rows")) == count - 1 &&
            j.number<size_t>(j.field(coverage, "validated_pairs")) == count - 1, "Incomplete saved coverage.");
    j.array(at("frames"), count, [&](auto id) {
        const auto c = j.row<5>(id);
        const auto flags = j.number<unsigned>(c[3]);
        require((flags & ~511u) == 0 && bool(flags & CR_HAS_PTS) == !j.null(c[1]) &&
                bool(flags & CR_HAS_DURATION) == !j.null(c[2]), "Invalid saved frame flags.");
        const auto dur = j.null(c[2]) ? 0 : j.number<std::int64_t>(c[2]);
        require(j.null(c[2]) || dur > 0, "Invalid saved frame duration.");
        j.number<std::uint32_t>(c[4]);
        r.frames.push_back({j.number<std::uint64_t>(c[0]), j.null(c[1]) ? 0 : j.number<std::int64_t>(c[1]),
                            dur, flags, 0});
    });
    j.array(at("pairs"), count - 1, [&](auto id) {
        const auto c = j.row<11>(id);
        r.pairs.push_back({j.number<std::uint64_t>(c[0]), j.number<double>(c[1]), j.number<double>(c[2]),
            j.number<double>(c[3]), j.number<double>(c[4]), j.number<double>(c[5]), j.number<double>(c[6]),
            j.number<double>(c[7]), j.number<double>(c[8]), j.number<unsigned>(c[9]), j.number<unsigned>(c[10])});
    });
    require(r.frames.size() == count && r.pairs.size() == count - 1, "Saved measurement arrays are incomplete.");
    r.decoded.frames.resize(count);
    const auto cadence = at("cadence");
    require(!j.null(cadence) && j.boolean(j.field(cadence, "supported")), "Saved analysis has no supported cadence.");
    const auto score = [&](std::string_view key) { return j.number<double>(j.field(cadence, key)); };
    r.cadence = cr_cadence_v1{model(j, j.field(cadence, "model")), score("score"), score("margin"),
        score("exact_model_margin"), score("phase_margin"), 1,
        unsigned(j.string(j.field(cadence, "search_mode")) == "general-rational-full"),
        j.boolean(j.field(cadence, "exact_ratio_ambiguous")), j.boolean(j.field(cadence, "phase_ambiguous")),
        j.number<unsigned>(j.field(cadence, "candidate_ratios")), 0};
    j.array(at("validation"), count - 1, [&](auto id) {
        const auto status = j.string(j.field(id, "status"));
        require(status == "supports" || status == "uninformative", "Saved cadence coverage contains contrary evidence.");
        const auto value = j.field(id, "score");
        const auto support = status == "supports";
        require(support ? !j.null(value) && j.number<double>(value) >= .55 : j.null(value),
                "Invalid saved window evidence.");
        r.validation.push_back({j.number<std::uint64_t>(j.field(id, "first")),
            j.number<std::uint64_t>(j.field(id, "end")), support ? j.number<double>(value) : 0.,
            support ? CR_SUPPORTS : CR_UNINFORMATIVE, 0});
    });
    r.discovery = indices(j, at("discovery_order"), r.validation.size());
    j.array(at("alternatives"), 8, [&](auto id) {
        r.alternatives.push_back({model(j, j.field(id, "model")), j.number<double>(j.field(id, "score")),
                                  j.number<double>(j.field(id, "decision_disagreement"))});
    });
    const auto signatures = j.field(0, "correspondence", true);
    if (!j.null(signatures)) {
        require(j.number<unsigned>(j.field(signatures, "version")) == 1, "Unsupported signature version.");
        j.array(j.field(signatures, "frames"), count, [&](auto entry) {
            const auto c = j.row<8>(entry);
            FrameSignature f;
            for (size_t t = 0; t < 4; ++t) {
                const auto read = [&](auto id) {
                    const auto text = j.string(id);
                    require(text.size() == 16 && text.find_first_not_of("0123456789abcdef") == text.npos,
                            "Invalid correspondence signature word.");
                    std::uint64_t word = 0;
                    std::from_chars(text.data(), text.data() + text.size(), word, 16);
                    return word;
                };
                f.valid[t] = read(c[t]);
                f.positive[t] = read(c[t + 4]);
                require(!(f.positive[t] & ~f.valid[t]) && !(f.valid[t] >> 52), "Invalid correspondence bits.");
            }
            r.signatures.push_back(f);
        });
        require(r.signatures.size() == count, "Signature coverage is incomplete.");
    }
    validate_detection(r);
    r.plan = make_repair_plan(r);
    verify_plan(j, r);
    require(complete_partition(r.plan, count), "Saved repair requires verified CFR and complete coverage.");
    const auto plan = at("plan");
    const auto manual = j.field(plan, manual_field, true);
    if (j.present(manual)) {
        require(j.number<unsigned>(j.field(manual, "version")) == 1, "Unsupported manual conflict resolution version.");
        j.array(j.field(manual, "decisions"), maximum_conflict_decisions, [&](auto entry) {
            const auto note = j.field(entry, "note", true);
            ConflictDecision decision{j.string(j.field(entry, "problem_group")),
                j.number<std::uint32_t>(j.field(entry, "frame_index")), parse_action(j.string(j.field(entry, "action"))),
                j.present(note) ? j.string(note) : std::string{}};
            verify_decision(r, decision);
            saved.decisions.push_back(std::move(decision));
        });
        require(!saved.decisions.empty(), "Manual conflict decision history is empty.");
        apply_decisions(saved);
        if (location) {
            const auto [begin, end] = j.location(manual);
            *location = {begin, end, true};
        }
    } else if (location) {
        const auto closing_brace = j.location(plan).second - 1;
        *location = {closing_brace, closing_brace, false};
    }
    return saved;
}

}

SavedAnalysis read_analysis(SourceFile& file)
{
    return read_analysis_bytes(read_bound_file(file, maximum_saved_analysis));
}

std::string selection_blocker(const RepairPlan& plan)
{
    if (!plan.cfr)
        return "Saved repair requires verified CFR and complete coverage.";
    if (!plan.unresolved.empty())
        return "Saved repair has " + std::to_string(plan.unresolved.size()) +
            " unresolved frame conflicts. Inspect plan.unresolved_conflicts.";
    return {};
}

bool valid_terminal_trim(const RepairPlan& plan)
{
    const auto& padding = plan.terminal_alternative;
    return !padding.empty() && padding.front() > 0 && padding.size() < plan.keep.size() &&
        std::equal(padding.rbegin(), padding.rend(), plan.keep.rbegin());
}

void write_conflict_decisions(std::ostream& out, const std::vector<ConflictDecision>& decisions)
{
    out << "{\"version\":1,\"decisions\":[";
    bool first = true;
    for (const auto& decision : decisions) {
        if (!first) out << ',';
        first = false;
        out << "{\"problem_group\":";
        quote(out, decision.problem_group);
        out << ",\"frame_index\":" << decision.frame_index << ",\"action\":";
        quote(out, action_name(decision.action));
        out << ",\"note\":";
        quote(out, decision.note);
        out << '}';
    }
    out << "]}";
}

}

namespace cliprepair {

ConflictPlanReview inspect_conflict_plan(const std::filesystem::path& path)
{
    using namespace repair_detail;
    SourceFile file(path);
    auto saved = read_analysis(file);
    file.verify_stable();
    const auto& plan = saved.selection();
    const bool trim_ok = valid_terminal_trim(plan) && plan.input_rate && plan.output_rate &&
        compatible_duration(saved.evidence.frames.size(), *plan.input_rate,
                            plan.keep.size() - plan.terminal_alternative.size(), *plan.output_rate);
    return {std::move(saved.decisions), plan.keep, plan.remove, plan.unresolved,
            plan.endpoint_compatible, trim_ok, selection_blocker(plan)};
}

std::string record_conflict_decision(const std::filesystem::path& path, const ConflictDecision& decision)
{
    using namespace repair_detail;
    SourceFile file(path);
    auto raw = read_bound_file(file, maximum_saved_analysis);
    DecisionLocation location{};
    auto saved = read_analysis_bytes(raw, &location);
    verify_decision(saved.evidence, decision);
    require(saved.decisions.size() < maximum_conflict_decisions, "Manual conflict decision history exceeds the supported size.");
    saved.decisions.push_back(decision);
    apply_decisions(saved);

    std::ostringstream manual;
    manual.imbue(std::locale::classic());
    if (!location.present)
        manual << ",\"" << manual_field << "\":";
    write_conflict_decisions(manual, saved.decisions);
    raw.replace(location.begin, location.end - location.begin, manual.str());
    require(raw.size() <= maximum_saved_analysis, "Saved file exceeds the supported size.");
    file.verify_stable();
    return raw;
}

}
