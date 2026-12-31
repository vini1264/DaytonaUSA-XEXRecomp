// The game rewrites the scene's vertex buffer each frame without waiting for the GPU, which on a PC may be behind

#include "xdk/hle.h"

PPC_EXTERN_FUNC(__imp__sub_82221780);  // D3DVertexBuffer_Lock (buffer, offset, size, flags)
PPC_EXTERN_FUNC(__imp__sub_822217D0);  // D3DIndexBuffer_Lock, the same

namespace {

constexpr uint64_t kNoOverwrite = 0x1000;  // D3DLOCK_NOOVERWRITE

}  // namespace

PPC_FUNC(sub_82221780) {
    ctx.r[6] &= ~kNoOverwrite;
    __imp__sub_82221780(ctx, base);
}

PPC_FUNC(sub_822217D0) {
    ctx.r[6] &= ~kNoOverwrite;
    __imp__sub_822217D0(ctx, base);
}
