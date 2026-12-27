#include "gpu/recipes.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/log.h"
#include "gpu/compiler.h"

namespace gpu {
namespace {

// raise when a record's layout changes
constexpr uint32_t kRecipeHeader[4] = {0x34525058, sizeof(RecipeState), sizeof(ShaderOptions), sizeof(FetchLayout)};
constexpr uint32_t kMicrocodeHeader[1] = {0x31434D58};
constexpr uint32_t kMaxDwords = 1 << 18;
constexpr uint32_t kMaxLayouts = 256;

struct MicrocodeRecord {
    uint64_t hash = 0;
    uint32_t stage = 0;
    uint32_t dwords = 0;
};

// what a recipe's record holds before its layouts
struct RecipeRecord {
    uint64_t vs = 0;
    uint64_t ps = 0;
    ShaderOptions vs_opt;
    ShaderOptions ps_opt;
    RecipeState state;
    uint32_t layouts = 0;
    uint32_t unused = 0;
};

std::filesystem::path MicrocodePath() { return ShareDir() / "microcode_all.bin"; }
std::filesystem::path RecipesPath() { return ShareDir() / "recipes_all.bin"; }

std::vector<char> ReadWhole(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return {};
    std::vector<char> bytes(size_t(f.tellg()));
    f.seekg(0);
    f.read(bytes.data(), std::streamsize(bytes.size()));
    return bytes;
}

template <size_t N>
bool HasHeader(const std::vector<char>& file, const uint32_t (&header)[N]) {
    return file.size() >= sizeof(header) && std::memcmp(file.data(), header, sizeof(header)) == 0;
}

// cuts off what follows the good records; good is 0 when the file starts over
template <size_t N>
void Repair(const std::filesystem::path& path, size_t size, size_t good, const uint32_t (&header)[N]) {
    if (good && good == size) return;
    std::error_code ec;
    if (good) {
        std::filesystem::resize_file(path, good, ec);
        return;
    }
    std::ofstream(path, std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(header), sizeof(header));
}

// one write, so a crash or another instance never splits a record
void Append(const std::filesystem::path& path, const void* head, size_t head_size, const void* body, size_t body_size) {
    std::vector<char> bytes(head_size + body_size);
    std::memcpy(bytes.data(), head, head_size);
    if (body_size) std::memcpy(bytes.data() + head_size, body, body_size);
    std::ofstream(path, std::ios::binary | std::ios::app).write(bytes.data(), std::streamsize(bytes.size()));
}

uint64_t KeyOf(const Recipe& r) {
    uint64_t k = Hash64(&r.vs_opt, sizeof(r.vs_opt), r.vs);
    k = Hash64(&r.ps_opt, sizeof(r.ps_opt), k ^ r.ps);
    k = Hash64(&r.state, sizeof(r.state), k);
    return Hash64(r.layouts.data(), r.layouts.size() * sizeof(FetchLayout), k);
}

ShaderOptions OptionsFor(ShaderOptions o, ShaderStage stage, ShaderTarget target, bool barycentrics) {
    o.sampler_heap = target == ShaderTarget::Dxil;
    o.barycentrics = barycentrics && stage == ShaderStage::Pixel;
    return o;
}

const wchar_t* ProfileOf(ShaderStage stage, ShaderTarget target, bool barycentrics) {
    if (target == ShaderTarget::Dxbc) return stage == ShaderStage::Vertex ? L"vs_5_0" : L"ps_5_0";
    if (stage == ShaderStage::Vertex) return L"vs_6_0";
    return barycentrics ? L"ps_6_1" : L"ps_6_0";
}

std::string Translate(const Recipe& r, ShaderStage stage, const std::vector<uint32_t>& code, ShaderTarget target,
                      bool barycentrics) {
    bool vertex = stage == ShaderStage::Vertex;
    ShaderOptions opt = OptionsFor(vertex ? r.vs_opt : r.ps_opt, stage, target, barycentrics);
    ShaderInfo info;
    return TranslateShader(stage, code.data(), code.size(), opt, info, target, vertex ? r.layouts : FetchLayouts{});
}

// false when the compiler was needed
bool BuildShader(const Recipe& r, ShaderStage stage, const std::vector<uint32_t>& code, ShaderTarget target,
                 bool barycentrics, std::vector<uint8_t>& out) {
    std::string hlsl = Translate(r, stage, code, target, barycentrics);
    const wchar_t* profile = ProfileOf(stage, target, barycentrics);
    if (FindHlsl(hlsl, profile, out, target)) return true;
    if (!CompileHlsl(hlsl, profile, out, target)) out.clear();
    return false;
}

// a shader's place among the variants the recipes use
uint64_t VariantOf(const Recipe& r, ShaderStage stage) {
    if (stage == ShaderStage::Pixel) return Hash64(&r.ps_opt, sizeof(r.ps_opt), r.ps);
    return Hash64(r.layouts.data(), r.layouts.size() * sizeof(FetchLayout),
                  Hash64(&r.vs_opt, sizeof(r.vs_opt), r.vs));
}

}  // namespace

Recipes& Recipes::Shared() {
    static Recipes* r = new Recipes;  // never freed: build threads may still run at exit
    return *r;
}

void Recipes::ReadMicrocode() {
    std::vector<char> file = ReadWhole(MicrocodePath());
    size_t good = HasHeader(file, kMicrocodeHeader) ? sizeof(kMicrocodeHeader) : 0;
    while (good && file.size() - good >= sizeof(MicrocodeRecord)) {
        MicrocodeRecord r;
        std::memcpy(&r, &file[good], sizeof(r));
        size_t bytes = size_t(r.dwords) * 4;
        if (r.stage > 1 || r.dwords > kMaxDwords || file.size() - good - sizeof(r) < bytes) break;
        Microcode m{ShaderStage(r.stage), std::vector<uint32_t>(r.dwords)};
        std::memcpy(m.code.data(), file.data() + good + sizeof(r), bytes);
        if (Hash64(m.code.data(), bytes) != r.hash) break;
        microcode_[r.hash] = std::move(m);
        good += sizeof(r) + bytes;
    }
    Repair(MicrocodePath(), file.size(), good, kMicrocodeHeader);
}

void Recipes::ReadRecipes() {
    std::vector<char> file = ReadWhole(RecipesPath());
    size_t good = HasHeader(file, kRecipeHeader) ? sizeof(kRecipeHeader) : 0;
    while (good && file.size() - good >= sizeof(RecipeRecord)) {
        RecipeRecord h;
        std::memcpy(&h, &file[good], sizeof(h));
        size_t bytes = size_t(h.layouts) * sizeof(FetchLayout);
        if (h.layouts > kMaxLayouts || file.size() - good - sizeof(h) < bytes) break;
        Recipe r{h.vs, h.ps, h.vs_opt, h.ps_opt, h.state, FetchLayouts(h.layouts)};
        if (bytes) std::memcpy(r.layouts.data(), &file[good + sizeof(h)], bytes);
        good += sizeof(h) + bytes;
        if (!microcode_.contains(r.vs) || (r.ps && !microcode_.contains(r.ps))) continue;
        if (known_.insert(KeyOf(r)).second) recipes_.push_back(std::move(r));
    }
    Repair(RecipesPath(), file.size(), good, kRecipeHeader);
}

// under lock_
void Recipes::Read() {
    if (read_) return;
    read_ = true;
    ReadMicrocode();
    ReadRecipes();
    LOGR("share: %zu title shaders, %zu recipes", microcode_.size(), recipes_.size());
}

// under lock_
void Recipes::Keep(const Shader& s) {
    if (!microcode_.try_emplace(s.hash, Microcode{s.stage, s.code}).second) return;
    MicrocodeRecord r{s.hash, uint32_t(s.stage), uint32_t(s.code.size())};
    Append(MicrocodePath(), &r, sizeof(r), s.code.data(), s.code.size() * 4);
}

void Recipes::Record(Recipe r, const Shader& vs, const Shader* ps) {
    r.vs = vs.hash;
    r.ps = ps ? ps->hash : 0;
    if (!ps) r.ps_opt = {};
    for (ShaderOptions* o : {&r.vs_opt, &r.ps_opt}) o->sampler_heap = o->barycentrics = false;
    std::lock_guard lock(lock_);
    Read();
    if (r.layouts.size() > kMaxLayouts || !known_.insert(KeyOf(r)).second) return;
    Keep(vs);
    if (ps) Keep(*ps);
    RecipeRecord h{r.vs, r.ps, r.vs_opt, r.ps_opt, r.state, uint32_t(r.layouts.size())};
    Append(RecipesPath(), &h, sizeof(h), r.layouts.data(), r.layouts.size() * sizeof(FetchLayout));
    recipes_.push_back(std::move(r));
}

Recipes::Set Recipes::Build(ShaderTarget target, bool barycentrics, const Runner& run) {
    Set set;
    std::vector<const std::vector<uint32_t>*> code;
    {
        std::lock_guard lock(lock_);
        Read();
        set.recipes = recipes_;
        std::unordered_map<uint64_t, size_t> at;
        auto place = [&](const Recipe& r, ShaderStage stage) {
            auto [it, added] = at.emplace(VariantOf(r, stage), set.built.size());
            if (added) {
                set.built.push_back({&r, stage, {}});
                // a map's values stay put as others are added
                code.push_back(&microcode_.at(stage == ShaderStage::Vertex ? r.vs : r.ps).code);
            }
            return it->second;
        };
        for (const Recipe& r : set.recipes) {
            Use u{place(r, ShaderStage::Vertex)};
            if (r.ps) u.ps = place(r, ShaderStage::Pixel);
            set.uses.push_back(u);
        }
    }
    std::atomic<size_t> compiled = 0;
    run(set.built.size(), [&](size_t i) {
        Built& b = set.built[i];
        if (!BuildShader(*b.recipe, b.stage, *code[i], target, barycentrics, b.code)) compiled++;
    });
    set.compiled = compiled;
    return set;
}

bool ShaderBuild::Run() const {
    std::vector<uint8_t> code;
    return CompileHlsl(hlsl, profile, code, target);
}

std::vector<ShaderBuild> Recipes::Missing(ShaderTarget first) {
    std::lock_guard lock(lock_);
    Read();
    std::vector<ShaderBuild> builds;
    std::unordered_set<uint64_t> seen;
    std::vector<uint8_t> found;
    auto look = [&](const Recipe& r, ShaderStage stage) {
        if (!seen.insert(VariantOf(r, stage)).second) return;
        const std::vector<uint32_t>& code = microcode_.at(stage == ShaderStage::Vertex ? r.vs : r.ps).code;
        for (ShaderTarget target : {ShaderTarget::Dxil, ShaderTarget::Dxbc, ShaderTarget::Spirv}) {
            bool both = stage == ShaderStage::Pixel && target != ShaderTarget::Dxbc;
            for (int barycentrics = 0; barycentrics <= int(both); barycentrics++) {
                ShaderBuild b{target, ProfileOf(stage, target, barycentrics),
                              Translate(r, stage, code, target, barycentrics)};
                if (!FindHlsl(b.hlsl, b.profile, found, target)) builds.push_back(std::move(b));
            }
        }
    };
    for (const Recipe& r : recipes_) {
        look(r, ShaderStage::Vertex);
        if (r.ps) look(r, ShaderStage::Pixel);
    }
    std::stable_partition(builds.begin(), builds.end(), [&](const ShaderBuild& b) { return b.target == first; });
    return builds;
}

}  // namespace gpu
