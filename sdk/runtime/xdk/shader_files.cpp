#include "xdk/shader_files.h"

#include <algorithm>
#include <utility>

#include "core/gzip.h"
#include "gpu/recipes.h"
#include "xdk/layout.h"

namespace d3d {
namespace {

void AddContainers(const std::vector<uint8_t>& bytes) {
    constexpr uint32_t kMaxBytes = 0x100000;
    auto be = [&](uint64_t at) -> uint32_t {
        if (at + 4 > bytes.size()) return 0;
        const uint8_t* p = &bytes[at];
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    };
    const uint32_t magic = XDK_Shader_Magic << 8;  // the low byte is 0 for a pixel shader
    for (uint64_t c = 0; c + 4 <= bytes.size(); c++) {
        if (bytes[c] != uint8_t(magic >> 24) || be(c) != magic) continue;
        uint32_t virtual_size = be(c + 4);
        uint32_t info_at = be(c + XDK_Shader_Info);
        if (virtual_size > kMaxBytes || info_at >= virtual_size) continue;
        // as ReadContainer reads one in memory (d3d9.cpp)
        uint64_t info = c + info_at;
        uint64_t code_at = c + virtual_size;
        uint32_t code_bytes = 0;
        if (XDK_ShaderInfo_Code != xdk::kUnknown) {
            code_at += be(info + XDK_ShaderInfo_Code);
            code_bytes = be(info + XDK_ShaderInfo_CodeSize);
        } else {
            code_bytes = be(c + XDK_Shader_CodeSize);
        }
        if (!code_bytes || code_bytes % 4 || code_bytes > kMaxBytes || code_at + code_bytes > bytes.size()) continue;
        std::vector<uint32_t> code(code_bytes / 4);
        for (size_t i = 0; i < code.size(); i++) code[i] = be(code_at + i * 4);
        std::vector<uint32_t> inputs(std::min<uint32_t>(be(info + XDK_ShaderInfo_Interpolators) >> 5 & 31, 16));
        for (size_t i = 0; i < inputs.size(); i++) inputs[i] = be(info + XDK_PixelInfo_Inputs + i * 4);
        int8_t vpos = -1;
        if (be(info + XDK_ShaderInfo_ProgramControl) >> 18 & 1) {
            vpos = int8_t(be(info + XDK_ShaderInfo_ContextMisc) >> 8 & 0xFF);
        }
        gpu::Recipes::Shared().AddSource(std::move(code), std::move(inputs), vpos);
    }
}

}  // namespace

void AddPixelShaders(const std::vector<uint8_t>& bytes) {
    constexpr size_t kMaxUnpacked = 64 << 20;
    if (XDK_Shader_Magic == xdk::kUnknown || XDK_Shader_Info == xdk::kUnknown) return;
    AddContainers(bytes);
    // archives gzip each file on its own (.farc)
    std::vector<uint8_t> member;
    for (size_t at = 0; at + 3 <= bytes.size(); at++) {
        if (bytes[at] != 0x1F || bytes[at + 1] != 0x8B || bytes[at + 2] != 8) continue;
        if (Gunzip(&bytes[at], bytes.size() - at, member, kMaxUnpacked)) AddContainers(member);
    }
}

}  // namespace d3d
