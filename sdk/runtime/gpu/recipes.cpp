#include "gpu/recipes.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/log.h"
#include "gpu/compiler.h"
#include "gpu/embedded.h"
#include "gpu/recipe_text.h"

namespace gpu {
namespace {

// raise when a record's layout changes
constexpr uint32_t kRecipeHeader[4] = {0x34525058, sizeof(RecipeState), sizeof(ShaderOptions), sizeof(FetchLayout)};
constexpr uint32_t kMicrocodeHeader[1] = {0x31434D58};
constexpr uint32_t kMaxDwords = 1 << 18;
constexpr uint32_t kMaxLayouts = 256;
constexpr size_t kGuessedStates = 16;  // a shader's most, the states most shaders share first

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

std::filesystem::path MicrocodePath() { return CacheDir() / "microcode_all.bin"; }
std::filesystem::path RecipesPath() { return CacheDir() / "recipes_all.bin"; }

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

uint64_t KeyOf(const Recipe& r) {
    uint64_t k = Hash64(&r.vs_opt, sizeof(r.vs_opt), r.vs);
    k = Hash64(&r.ps_opt, sizeof(r.ps_opt), k ^ r.ps);
    k = Hash64(&r.state, sizeof(r.state), k);
    return Hash64(r.layouts.data(), r.layouts.size() * sizeof(FetchLayout), k);
}

Recipes& Recipes::Shared() {
    static Recipes* r = new Recipes;  // never freed: build threads may still run at exit
    return *r;
}

size_t Recipes::AddMicrocode(const uint8_t* bytes, size_t size) {
    if (size < sizeof(kMicrocodeHeader) || std::memcmp(bytes, kMicrocodeHeader, sizeof(kMicrocodeHeader))) return 0;
    size_t good = sizeof(kMicrocodeHeader);
    while (size - good >= sizeof(MicrocodeRecord)) {
        MicrocodeRecord r;
        std::memcpy(&r, bytes + good, sizeof(r));
        size_t length = size_t(r.dwords) * 4;
        if (r.stage > 1 || r.dwords > kMaxDwords || size - good - sizeof(r) < length) break;
        Microcode m{ShaderStage(r.stage), std::vector<uint32_t>(r.dwords)};
        std::memcpy(m.code.data(), bytes + good + sizeof(r), length);
        if (Hash64(m.code.data(), length) != r.hash) break;
        microcode_.try_emplace(r.hash, std::move(m));
        good += sizeof(r) + length;
    }
    return good;
}

void Recipes::ReadMicrocode() {
    std::vector<uint8_t> own;
    if (Unpack(EmbeddedCache().microcode, own)) AddMicrocode(own.data(), own.size());
    std::vector<char> file = ReadWhole(MicrocodePath());
    size_t good = AddMicrocode(reinterpret_cast<const uint8_t*>(file.data()), file.size());
    Repair(MicrocodePath(), file.size(), good, kMicrocodeHeader);
}

bool Recipes::FilesKnown() {
    const Embedded& e = EmbeddedCache();
    // hooks write into the translations, which the build does not see
    return e.variants.size && !g_shader_hooks && e.half_pixel_offset == g_half_pixel_offset;
}

void Recipes::ReadTables() {
    if (!FilesKnown()) return;
    std::vector<uint8_t> bytes;
    Unpack(EmbeddedCache().variants, bytes);
    for (size_t at = 0; bytes.size() - at >= sizeof(VariantRecord); at += sizeof(VariantRecord)) {
        VariantRecord v;
        std::memcpy(&v, &bytes[at], sizeof(v));
        variants_.emplace(v.variant, v);
    }
    Unpack(EmbeddedCache().in_files, bytes);
    for (size_t at = 0; bytes.size() - at >= sizeof(uint64_t); at += sizeof(uint64_t)) {
        uint64_t hash;
        std::memcpy(&hash, &bytes[at], sizeof(hash));
        in_files_.insert(hash);
    }
    Unpack(EmbeddedCache().guesses, bytes);
    guesses_ = ReadRecipeText(std::string(bytes.begin(), bytes.end())).recipes;
}

bool Recipes::Knows(const Recipe& r) const {
    auto known = [&](uint64_t hash, ShaderStage stage) {
        return variants_.contains(VariantOf(r, stage)) || CodeOf(hash);
    };
    return known(r.vs, ShaderStage::Vertex) && (!r.ps || known(r.ps, ShaderStage::Pixel));
}

void Recipes::ReadEmbeddedRecipes() {
    std::vector<uint8_t> text;
    if (!Unpack(EmbeddedCache().recipes, text)) return;
    for (Recipe& r : ReadRecipeText(std::string(text.begin(), text.end())).recipes) {
        if (Knows(r) && known_.insert(KeyOf(r)).second) recipes_.push_back(std::move(r));
    }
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
        if (Knows(r) && known_.insert(KeyOf(r)).second) recipes_.push_back(std::move(r));
    }
    Repair(RecipesPath(), file.size(), good, kRecipeHeader);
}

// under lock_
void Recipes::Read() {
    if (read_) return;
    read_ = true;
    ReadTables();
    ReadMicrocode();
    ReadEmbeddedRecipes();
    size_t embedded = recipes_.size();
    ReadRecipes();
    LOGR("recipes: %zu in the executable, %zu more in cache", embedded, recipes_.size() - embedded);
}

// under lock_
void Recipes::KeepLocked(uint64_t hash, ShaderStage stage, const std::vector<uint32_t>& code) {
    if (sources_.contains(hash) || !microcode_.try_emplace(hash, Microcode{stage, code}).second) return;
    MicrocodeRecord r{hash, uint32_t(stage), uint32_t(code.size())};
    Append(MicrocodePath(), &r, sizeof(r), code.data(), code.size() * 4);
}

void Recipes::Keep(ShaderStage stage, const std::vector<uint32_t>& code) {
    if (code.empty() || code.size() > kMaxDwords) return;
    std::lock_guard lock(lock_);
    Read();
    uint64_t hash = Hash64(code.data(), code.size() * 4);
    if (!in_files_.contains(hash)) KeepLocked(hash, stage, code);
}

std::vector<Recipe> Recipes::All() {
    std::lock_guard lock(lock_);
    Read();
    return recipes_;
}

std::vector<uint8_t> Recipes::OwnMicrocode(bool all) {
    std::lock_guard lock(lock_);
    Read();
    std::vector<uint8_t> out;
    auto add = [&](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    std::vector<uint64_t> wanted;
    if (all) {
        for (const auto& [hash, m] : microcode_) wanted.push_back(hash);
        std::sort(wanted.begin(), wanted.end());
    } else {
        for (const Recipe& r : recipes_) wanted.insert(wanted.end(), {r.vs, r.ps});
    }
    std::unordered_set<uint64_t> done;
    for (uint64_t hash : wanted) {
        auto it = microcode_.find(hash);
        if (it == microcode_.end() || it->second.in_files || sources_.contains(hash)) continue;
        if (!done.insert(hash).second) continue;
        if (out.empty()) add(kMicrocodeHeader, sizeof(kMicrocodeHeader));
        const std::vector<uint32_t>& code = it->second.code;
        MicrocodeRecord m{hash, uint32_t(it->second.stage), uint32_t(code.size())};
        add(&m, sizeof(m));
        add(code.data(), code.size() * 4);
    }
    return out;
}

void Recipes::Record(Recipe r, const Shader& vs, const Shader* ps) {
    r.vs = vs.hash;
    r.ps = ps ? ps->hash : 0;
    if (!ps) r.ps_opt = {};
    for (ShaderOptions* o : {&r.vs_opt, &r.ps_opt}) o->sampler_heap = o->barycentrics = false;
    std::lock_guard lock(lock_);
    Read();
    if (r.layouts.size() > kMaxLayouts || !known_.insert(KeyOf(r)).second) return;
    if (!variants_.contains(VariantOf(r, ShaderStage::Vertex))) KeepLocked(vs.hash, vs.stage, vs.code);
    if (ps && !variants_.contains(VariantOf(r, ShaderStage::Pixel))) KeepLocked(ps->hash, ps->stage, ps->code);
    RecipeRecord h{r.vs, r.ps, r.vs_opt, r.ps_opt, r.state, uint32_t(r.layouts.size())};
    Append(RecipesPath(), &h, sizeof(h), r.layouts.data(), r.layouts.size() * sizeof(FetchLayout));
    recipes_.push_back(std::move(r));
}

// under lock_
const std::vector<uint32_t>* Recipes::CodeOf(uint64_t hash) const {
    if (auto it = microcode_.find(hash); it != microcode_.end()) return &it->second.code;
    auto it = sources_.find(hash);
    return it != sources_.end() ? &it->second.code : nullptr;
}

void Recipes::AddVertexSource(std::vector<uint32_t> code) {
    uint64_t hash = Hash64(code.data(), code.size() * 4);
    std::lock_guard lock(lock_);
    microcode_.try_emplace(hash, Microcode{ShaderStage::Vertex, std::move(code)}).first->second.in_files = true;
}

void Recipes::AddPixelSource(std::vector<uint32_t> code, std::vector<uint32_t> inputs, int8_t vpos) {
    ShaderInfo info;
    TranslateShader(ShaderStage::Pixel, code.data(), code.size(), ShaderOptions{}, info);
    uint64_t hash = Hash64(code.data(), code.size() * 4);
    std::lock_guard lock(lock_);
    sources_.try_emplace(hash, Source{std::move(code), std::move(inputs), vpos, TrimOf(&info, vpos),
                                      !info.textures.empty()});
}

// under lock_
Recipes::Guesses Recipes::Guess() const {
    if (!guesses_.empty()) {
        Guesses built;
        for (const Recipe& r : guesses_) {
            if (!known_.contains(KeyOf(r)) && Knows(r)) built.recipes.push_back(r);
        }
        return built;
    }
    // how the recipes draw, whatever the pixel shader
    struct Draw {
        Recipe recipe;
        const Source* source;
        size_t uses = 0;
    };
    std::vector<Draw> draws;
    std::unordered_map<uint64_t, size_t> at;
    std::unordered_map<uint64_t, std::vector<ShaderOptions>> forms;  // each drawn source's
    for (const Recipe& r : recipes_) {
        auto s = sources_.find(r.ps);
        if (s == sources_.end() || r.ps_opt.variant) continue;
        Recipe d = r;
        d.ps_opt = {};
        d.ps_opt.alpha_test = r.ps_opt.alpha_test;
        d.ps_opt.motion = r.ps_opt.motion;
        d.ps_opt.title_depth = r.ps_opt.title_depth;
        d.ps_opt.vpos_reg = r.ps_opt.vpos_reg;
        d.ps_opt.trim = r.ps_opt.trim;
        d.ps = 0;
        uint64_t key = Hash64(s->second.inputs.data(), s->second.inputs.size() * 4, KeyOf(d));
        auto [it, added] = at.emplace(key, draws.size());
        if (added) draws.push_back({std::move(d), &s->second});
        draws[it->second].uses++;
        std::vector<ShaderOptions>& known = forms[r.ps];
        auto same = [&](const ShaderOptions& o) { return std::memcmp(&o, &r.ps_opt, sizeof(o)) == 0; };
        if (std::none_of(known.begin(), known.end(), same)) known.push_back(r.ps_opt);
    }
    std::stable_sort(draws.begin(), draws.end(), [](const Draw& a, const Draw& b) { return a.uses > b.uses; });

    Guesses g;
    std::unordered_set<uint64_t> made;
    for (const auto& [hash, s] : sources_) {
        std::vector<ShaderOptions> tries;
        bool drawn = forms.contains(hash);
        if (drawn) {
            tries = forms[hash];
        } else {
            // the title's textures, or resolves
            ShaderOptions o;
            o.vpos_reg = s.vpos;
            o.trim = s.trim;
            if (s.samples) tries.push_back(o);
            std::fill(std::begin(o.plain), std::end(o.plain), s.samples);
            tries.push_back(o);
        }
        size_t states = 0;
        for (const Draw& d : draws) {
            if (states == kGuessedStates) break;
            if (d.source->inputs != s.inputs || d.source->vpos != s.vpos || d.source->trim != s.trim) continue;
            states++;
            for (const ShaderOptions& o : tries) {
                Recipe r = d.recipe;
                r.ps = hash;
                r.ps_opt = o;
                r.ps_opt.alpha_test = d.recipe.ps_opt.alpha_test;
                r.ps_opt.motion = d.recipe.ps_opt.motion;
                r.ps_opt.title_depth = d.recipe.ps_opt.title_depth;
                uint64_t key = KeyOf(r);
                if (!known_.contains(key) && made.insert(key).second) g.recipes.push_back(std::move(r));
            }
        }
        if (states || drawn) continue;
        for (ShaderOptions& o : tries) {
            for (bool test : {false, true}) {
                o.alpha_test = test;
                g.alone.push_back({0, hash, {}, o});
            }
        }
    }
    return g;
}

Recipes::Set Recipes::Build(ShaderTarget target, bool barycentrics, const Runner& run) {
    Set set;
    struct From {
        HlslKey key;  // the executable's, zeros when it has none
        const std::vector<uint32_t>* code;
    };
    std::vector<From> from;
    {
        std::lock_guard lock(lock_);
        Read();
        set.recipes = recipes_;
        Guesses guessed = Guess();
        std::move(guessed.recipes.begin(), guessed.recipes.end(), std::back_inserter(set.recipes));
        std::unordered_map<uint64_t, size_t> at;
        auto place = [&](const Recipe& r, ShaderStage stage) {
            uint64_t variant = VariantOf(r, stage);
            auto [it, added] = at.emplace(variant, set.built.size());
            if (!added) return it->second;
            set.built.push_back({&r, stage, {}});
            // a map's values stay put as others are added
            From f{{}, CodeOf(stage == ShaderStage::Vertex ? r.vs : r.ps)};
            if (auto v = variants_.find(variant); v != variants_.end()) {
                const auto& form = v->second.forms[FormOf(target, barycentrics && stage == ShaderStage::Pixel)];
                f.key = {form.key, form.check};
            }
            from.push_back(f);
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
        const From& f = from[i];
        if (f.key.key && FindDxil(f.key, b.code, target)) return;
        if (f.code && !BuildShader(*b.recipe, b.stage, *f.code, target, barycentrics, b.code)) compiled++;
    });
    set.compiled = compiled;
    return set;
}

bool ShaderBuild::Run() const {
    std::vector<uint8_t> code;
    return CompileHlsl(hlsl, profile, code, target);
}

// under lock_
void Recipes::EachVariant(const Visit& visit) const {
    std::unordered_set<uint64_t> seen;
    auto look = [&](const Recipe& r, ShaderStage stage) {
        uint64_t variant = VariantOf(r, stage);
        if (seen.insert(variant).second) visit(r, stage, variant, CodeOf(stage == ShaderStage::Vertex ? r.vs : r.ps));
    };
    auto both = [&](const Recipe& r) {
        look(r, ShaderStage::Vertex);
        if (r.ps) look(r, ShaderStage::Pixel);
    };
    Guesses guessed = Guess();
    for (const Recipe& r : recipes_) both(r);
    for (const Recipe& r : guessed.recipes) both(r);
    for (const Recipe& r : guessed.alone) look(r, ShaderStage::Pixel);
}

namespace {

ShaderBuild BuildOf(const Recipe& r, ShaderStage stage, const std::vector<uint32_t>& code, ShaderTarget target,
                    bool barycentrics) {
    return {target, ProfileOf(stage, target, barycentrics), Translate(r, stage, code, target, barycentrics)};
}

constexpr ShaderTarget kTargets[] = {ShaderTarget::Dxil, ShaderTarget::Dxbc, ShaderTarget::Spirv};

bool TwoForms(ShaderStage stage, ShaderTarget target) {
    return stage == ShaderStage::Pixel && target != ShaderTarget::Dxbc;
}

}  // namespace

std::vector<ShaderBuild> Recipes::Builds() {
    std::lock_guard lock(lock_);
    Read();
    std::vector<ShaderBuild> builds;
    std::unordered_set<uint64_t> texts;
    std::vector<uint8_t> found;
    EachVariant([&](const Recipe& r, ShaderStage stage, uint64_t, const std::vector<uint32_t>* code) {
        for (ShaderTarget target : kTargets) {
            for (int barycentrics = 0; barycentrics <= int(TwoForms(stage, target)); barycentrics++) {
                ShaderBuild b = BuildOf(r, stage, *code, target, barycentrics);
                // two guesses may translate the same
                uint64_t text = Hash64(b.hlsl.data(), b.hlsl.size(), FormOf(target, barycentrics));
                if (texts.insert(text).second && !FindHlsl(b.hlsl, b.profile, found, target)) {
                    builds.push_back(std::move(b));
                }
            }
        }
    });
    return builds;
}

std::vector<ShaderBuild> Recipes::Missing(ShaderTarget target, const std::function<bool()>& barycentrics) {
    std::lock_guard lock(lock_);
    Read();
    std::vector<ShaderBuild> builds;
    std::unordered_set<uint64_t> texts;
    std::vector<uint8_t> found;
    EachVariant([&](const Recipe& r, ShaderStage stage, uint64_t variant, const std::vector<uint32_t>* code) {
        if (variants_.contains(variant) || !code) return;
        bool two = TwoForms(stage, target);
        // either form was built for this PC's GPU
        for (int form = 0; form <= int(two); form++) {
            ShaderBuild b = BuildOf(r, stage, *code, target, form);
            if (FindHlsl(b.hlsl, b.profile, found, target)) return;
        }
        ShaderBuild b = BuildOf(r, stage, *code, target, two && barycentrics());
        if (texts.insert(Hash64(b.hlsl.data(), b.hlsl.size())).second) builds.push_back(std::move(b));
    });
    return builds;
}

std::vector<VariantRecord> Recipes::Variants() {
    std::lock_guard lock(lock_);
    Read();
    std::vector<VariantRecord> out;
    EachVariant([&](const Recipe& r, ShaderStage stage, uint64_t variant, const std::vector<uint32_t>* code) {
        VariantRecord v{variant, {}};
        for (ShaderTarget target : kTargets) {
            for (int barycentrics = 0; barycentrics <= int(TwoForms(stage, target)); barycentrics++) {
                ShaderBuild b = BuildOf(r, stage, *code, target, barycentrics);
                HlslKey k = KeyHlsl(b.hlsl, b.profile);
                v.forms[FormOf(target, barycentrics)] = {k.key, k.check};
            }
        }
        out.push_back(v);
    });
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.variant < b.variant; });
    return out;
}

std::vector<Recipe> Recipes::Guessed() {
    std::lock_guard lock(lock_);
    Read();
    return Guess().recipes;
}

std::vector<uint64_t> Recipes::InFiles() {
    std::lock_guard lock(lock_);
    std::vector<uint64_t> out;
    for (const auto& [hash, m] : microcode_) {
        if (m.in_files) out.push_back(hash);
    }
    for (const auto& [hash, s] : sources_) out.push_back(hash);
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace gpu
