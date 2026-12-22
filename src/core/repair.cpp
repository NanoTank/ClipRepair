// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "repair_internal.hpp"
#include "planner.hpp"
#include "processing.hpp"
#include "selection.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <exception>
#include <fstream>
#include <locale>
#include <numeric>
#include <sstream>
#include <stdexcept>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace cliprepair {
namespace {

using namespace repair_detail;
using Wide = __int128_t;
namespace fs = std::filesystem;

struct Descriptor {
    int value;
    ~Descriptor() { if (value >= 0) close(value); }
};

class Scratch {
public:
    explicit Scratch(const fs::path& parent)
    {
        auto name = (parent / ".cliprepair-XXXXXXXX").string();
        require(mkdtemp(name.data()) != nullptr, "Cannot create a private staging directory.");
        root = std::move(name);
    }

    ~Scratch()
    {
        std::error_code ignored;
        for (const auto* name : {"selection.filter", "candidate.mkv", "candidate.mp4"})
            fs::remove(root / name, ignored);
        fs::remove(root, ignored);
    }

    fs::path root;
};

std::string suffix(Encoder encoder) { return encoder == Encoder::ffv1 ? ".mkv" : ".mp4"; }

std::string rate_text(Rational rate)
{
    return std::to_string(rate.numerator) + '/' + std::to_string(rate.denominator);
}

fs::path destination_path(const RepairRequest& r)
{
    require(!r.destination.empty() && r.destination.extension() == suffix(r.encoder),
            "Destination extension does not match the approved encoder.");
    const auto path = fs::absolute(r.destination);
    return fs::canonical(path.parent_path()) / path.filename();
}

void require_new(const fs::path& path)
{
    std::error_code error;
    require(fs::symlink_status(path, error).type() == fs::file_type::not_found,
            "The destination already exists or is inaccessible.");
}

bool same_inode(int a, int b)
{
    struct stat one{}, two{};
    require(fstat(a, &one) == 0 && fstat(b, &two) == 0, "Cannot verify file identity.");
    return one.st_dev == two.st_dev && one.st_ino == two.st_ino;
}

Execution recipe(const RepairRequest& request, const SavedAnalysis& analysis)
{
    const auto& p = analysis.selection();
    const auto& cadence = *analysis.evidence.cadence;
    if (const auto blocker = selection_blocker(p); !blocker.empty())
        throw std::runtime_error(blocker);
    require(p.input_rate && p.output_rate && p.unresolved.empty() && p.cfr,
            "The analysis does not contain a transferable, conflict-free recipe.");
    require(cadence.score >= .70 && cadence.margin >= (cadence.rational_search ? .10 : .12),
            "Saved cadence evidence is insufficient.");
    if (cadence.ratio_ambiguous)
        require(request.confirmed_rate && equal_rate(*request.confirmed_rate, *p.output_rate),
                "The proposed ambiguous ratio requires an explicit matching rate confirmation.");
    if (cadence.phase_ambiguous)
        require(request.confirmed_phase && *request.confirmed_phase == cadence.model.phase,
                "The proposed ambiguous phase requires explicit confirmation.");
    if (request.confirmed_rate)
        require(equal_rate(*request.confirmed_rate, *p.output_rate), "The confirmed rate disagrees with the saved recipe.");
    if (request.confirmed_phase)
        require(*request.confirmed_phase == cadence.model.phase, "The confirmed phase disagrees with the saved recipe.");
    Execution result;
    result.keep = p.keep;
    result.rate = *p.output_rate;
    if (request.variant == PlanVariant::trim_terminal) {
        const auto& padding = p.terminal_alternative;
        require(valid_terminal_trim(p),
                "No valid terminal-only trim was proposed by the planner.");
        result.keep.resize(result.keep.size() - padding.size());
    }
    require(compatible_duration(analysis.evidence.frames.size(), *p.input_rate, result.keep.size(), result.rate),
            "The selected variant exceeds the approved duration tolerance.");
    return result;
}

void set_clock(Execution& execution, const Media& media)
{
    const auto base = media.video.time_base;
    const auto first = media.frames.front().pts;
    require(first >= 0, "A negative video origin requires an unsupported muxing workflow.");
    const auto clock = std::lcm(std::int64_t(base.denominator), std::int64_t(execution.rate.numerator));
    require(clock > 0 && clock <= 1'000'000'000, "A shared encoder time base cannot represent this video origin and rate.");
    const Wide start = Wide{first} * base.numerator * (clock / base.denominator);
    const auto step = (clock / execution.rate.numerator) * execution.rate.denominator;
    require(start + Wide{execution.keep.size()} * step < (Wide{1} << 53),
            "The exact FFmpeg timestamp expression would exceed its integer precision.");
    execution.clock = int(clock);
    execution.start = std::int64_t(start);
    execution.step = step;
}

std::string_view input_format(const Media& media)
{
    const std::string_view formats = media.video.container;
    const auto name = formats.substr(0, formats.find(','));
    require(name == "mov" || name == "matroska" || name == "avi", "Unsupported input container for repair.");
    return name;
}

void compatible_streams(const Media& media, const RepairRequest& request)
{
    input_format(media);
    require(request.quality <= 51 && (request.encoder == Encoder::h264 || request.quality == 0),
            "Quality must be 0 for FFV1, or 0–51 for H.264.");
    for (const auto& audio : media.audio) {
        if (request.encoder == Encoder::ffv1) {
            require(audio.codec.starts_with("pcm_") && audio.packets.front().pts >= 0,
                    "FFV1/MKV repair requires compatible PCM audio. Choose H.264/MP4 explicitly for AAC.");
        } else {
            require(audio.codec == "aac", "The H.264/MP4 repair profile supports AAC packet copy.");
        }
    }
}

std::string recipe_digest(const Execution& execution)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    for (auto index : execution.keep)
        stream << index << '\n';
    return sha256(stream.str());
}

std::string timeline_digest(const Media& media)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << rate_text(media.video.time_base) << '\n';
    for (const auto& frame : media.frames)
        stream << frame.index << ',' << frame.pts << ',' << frame.duration << '\n';
    return sha256(stream.str());
}

std::string create_binding(const RepairRequest& r, const SavedAnalysis& a, const Media& m,
                           std::string_view target_sha, size_t target_bytes, const fs::path& dest,
                           const Execution& e, const Correspondence& c)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::boolalpha;
    out << "{\"schema\":\"cliprepair.repair-binding/1\"";
    const auto field = [&](std::string_view key, std::string_view value) {
        out << ',';
        quote(out, key);
        out << ':';
        quote(out, value);
    };
    field("analysis_sha256", a.digest);
    field("recipe_sha256", recipe_digest(e));
    if (!a.decisions.empty()) {
        out << ",\"manual_conflict_resolution\":";
        write_conflict_decisions(out, a.decisions);
    }
    field("original_sha256", a.evidence.sha256);
    field("target_sha256", target_sha);
    field("target_timeline_sha256", timeline_digest(m));
    field("source_policy", r.policy == SourcePolicy::exact ? "exact" : "transfer");
    field("transfer_check", r.policy == SourcePolicy::exact ? "unused" :
          r.transfer == TransferCheck::assisted ? "assisted" : "timeline");
    field("correspondence", name(c.status));
    field("variant", r.variant == PlanVariant::conservative ? "conservative" : "trim-terminal");
    field("destination", dest.string());
    field("encoder", r.encoder == Encoder::ffv1 ? "ffv1" : "h264");
    field("review_note", r.review_note);
    field("input_rate", rate_text(*a.evidence.plan.input_rate));
    field("output_rate", rate_text(e.rate));
    field("confirmed_rate", r.confirmed_rate ? rate_text(*r.confirmed_rate) : "");
    out << ",\"confirmed_phase\":";
    if (r.confirmed_phase) out << *r.confirmed_phase; else out << "null";
    out << ",\"original_frames\":" << a.evidence.frames.size() << ",\"target_byte_length\":" << target_bytes
        << ",\"target_stream_index\":" << m.video.stream_index << ",\"target_frames\":" << m.frames.size()
        << ",\"index_mapping\":\"identity\"" << ",\"output_frames\":" << e.keep.size()
        << ",\"target_time_base\":";
    quote(out, rate_text(m.video.time_base));
    out << ",\"target_start_pts\":" << m.frames.front().pts
        << ",\"target_last_pts\":" << m.frames.back().pts
        << ",\"target_last_duration\":" << m.frames.back().duration
        << ",\"output_clock\":" << e.clock << ",\"output_start\":" << e.start
        << ",\"output_step\":" << e.step << ",\"quality\":" << r.quality
        << ",\"alignment_declared\":" << r.alignment_declared
        << ",\"matching_anchors\":" << c.anchors << ",\"unverified_frames\":" << c.unverified
        << ",\"displaced_evidence\":" << c.displaced << ",\"unverified_intervals\":[";
    bool first = true;
    for (const auto& [begin, end] : c.unverified_ranges) {
        if (!first) out << ',';
        first = false;
        out << '[' << begin << ',' << end << ']';
    }
    out << "],\"audio_streams\":[";
    first = true;
    for (const auto& stream : m.audio) {
        if (!first) out << ',';
        first = false;
        out << "{\"index\":" << stream.index << ",\"codec\":";
        quote(out, stream.codec);
        out << ",\"packets\":" << stream.packets.size() << '}';
    }
    out << ']';
    field("verification_limit", c.status == Correspondence::Status::exact ? "Complete source SHA-256 binding." :
        r.transfer == TransferCheck::timeline ?
            "The operator confirms no insertions, deletions, reorder or retiming; equal timing cannot prove content alignment." :
            "Structural anchors can support index alignment. Obscured or weakly informative slots remain unverified.");
    if (r.policy == SourcePolicy::transfer)
        field("edited_slot_effect", "The original selection also removes edited slots and may change animated overlays.");
    out << "}\n";
    return out.str();
}

std::string summary(const SavedAnalysis& a, const Media& m, const Execution& e, const RepairRequest& r,
                    const Correspondence& c, std::string_view target_sha)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "Original SHA-256 " << a.evidence.sha256 << '\n' << "Target SHA-256 " << target_sha << '\n'
        << m.frames.size() << " input frames at " << rate_text(*a.evidence.plan.input_rate)
        << " FPS, " << e.keep.size() << " retained at " << rate_text(e.rate) << " FPS, "
        << (m.frames.size() - e.keep.size()) << " removals\n"
        << "Video starts at " << e.start << '/' << e.clock << " s. Output duration "
        << static_cast<double>(e.keep.size()) * e.rate.denominator / e.rate.numerator << " s.\n"
        << "Variant " << (r.variant == PlanVariant::conservative ? "conservative" : "trim-terminal")
        << ". " << m.audio.size() << " copied audio streams. Correspondence " << name(c.status) << ".\n";
    for (const auto& reason : a.evidence.plan.reasons)
        out << (a.decisions.empty() ? "Review " : "Original planner finding: ") << reason << '\n';
    if (const auto count = a.resolved_conflicts())
        out << count << " original frame conflicts have explicit manual decisions. Review the decision history.\n";
    if (r.policy == SourcePolicy::transfer) {
        out << "The original selection also removes edited slots and may change animated overlays.\n";
        if (r.transfer == TransferCheck::assisted)
            out << c.anchors << " matching anchors, " << c.unverified << " frames without visual verification.\n";
        else
            out << "Timeline equality cannot independently establish content alignment.\n";
    }
    return out.str();
}

Correspondence correspondence(const RepairRequest& r, const SavedAnalysis& saved, const Media& m,
                              std::unique_ptr<SourceFile>& evidence_reference, unsigned budget,
                              const ProcessingProgress& phases)
{
    if (r.policy == SourcePolicy::exact)
        return {};
    if (r.transfer == TransferCheck::timeline) {
        Correspondence result;
        result.status = r.alignment_declared ? Correspondence::Status::declared : Correspondence::Status::inconclusive;
        result.unverified = m.frames.size();
        result.unverified_ranges.emplace_back(0, m.frames.size());
        return result;
    }

    if (!saved.evidence.signatures.empty())
        return compare(saved.evidence.signatures, m.signatures);
    if (!r.original.empty()) {
        evidence_reference = std::make_unique<SourceFile>(r.original);
        Phase hash(phases, "Preparation / reference SHA-256");
        require(evidence_reference->size() == saved.evidence.decoded.source.file_size &&
                evidence_reference->digest() == saved.evidence.sha256,
                "The correspondence reference SHA-256 differs from the original.");
        hash.finish();
        Phase decode(phases, "Preparation / reference decode", saved.evidence.frames.size());
        const auto reference = scan(*evidence_reference, {.signatures = true, .thread_budget = budget,
                                                          .progress = phases ? &decode : nullptr});
        check_timeline(reference, saved, *saved.evidence.plan.input_rate, true);
        decode.finish();
        return compare(reference.signatures, m.signatures);
    }
    Correspondence unavailable;
    unavailable.status = Correspondence::Status::inconclusive;
    unavailable.unverified = m.frames.size();
    unavailable.unverified_ranges.emplace_back(0, m.frames.size());
    return unavailable;
}

struct Prepared {
    const unsigned budget;
    SourceFile analysis_file;
    SavedAnalysis analysis;
    SourceFile target_file;
    std::unique_ptr<SourceFile> evidence_reference;
    std::string target_sha;
    fs::path destination;
    Execution execution;
    Media target;
    Correspondence match;
    std::string json;

    Prepared(const RepairRequest& r, bool hashes, const ProcessingProgress& phases) :
        budget(thread_budget(r.threads)), analysis_file(r.analysis), target_file(r.source), destination(destination_path(r))
    {
        {
            Phase phase(phases, "Preparation / saved evidence and recipe");
            analysis = read_analysis(analysis_file);
            execution = recipe(r, analysis);
            phase.finish();
        }
        Phase hash(phases, "Preparation / target SHA-256");
        target_sha = target_file.digest();
        require(r.review_note.size() <= 4096, "Review note exceeds the supported size.");
        if (r.policy == SourcePolicy::exact)
            require(target_file.size() == analysis.evidence.decoded.source.file_size &&
                    target_sha == analysis.evidence.sha256, "Exact-source SHA-256 or byte length mismatch.");
        hash.finish();
        const bool assisted = r.policy == SourcePolicy::transfer && r.transfer == TransferCheck::assisted;
        {
            Phase phase(phases, "Preparation / target decode and evidence", analysis.evidence.frames.size());
            target = scan(target_file, {.signatures = assisted, .perceptual = hashes && r.quality > 0,
                                        .selection = hashes ? &execution.keep : nullptr, .thread_budget = budget,
                                        .progress = phases ? &phase : nullptr});
            phase.finish();
        }
        Phase verify(phases, "Preparation / timeline and compatibility");
        check_timeline(target, analysis, *analysis.evidence.plan.input_rate, r.policy == SourcePolicy::exact);
        compatible_streams(target, r);
        set_clock(execution, target);
        verify.finish();
        match = correspondence(r, analysis, target, evidence_reference, budget, phases);
        Phase bind(phases, "Preparation / approval binding");
        json = create_binding(r, analysis, target, target_sha, target_file.size(), destination, execution, match);
        stable();
        bind.finish();
    }

    void stable() const
    {
        target_file.verify_stable();
        analysis_file.verify_stable();
        if (evidence_reference) evidence_reference->verify_stable();
    }

    void require_ready() const
    {
        require(match.status != Correspondence::Status::conflict, "Assisted verification found contradictory temporal mapping.");
        require(match.status != Correspondence::Status::inconclusive,
                "Correspondence is inconclusive. A separate timeline policy requires an explicit alignment declaration.");
    }
};

std::uint64_t write_filter(const Prepared& prepared, const fs::path& file)
{
    const auto& execution = prepared.execution;
    const auto selection = frame_selection(execution.keep, prepared.target.frames.size(),
                                           prepared.analysis.evidence.cadence->model);
    std::ofstream out(file);
    out.imbue(std::locale::classic());
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "select='" << selection << "',settb=" << execution.rate.denominator << '/' << execution.rate.numerator
        << ",setpts=N,fps=" << rate_text(execution.rate) << ":start_time=0:eof_action=pass"
        << ",settb=1/" << execution.clock << ",setpts=N*" << execution.step << '+' << execution.start << '\n';
    out.close();
    return fs::file_size(file);
}

std::vector<std::string> arguments(const Prepared& p, const RepairRequest& r, std::string filter,
                                   std::string destination)
{
    const auto& v = p.target;
    const auto& e = p.execution;
    const auto threads = encoding_threads(p.budget, r.encoder == Encoder::h264 && r.quality > 0);
    const auto slices = r.encoder == Encoder::ffv1 ? ffv1_slices(threads.encoder, v.video.width, v.video.height) : 0;
    std::vector<std::string> args{
        "/usr/bin/ffmpeg", "-hide_banner", "-loglevel", "error", "-xerror", "-nostdin", "-n", "-copyts",
        "-protocol_whitelist", "file", "-threads:v", std::to_string(threads.decoder), "-noautorotate",
        "-f", std::string(input_format(v))};
    if (input_format(v) == "mov")
        args.insert(args.end(), {"-enable_drefs", "0", "-use_absolute_path", "0"});
    args.insert(args.end(), {"-i", "/proc/self/fd/3", "-map", "0:" + std::to_string(v.video.stream_index), "-map_metadata", "0",
        "-map_chapters", "-1", "-filter_threads", std::to_string(threads.filter), "-filter_script:v", std::move(filter),
        "-pix_fmt", "+", "-fps_mode", "passthrough",
        "-enc_time_base", "1/" + std::to_string(e.clock), "-threads:v", std::to_string(slices ? slices : threads.encoder),
        "-disposition:v:0", std::to_string(v.disposition), "-avoid_negative_ts", "disabled"});
    for (size_t i = 0; i < v.audio.size(); ++i) {
        args.insert(args.end(), {"-map", "0:" + std::to_string(v.audio[i].index),
                    "-disposition:a:" + std::to_string(i), std::to_string(v.audio[i].disposition)});
    }
    if (!v.audio.empty())
        args.insert(args.end(), {"-c:a", "copy"});
    for (const auto& [key, value] : {std::pair{"-color_range", &v.color_range}, {"-colorspace", &v.color_space},
                                    {"-color_primaries", &v.primaries}, {"-color_trc", &v.transfer},
                                    {"-chroma_sample_location", &v.chroma_location}}) {
        if (*value != "unknown" && *value != "unspecified")
            args.insert(args.end(), {key, *value});
    }
    if (r.encoder == Encoder::ffv1) {
        args.insert(args.end(), {"-c:v", "ffv1", "-level", "3", "-f", "matroska"});
        if (slices)
            args.insert(args.end(), {"-slices", std::to_string(slices)});
    } else {
        args.insert(args.end(), {"-c:v", "libx264", "-preset", "medium", "-crf", std::to_string(r.quality),
            "-x264-params", "lookahead-threads=1",
            "-video_track_timescale", std::to_string(e.clock), "-movie_timescale", std::to_string(e.clock),
            "-use_editlist", "1", "-movflags", "+use_metadata_tags", "-f", "mp4"});
    }
    args.push_back(std::move(destination));
    return args;
}

void encode(std::vector<std::string> arguments, SourceFile& source, Phase* progress)
{
    const Descriptor fd{fcntl(source.descriptor(), F_DUPFD_CLOEXEC, 10)};
    require(fd.value >= 0, "Cannot pin the source descriptor for FFmpeg.");
    Descriptor writer{-1};
    const auto close_file = [](FILE* file) { fclose(file); };
    std::unique_ptr<FILE, decltype(close_file)> reader;
    if (progress) {
        int fds[2];
        require(pipe2(fds, O_CLOEXEC) == 0, "Cannot create the FFmpeg progress pipe.");
        Descriptor read_fd{fds[0]};
        const Descriptor write_fd{fds[1]};
        writer.value = fcntl(write_fd.value, F_DUPFD_CLOEXEC, 10);
        require(writer.value >= 0, "Cannot pin the FFmpeg progress descriptor.");
        reader.reset(fdopen(read_fd.value, "r"));
        require(bool(reader), "Cannot read the FFmpeg progress pipe.");
        read_fd.value = -1;
        arguments.insert(arguments.begin() + 1, {"-nostats", "-stats_period", "0.5", "-progress", "pipe:4"});
    }

    std::vector<char*> argv;
    for (auto& arg : arguments)
        argv.push_back(arg.data());
    argv.push_back(nullptr);
    char path[] = "PATH=/usr/bin:/bin";
    char locale[] = "LC_ALL=C";
    char* environment[] = {path, locale, nullptr};
    posix_spawn_file_actions_t actions;
    require(posix_spawn_file_actions_init(&actions) == 0, "Cannot prepare FFmpeg process.");
    int dup = posix_spawn_file_actions_adddup2(&actions, fd.value, 3);
    if (dup == 0 && reader)
        dup = posix_spawn_file_actions_adddup2(&actions, writer.value, 4);
    pid_t pid{};
    const int status = dup == 0 ? posix_spawn(&pid, argv.front(), &actions, nullptr, argv.data(), environment) : dup;
    posix_spawn_file_actions_destroy(&actions);
    require(status == 0, "Cannot start the trusted FFmpeg executable.");
    std::exception_ptr progress_error;
    if (reader) {
        close(writer.value);
        writer.value = -1;
        try {
            std::array<char, 256> line{};
            while (fgets(line.data(), int(line.size()), reader.get())) {
                std::string_view entry(line.data());
                if (!entry.starts_with("frame="))
                    continue;
                entry.remove_prefix(6);
                const auto first = entry.find_first_not_of(' ');
                if (first == entry.npos)
                    continue;
                entry.remove_prefix(first);
                std::uint64_t frames = 0;
                const auto [end, error] = std::from_chars(entry.data(), entry.data() + entry.size(), frames);
                if (error == std::errc{} && end != entry.data())
                    progress->update(frames);
            }
        } catch (...) {
            progress_error = std::current_exception();
        }
        reader.reset();
    }
    int result = 0;
    pid_t waited;
    do { waited = waitpid(pid, &result, 0); } while (waited < 0 && errno == EINTR);
    if (progress_error)
        std::rethrow_exception(progress_error);
    require(waited == pid && WIFEXITED(result) && WEXITSTATUS(result) == 0,
            "FFmpeg failed. No repaired output was published.");
}

RepairAudit check_output(Prepared& p, const RepairRequest& r, SourceFile& output, std::string_view approval,
                         const ProcessingProgress& phases)
{
    require(!same_inode(p.target_file.descriptor(), output.descriptor()), "Output must be distinct from the source.");
    Phase decode(phases, "Validation / output decode and evidence", p.execution.keep.size());
    const auto media = scan(output, {.perceptual = r.quality > 0, .residual = true, .all_hashes = true,
                                    .thread_budget = p.budget, .progress = phases ? &decode : nullptr});
    decode.finish();
    Phase hash(phases, "Validation / output SHA-256");
    const auto output_sha = output.digest();
    hash.finish();
    Phase checks(phases, "Validation / frame, audio and timing checks");
    const auto result = audit(p.target, media, p.execution, r, p.analysis.evidence.sha256, p.target_sha,
                              approval, output_sha, p.analysis.resolved_conflicts());
    p.stable();
    checks.finish();
    return result;
}

RepairAudit run(const RepairRequest& r, const fs::path& binding_path, std::string_view approval, bool validate_only,
                const ProcessingProgress& phases)
{
    require(is_digest(approval), "An explicit binding SHA-256 approval is required.");
    SourceFile binding(binding_path);
    const auto approved = read_bound_file(binding, 32 * 1024 * 1024);
    require(sha256(approved) == approval, "Binding approval SHA-256 mismatch.");
    if (!validate_only)
        require_new(destination_path(r));
    Prepared p(r, true, phases);
    require(approved == p.json, "Source, analysis, destination, verification policy, or encoding changed after approval.");
    p.require_ready();
    if (validate_only) {
        SourceFile output(p.destination);
        const auto result = check_output(p, r, output, approval, phases);
        output.verify_stable();
        binding.verify_stable();
        p.stable();
        return result;
    }

    const Descriptor directory{open(p.destination.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)};
    require(directory.value >= 0, "Cannot pin the output directory.");
    Scratch temporary(p.destination.parent_path());
    const auto filter = temporary.root / "selection.filter";
    const auto candidate = temporary.root / ("candidate" + suffix(r.encoder));
    Phase selection(phases, "Preparation / selection filter");
    selection.finish(write_filter(p, filter));
    p.stable();
    binding.verify_stable();
    Phase encoding(phases, "Encoding", p.execution.keep.size());
    encode(arguments(p, r, filter.string(), candidate.string()), p.target_file, phases ? &encoding : nullptr);
    encoding.finish();
    SourceFile output(candidate);
    const auto result = check_output(p, r, output, approval, phases);
    Phase hash(phases, "Validation / final source SHA-256");
    require(p.target_file.digest() == p.target_sha, "Source contents changed during execution.");
    hash.finish();
    const Descriptor named{open(p.destination.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)};
    require(named.value >= 0 && same_inode(named.value, directory.value), "The destination directory changed during repair.");
    output.verify_stable();
    binding.verify_stable();
    p.stable();
    require(linkat(AT_FDCWD, candidate.c_str(), directory.value, p.destination.filename().c_str(), 0) == 0,
            "Cannot publish the audited output without overwriting.");
    return result;
}

RepairPreparation describe_preparation(const Prepared& p, const RepairRequest& r)
{
    RepairPreparation result;
    result.binding_json = p.json;
    result.approval_sha256 = sha256(p.json);
    result.summary = summary(p.analysis, p.target, p.execution, r, p.match, p.target_sha);
    result.command_preview = arguments(p, r, "<selection.filter>", "<private-candidate>" + suffix(r.encoder));
    return result;
}

}

void check_repair_analysis(const std::filesystem::path& analysis)
{
    SourceFile file(analysis);
    const auto saved = repair_detail::read_analysis(file);
    if (const auto blocker = repair_detail::selection_blocker(saved.selection()); !blocker.empty())
        throw std::runtime_error(blocker);
    file.verify_stable();
}

RepairPreparation prepare_repair(const RepairRequest& r, const ProcessingProgress& phases)
{
    require_new(destination_path(r));
    return describe_preparation(Prepared(r, false, phases), r);
}

RepairReview prepare_repair_review(const RepairRequest& r, const ProcessingProgress& phases)
{
    require_new(destination_path(r));
    const Prepared p(r, false, phases);
    RepairReview result;
    result.preparation = describe_preparation(p, r);
    const double video_start = double(p.execution.start) / p.execution.clock;
    for (const auto& audio : p.target.audio) {
        const double audio_start = double(audio.packets.front().pts) * audio.time_base.numerator / audio.time_base.denominator;
        result.audio_offsets.push_back({audio.index, audio_start - video_start});
    }
    result.target_pts.reserve(p.target.frames.size());
    for (const auto& frame : p.target.frames)
        result.target_pts.push_back(frame.pts);
    return result;
}

RepairAudit execute_repair(const RepairRequest& r, const fs::path& path, std::string_view approved,
                           const ProcessingProgress& phases)
{
    return run(r, path, approved, false, phases);
}

RepairAudit validate_repair(const RepairRequest& r, const fs::path& path, std::string_view approved,
                            const ProcessingProgress& phases)
{
    return run(r, path, approved, true, phases);
}

}
