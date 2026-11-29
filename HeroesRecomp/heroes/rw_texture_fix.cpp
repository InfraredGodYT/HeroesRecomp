// Heroes: RenderWare texture fix, ported from Shadow's patches/misc_patches.cpp (sub_309F90).
//
// After a stage's textures load, the game sets max anisotropy 4 on every mipmapped texture through RenderWare's
// anisotropy plugin. That plugin was never attached in the Xbox build, so the write lands in the wrong place and
// the game ends up binding a null texture on 3D models in this host. ShadowRecomp drops the write and lets the
// host handle filtering. Heroes has the identical function (exact match).
//
// In plain terms: the override returns its first argument (the texture) without doing anything else, which is
// what the function returns normally, and pops the return address like a plain `ret`.

#include <kernel/function.h>

// @address 0x2ED370
// @original sub_2ED370 (RwTextureSetMaxAnisotropy-like setter; Shadow sub_309F90, exact match)
// @status stub (as ShadowRecomp)
// @tested builds only
X86_OVERRIDE_FUNC(sub_2ED370)
{
	ctx.eax.u32 = X86_LOAD_U32(ctx.esp.u32 + 4);
	ctx.AddEsp(1);
}
