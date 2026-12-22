// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pipeline.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <set>
#include <stdexcept>
#include <variant>

#include <dlfcn.h>

namespace cliprepair {
namespace {

using Clock = std::chrono::steady_clock;
using Values = std::variant<std::vector<std::uint8_t>, std::vector<std::uint32_t>,
    std::vector<double>, std::vector<cr_pair_v1>, std::vector<cr_cadence_v1>,
    std::vector<cr_window_v1>, std::vector<cr_alternative_v1>>;

Values empty_values(unsigned type)
{
    switch (type) {
    case CR_U8: return std::vector<std::uint8_t>{};
    case CR_U32: return std::vector<std::uint32_t>{};
    case CR_F64: return std::vector<double>{};
    case CR_PAIR: return std::vector<cr_pair_v1>{};
    case CR_CADENCE: return std::vector<cr_cadence_v1>{};
    case CR_WINDOW: return std::vector<cr_window_v1>{};
    case CR_ALTERNATIVE: return std::vector<cr_alternative_v1>{};
    default: throw std::runtime_error("Invalid plugin data type.");
    }
}

struct Key {
    unsigned version, type;
};

constexpr std::pair<std::string_view, Key> known[] = {
    {CR_KEY_SOURCE, {1, CR_SOURCE}}, {CR_KEY_FRAME, {1, CR_FRAME}}, {CR_KEY_RASTER, {1, CR_RASTER}},
    {CR_KEY_PAIR, {1, CR_PAIR}}, {CR_KEY_CADENCE, {1, CR_CADENCE}},
    {CR_KEY_VALIDATION, {1, CR_WINDOW}}, {CR_KEY_DISCOVERY, {1, CR_U32}},
    {CR_KEY_ALTERNATIVE, {1, CR_ALTERNATIVE}}, {CR_KEY_HISTORY, {1, CR_CADENCE}}
};

const Key* key_definition(std::string_view key)
{
    for (const auto& [name, definition] : known)
        if (key == name)
            return &definition;
    return nullptr;
}

bool label(const char* value)
{
    if (!value || strnlen(value, 129) > 128 || !*value)
        return false;
    return std::ranges::all_of(std::string_view(value), [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '_';
    });
}

void validate_descriptor(const cr_plugin_v1& d)
{
    if (d.abi_version != CR_ABI_V1 || d.size < sizeof(cr_plugin_v1))
        throw std::runtime_error("Incompatible algorithm ABI.");
    if (!label(d.id) || !label(d.version) || !d.name || !d.author || !d.description ||
        strnlen(d.name, 129) > 128 || strnlen(d.author, 129) > 128 || strnlen(d.description, 1025) > 1024 ||
        !(d.stage == CR_BATCH || d.stage == CR_STREAM) || !d.create || !d.process || !d.destroy ||
        d.previous_frames > 1 || d.next_frames || !d.internal_threads || d.internal_threads > 64 ||
        !d.groups || !d.group_count || d.group_count > 32 ||
        d.input_count > 32 || (d.input_count && !d.inputs) ||
        !d.output_count || d.output_count > 32 || !d.outputs ||
        d.parameter_count > 32 || (d.parameter_count && !d.parameters))
        throw std::runtime_error("Invalid algorithm descriptor.");
    for (size_t i = 0; i < d.group_count; ++i)
        if (!label(d.groups[i]))
            throw std::runtime_error("Invalid algorithm group.");
    for (const auto specs : {std::span(d.inputs, d.input_count), std::span(d.outputs, d.output_count)}) {
        std::set<std::string_view> unique;
        for (const auto& spec : specs)
            if (!label(spec.key) || !spec.version || spec.optional > 1 || !unique.emplace(spec.key).second)
                throw std::runtime_error("Invalid algorithm data specification.");
    }
    std::set<std::string_view> parameters;
    for (const auto& p : std::span(d.parameters, d.parameter_count)) {
        if (!label(p.key) || !p.description || !parameters.emplace(p.key).second ||
            !std::isfinite(p.minimum) || !std::isfinite(p.maximum) || !std::isfinite(p.default_value) ||
            p.default_value < p.minimum || p.default_value > p.maximum ||
            (p.type != CR_F64 && p.type != CR_U32) ||
            (p.type == CR_U32 && (p.minimum < 0 || p.maximum > UINT32_MAX ||
             p.default_value != std::trunc(p.default_value))))
            throw std::runtime_error("Invalid algorithm parameter.");
    }
}

struct Module {
    void* handle;
    ~Module() { if (handle) dlclose(handle); }
};

struct Task {
    const cr_plugin_v1* descriptor;
    void* instance = nullptr;
    AlgorithmRun provenance;
    std::vector<Task*> dependencies;
    std::string error;
    bool created = false;
    bool finished = false;

    explicit Task(const cr_plugin_v1* d) : descriptor(d) {}
    ~Task() { if (created) descriptor->destroy(instance); }
};

struct Dataset {
    Key key;
    Task* owner;
    Values values;
    bool available = false;
};

template<class T>
cr_status block(std::span<const T> values, std::uint64_t offset, std::uint64_t count, cr_block* output)
{
    if (count != CR_ALL && count > UINT64_MAX - offset)
        return CR_INVALID;
    if (offset > values.size() || (count != CR_ALL && count > values.size() - offset))
        return CR_MISSING;
    count = count == CR_ALL ? values.size() - offset : count;
    *output = {count ? values.data() + offset : nullptr, count};
    return CR_OK;
}

bool group_matches(const cr_plugin_v1& descriptor, std::string_view group)
{
    return std::ranges::any_of(std::span(descriptor.groups, descriptor.group_count),
                               [&](const char* value) { return value == group; });
}

}

struct Pipeline::State {
    DetectionResult& result;
    std::vector<std::unique_ptr<Module>> modules;
    std::vector<std::unique_ptr<Task>> tasks;
    std::vector<Task*> order;
    std::map<std::string, Dataset, std::less<>> data;
    std::span<const cr_raster_v1> raster;
    bool raster_required = false;

    struct Access {
        State& owner;
        Task& task;
        bool processing;
    };

    explicit State(DetectionResult& result) : result(result)
    {
        load();
        construct();
    }

    void load()
    {
        const auto exe = std::filesystem::read_symlink("/proc/self/exe");
        const auto directory = std::filesystem::canonical(result.settings.plugin_directory.empty()
            ? exe.parent_path() / "plugins/algorithms" : result.settings.plugin_directory);
        std::vector<std::filesystem::path> paths;
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            if (entry.path().extension() != ".so")
                continue;
            const auto target = std::filesystem::canonical(entry.path());
            if (target.parent_path() != directory || !std::filesystem::is_regular_file(target))
                throw std::runtime_error("Algorithm module resolves outside its trusted directory.");
            paths.push_back(entry.path());
        }
        std::ranges::sort(paths);
        if (paths.empty() || paths.size() > 32)
            throw std::runtime_error("Expected between one and 32 trusted algorithm modules.");
        std::set<std::string_view> ids;
        for (const auto& path : paths) {
            auto module = std::make_unique<Module>();
            module->handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (!module->handle)
                throw std::runtime_error("Cannot load a trusted algorithm module.");
            auto query = reinterpret_cast<cr_query_fn>(dlsym(module->handle, "cliprepair_algorithm_query"));
            if (!query)
                throw std::runtime_error("Algorithm module is missing cliprepair_algorithm_query.");
            const auto* descriptor = query(CR_ABI_V1, sizeof(cr_provider_v1));
            if (!descriptor)
                throw std::runtime_error("Incompatible algorithm ABI.");
            validate_descriptor(*descriptor);
            if (!ids.emplace(descriptor->id).second)
                throw std::runtime_error("Duplicate algorithm ID: " + std::string(descriptor->id));
            tasks.push_back(std::make_unique<Task>(descriptor));
            modules.push_back(std::move(module));
        }
        std::ranges::stable_sort(tasks, std::greater{}, [](const auto& task) { return task->descriptor->priority; });
    }

    void collect(Task& task, std::set<Task*>& visiting, const std::map<std::string_view, Task*>& producers)
    {
        if (std::ranges::find(order, &task) != order.end())
            return;
        if (!visiting.insert(&task).second)
            throw std::runtime_error("Cyclic algorithm dependencies.");
        const auto& d = *task.descriptor;
        if (d.internal_threads > result.thread_budget ||
            (d.stage == CR_STREAM && d.internal_threads > std::max(1u, result.thread_budget - result.decoder_threads)))
            throw std::runtime_error("Algorithm exceeds the available worker budget.");
        for (const auto& input : std::span(d.inputs, d.input_count)) {
            const std::string_view name = input.key;
            const auto* known = key_definition(name);
            if (known && (known->version != input.version || known->type != input.type))
                throw std::runtime_error("Incompatible host data dependency.");
            if (name == CR_KEY_SOURCE || name == CR_KEY_FRAME)
                continue;
            if (name == CR_KEY_RASTER && d.stage == CR_STREAM) {
                raster_required = true;
                continue;
            }
            const auto it = producers.find(name);
            if (it == producers.end()) {
                if (input.optional)
                    continue;
                throw std::runtime_error("Missing required algorithm data: " + std::string(name));
            }
            auto& producer = *it->second;
            const auto& p = *producer.descriptor;
            const auto outputs = std::span(p.outputs, p.output_count);
            const auto found = std::ranges::find_if(outputs, [&](const auto& output) { return name == output.key; });
            if (found->version != input.version || found->type != input.type ||
                (p.stage == CR_BATCH && d.stage == CR_STREAM))
                throw std::runtime_error("Incompatible algorithm data dependency.");
            collect(producer, visiting, producers);
            task.dependencies.push_back(&producer);
        }
        visiting.erase(&task);
        order.push_back(&task);
    }

    void construct()
    {
        std::map<std::string_view, Task*> producers;
        for (const auto& task : tasks) {
            const auto& d = *task->descriptor;
            if (!group_matches(d, result.settings.group))
                continue;
            for (const auto& output : std::span(d.outputs, d.output_count)) {
                const auto* definition = key_definition(output.key);
                const bool compatible = definition
                    ? output.type == definition->type && output.version == definition->version
                    : output.type == CR_U8 || output.type == CR_U32 || output.type == CR_F64;
                if (!compatible || output.type == CR_SOURCE || output.type == CR_FRAME || output.type == CR_RASTER ||
                    !producers.emplace(output.key, task.get()).second)
                    throw std::runtime_error("Incompatible or duplicate algorithm output.");
            }
        }
        std::set<Task*> visiting;
        for (const auto& task : tasks) {
            const auto& d = *task->descriptor;
            if (group_matches(d, result.settings.group) &&
                (result.settings.algorithm == "auto" || result.settings.algorithm == d.id))
                collect(*task, visiting, producers);
        }
        if (order.empty())
            throw std::runtime_error("No algorithm matches the selected group and algorithm.");
        if (result.settings.algorithm == "auto" && result.settings.group == "duplicate-frames" &&
            (!producers.contains(CR_KEY_PAIR) || !producers.contains(CR_KEY_CADENCE)))
            throw std::runtime_error("Automatic duplicate-frame analysis requires A01 pair and A05 cadence providers.");

        std::set<std::string> used;
        size_t dataset_count = 0;
        for (auto* task : order) {
            const auto& d = *task->descriptor;
            auto& run = task->provenance;
            run = {d.id, d.name, d.version, d.author, d.description, {}, 0};
            for (const auto& p : std::span(d.parameters, d.parameter_count)) {
                const std::string key = run.id + "." + p.key;
                const auto it = result.settings.parameters.find(key);
                const double value = it == result.settings.parameters.end() ? p.default_value : it->second;
                if (!std::isfinite(value) || value < p.minimum || value > p.maximum ||
                    (p.type == CR_U32 && value != std::trunc(value)))
                    throw std::runtime_error("Invalid value for algorithm parameter: " + key);
                used.insert(key);
                run.settings.emplace(p.key, value);
            }
            for (const auto& output : std::span(d.outputs, d.output_count)) {
                if (++dataset_count > 24)
                    throw std::runtime_error("Too many algorithm datasets.");
                data.emplace(output.key, Dataset{{output.version, output.type}, task, empty_values(output.type)});
            }
        }
        for (const auto& [key, value] : result.settings.parameters)
            if (!used.contains(key))
                throw std::runtime_error("Unknown or inactive algorithm parameter: " + key);
    }

    static cr_status get(void* context, const char* name, unsigned version, unsigned type,
                         uint64_t first, uint64_t count, cr_block* output) noexcept try
    {
        if (!name || !output)
            return CR_INVALID;
        auto& [self, task, processing] = *static_cast<Access*>(context);
        const auto& d = *task.descriptor;
        const std::string_view key(name);
        const auto known = key_definition(key);
        const auto field = self.data.find(key);
        if (!known && field == self.data.end())
            return CR_UNKNOWN_KEY;
        const auto definition = known ? *known : field->second.key;
        if (definition.type != type || definition.version != version)
            return CR_INVALID;
        const auto inputs = std::span(d.inputs, d.input_count);
        if (std::ranges::none_of(inputs, [&](const auto& spec) { return key == spec.key; }))
            return CR_INVALID;
        if (key == CR_KEY_SOURCE)
            return block(std::span<const cr_source_v1>(&self.result.source, 1), first, count, output);
        if (key == CR_KEY_FRAME)
            return block(std::span<const cr_frame_v1>(self.result.frames), first, count, output);
        if (key == CR_KEY_RASTER) {
            if (self.raster.empty() || first < self.raster.front().index)
                return CR_MISSING;
            const auto available = self.raster.last(std::min<size_t>(self.raster.size(), d.previous_frames + 1));
            if (first < available.front().index)
                return CR_MISSING;
            return block(available, first - available.front().index, count, output);
        }
        if (field == self.data.end() || !field->second.available)
            return CR_MISSING;
        return std::visit([&](const auto& values) { return block(std::span(values), first, count, output); },
                          field->second.values);
    } catch (...) {
        return CR_FAILED;
    }

    static cr_status publish(void* context, const char* name, unsigned version, unsigned type,
                             const void* input, uint64_t count) noexcept try
    {
        auto& [self, task, processing] = *static_cast<Access*>(context);
        if (!processing || !name || (count && !input))
            return CR_INVALID;
        auto it = self.data.find(name);
        if (it == self.data.end())
            return CR_UNKNOWN_KEY;
        auto& field = it->second;
        if (field.owner != &task || field.key.version != version || field.key.type != type)
            return CR_INVALID;
        const auto status = std::visit([&](auto& values) -> cr_status {
            using T = typename std::decay_t<decltype(values)>::value_type;
            const size_t limit = type == CR_CADENCE && std::string_view(name) == CR_KEY_CADENCE ? 1 :
                maximum_frames;
            if (count > limit - values.size())
                return CR_INVALID;
            if (count) {
                if (reinterpret_cast<std::uintptr_t>(input) % alignof(T))
                    return CR_INVALID;
                const auto* records = static_cast<const T*>(input);
                values.insert(values.end(), records, records + count);
            }
            return CR_OK;
        }, field.values);
        if (status == CR_OK)
            field.available = true;
        return status;
    } catch (...) {
        return CR_FAILED;
    }

    static cr_status parameter(void* context, const char* key, unsigned type, double* output) noexcept
    {
        if (!key || !output)
            return CR_INVALID;
        const auto& task = static_cast<Access*>(context)->task;
        const auto& d = *task.descriptor;
        for (const auto& p : std::span(d.parameters, d.parameter_count)) {
            if (std::string_view(key) == p.key) {
                if (p.type != type)
                    return CR_INVALID;
                *output = task.provenance.settings.find(key)->second;
                return CR_OK;
            }
        }
        return CR_UNKNOWN_KEY;
    }

    static void report_error(void* context, const char* error) noexcept
    {
        if (error) {
            try { static_cast<Access*>(context)->task.error.assign(error, strnlen(error, 1024)); } catch (...) {}
        }
    }

    void run(Task& task, std::uint64_t index)
    {
        Access access{*this, task, false};
        const cr_provider_v1 provider{sizeof(cr_provider_v1), CR_ABI_V1, &access, get, publish, parameter, report_error};
        const auto& d = *task.descriptor;
        const auto started = Clock::now();
        if (!task.created) {
            if (d.stage == CR_BATCH) {
                for (const auto& input : std::span(d.inputs, d.input_count)) {
                    cr_block available{};
                    if (!input.optional && get(&access, input.key, input.version, input.type, 0, CR_ALL, &available) != CR_OK)
                        throw std::runtime_error("Algorithm input is unavailable: " + std::string(input.key));
                }
            }
            if (d.create(&provider, &task.instance) != CR_OK)
                throw std::runtime_error("Cannot initialize algorithm: " + task.provenance.id + " " + task.error);
            task.created = true;
        }
        access.processing = true;
        if (d.process(task.instance, &provider, index) != CR_OK)
            throw std::runtime_error("Algorithm failed: " + task.provenance.id + " " + task.error);
        task.provenance.elapsed_seconds += std::chrono::duration<double>(Clock::now() - started).count();
        if (d.stage == CR_BATCH)
            task.finished = true;
    }

    void finish()
    {
        raster = {};
        for (auto* task : order)
            task->finished = task->descriptor->stage == CR_STREAM;
        while (std::ranges::any_of(order, [](auto task) { return !task->finished; })) {
            std::vector<Task*> ready;
            unsigned threads = 0;
            for (auto* task : order) {
                const auto& d = *task->descriptor;
                if (task->finished || !std::ranges::all_of(task->dependencies, [](auto dep) { return dep->finished; }))
                    continue;
                if (!(d.flags & CR_REENTRANT)) {
                    if (ready.empty())
                        ready.push_back(task);
                    break;
                }
                if (d.internal_threads <= result.thread_budget - threads) {
                    ready.push_back(task);
                    threads += d.internal_threads;
                }
            }
            if (ready.empty())
                throw std::runtime_error("Cannot schedule algorithm dependencies.");
            if (ready.size() == 1) {
                run(*ready.front(), result.frames.size());
            } else {
                std::vector<std::future<void>> workers;
                for (auto* task : ready)
                    workers.push_back(std::async(std::launch::async, [this, task] { run(*task, result.frames.size()); }));
                for (auto& worker : workers)
                    worker.get();
            }
        }
        for (auto* task : order)
            result.algorithms.push_back(std::move(task->provenance));
        const auto copy = [this](const char* key, auto& destination) {
            const auto it = data.find(key);
            if (it != data.end())
                destination = std::move(std::get<std::decay_t<decltype(destination)>>(it->second.values));
        };
        copy(CR_KEY_PAIR, result.pairs);
        copy(CR_KEY_VALIDATION, result.validation);
        copy(CR_KEY_ALTERNATIVE, result.alternatives);
        copy(CR_KEY_DISCOVERY, result.discovery);
        copy(CR_KEY_HISTORY, result.history);
        std::vector<cr_cadence_v1> cadence;
        copy(CR_KEY_CADENCE, cadence);
        if (!cadence.empty())
            result.cadence = cadence.front();
        for (const auto& [key, dataset] : data) {
            if (key_definition(key))
                continue;
            MeasurementSet measurements{key, dataset.key.version, dataset.key.type, {}};
            std::visit([&](const auto& values) {
                using Value = typename std::decay_t<decltype(values)>::value_type;
                if constexpr (std::is_arithmetic_v<Value>)
                    measurements.values.assign(values.begin(), values.end());
            }, dataset.values);
            result.additional_measurements.push_back(std::move(measurements));
        }
    }
};

Pipeline::Pipeline(DetectionResult& result) : state(std::make_unique<State>(result)) {}
Pipeline::~Pipeline() = default;
bool Pipeline::needs_raster() const { return state->raster_required; }

void Pipeline::frame(std::span<const cr_raster_v1> raster)
{
    state->raster = raster;
    for (auto* task : state->order)
        if (task->descriptor->stage == CR_STREAM)
            state->run(*task, state->result.frames.back().index);
    state->raster = {};
}

bool Pipeline::unchanged_raster() const
{
    const auto it = state->data.find(CR_KEY_PAIR);
    if (it == state->data.end())
        return false;
    const auto& pairs = std::get<std::vector<cr_pair_v1>>(it->second.values);
    return !pairs.empty() && pairs.back().index == state->result.frames.back().index &&
        pairs.back().valid && pairs.back().mean == 0;
}

void Pipeline::finish() { state->finish(); }

}
