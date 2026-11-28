#include "ps2_runtime.h"
extern "C" void ps2_ee_intc_raise(u32 bits) { (void)bits; } /* GS-only harness has no EE runtime linked. */
#include "gs_d3d11.cpp"
#include <cstdio>
#include <cstdlib>

static void fail(const char* s) { std::fprintf(stderr, "GS GIF test failed: %s\n", s); std::exit(1); }
static R128 make_tag(unsigned nloop, unsigned flg, unsigned nreg, u64 desc) {
    R128 q{};
    q.lo = (u64)(nloop & 0x7FFFu) | ((u64)(flg & 3u) << 58) | ((u64)(nreg & 15u) << 60);
    q.hi = desc;
    return q;
}
static R128 xyz(unsigned x, unsigned y, u32 z) {
    R128 q{}; q.lo = (u64)(x & 0xFFFFu) | ((u64)(y & 0xFFFFu) << 32); q.hi = z; return q;
}
static R128 rgba(unsigned r, unsigned g, unsigned b, unsigned a) {
    R128 q{}; const u32 rgba32 = (r & 255u) | ((g & 255u) << 8) | ((b & 255u) << 16) | ((a & 255u) << 24);
    q.lo = (u64)rgba32 | ((u64)0x3F800000u << 32); return q; /* Q=1.0 */
}
int main() {
    /* PACKED: PRE sets PRIM=TRIANGLELIST; each loop sends RGBA then XYZ2. */
    R128 tag = make_tag(3, 0, 2, 0x51u); /* descriptors 1,5 */
    tag.lo |= (1ull << 46) | (3ull << 47); /* PRE + PRIM */
    gs_gif_write(&tag);
    R128 q{};
    q = rgba(255,0,0,255); gs_gif_write(&q);
    q = xyz(32768,32768,0x10000000u); gs_gif_write(&q);
    q = rgba(0,255,0,255); gs_gif_write(&q);
    q = xyz(33000,32768,0x20000000u); gs_gif_write(&q);
    q = rgba(0,0,255,255); gs_gif_write(&q);
    q = xyz(32768,33000,0x30000000u); gs_gif_write(&q);
    if (g_batch.size() != 3) fail("PACKED triangle did not emit 3 vertices");
    if (g_batch[0].r < .99f || g_batch[0].g > .01f || g_batch[0].b > .01f || g_batch[0].a < .99f)
        fail("PACKED RGBAQ channel decode");
    if (g_batch[2].z < .18f || g_batch[2].z > .20f) fail("PACKED XYZ2 depth decode");

    /* REGLIST: PRE sets PRIM; six 64-bit values are RGBA,XYZ repeated. */
    g_batch.clear(); g_in = false; g_qn = 0;
    tag = make_tag(3, 1, 2, 0x51u);
    tag.lo |= (1ull << 46) | (3ull << 47);
    gs_gif_write(&tag);
    const u64 regs[6] = {
        (u64)255u | ((u64)0u<<8) | ((u64)0u<<16) | ((u64)255u<<24), (u64)32768u | ((u64)32768u<<32),
        (u64)0u | ((u64)255u<<8) | ((u64)0u<<16) | ((u64)255u<<24), (u64)33000u | ((u64)32768u<<32),
        (u64)0u | ((u64)0u<<8) | ((u64)255u<<16) | ((u64)255u<<24), (u64)32768u | ((u64)33000u<<32)};
    for (int i=0; i<6; i+=2) { q.lo=regs[i]; q.hi=regs[i+1]; gs_gif_write(&q); }
    if (g_batch.size() != 3) fail("REGLIST triangle did not emit 3 vertices");

    /* IMAGE mode: host-to-local PSMCT32 upload into the 4 MiB GS VRAM model. */
    g_batch.clear(); g_in = false;
    g_bitbltbuf = ((u64)1u << 48); /* DBW = 1 (bits 48..53) */
    g_trxpos = 0; g_trxreg = 4u | ((u64)1u << 32); g_trxdir = 0; g_image_index = 0;
    tag = make_tag(1, 2, 0, 0); gs_gif_write(&tag);
    q.lo = 0x11223344u | ((u64)0x55667788u << 32);
    q.hi = 0x99AABBCCu | ((u64)0xDDEEFF00u << 32);
    gs_gif_write(&q);
    const u32 expected[4] = {0x11223344u,0x55667788u,0x99AABBCCu,0xDDEEFF00u};
    for (int i=0;i<4;i++) { u32 got=0; std::memcpy(&got, g_vram.data()+i*4, 4); if(got!=expected[i]) fail("IMAGE PSMCT32 upload"); }
    /* Non-zero DSAX/DSAY exercise TRXPOS high-word bit layout. */
    g_trxpos = (1ull << 32) | (2ull << 48); g_image_index = 0; g_trxdir = 0;
    tag = make_tag(1, 3, 0, 0); gs_gif_write(&tag); /* IMAGE2 */
    q.lo = 0xA1A2A3A4u | ((u64)0xB1B2B3B4u << 32); q.hi = 0xC1C2C3C4u | ((u64)0xD1D2D3D4u << 32);
    gs_gif_write(&q);
    { u32 got=0; std::memcpy(&got, g_vram.data()+((2u*64u+1u)*4u), 4); if(got!=0xA1A2A3A4u) fail("IMAGE2 TRXPOS DSAX/DSAY"); }
    /* Basic PSMCT32 texture upload and TME vertex flag using a mock D3D11 device. */
    ID3D11Device fake_device;
    g_dev = &fake_device;
    const unsigned tex_base = 256u;
    const u32 tex_pixels[4] = {0xFF112233u, 0xFF445566u, 0xFF778899u, 0xFFAABBCCu};
    for (unsigned y=0; y<2; ++y) for (unsigned x=0; x<2; ++x) {
        size_t off = tex_base + ((size_t)y * 64u + x) * 4u;
        std::memcpy(g_vram.data()+off, &tex_pixels[y*2+x], 4);
    }
    const u64 tex0 = 1ull | (1ull<<14) | (1ull<<26) | (1ull<<30); /* TBP=1, TBW=1, PSMCT32, 2x2 */
    set_tex0(tex0);
    set_prim(0x10u); /* TME enabled */
    if (!fake_device.last_texture || fake_device.last_texture->width != 2 || fake_device.last_texture->height != 2)
        fail("PSMCT32 texture dimensions");
    for (unsigned i=0;i<4;i++) {
        u32 got=0; std::memcpy(&got, fake_device.last_texture->pixels.data()+i*4, 4);
        if (got != tex_pixels[i]) fail("PSMCT32 texture pixel decode");
    }
    Vtx textured_v = make_vertex(32768u, 32768u, 0x10000000u);
    if (textured_v.textured < 0.5f) fail("TME textured vertex flag");
    release_texture(); g_dev = nullptr;

    /* Host keyboard bridge produces active-low PS2 pad bits. */
    if (gs_pad_read(0) != 0xFFFFu) fail("initial pad state");
    set_key('X', true);
    if ((gs_pad_read(0) & 0x4000u) != 0) fail("keyboard cross press mapping");
    set_key('X', false);
    if ((gs_pad_read(0) & 0x4000u) == 0) fail("keyboard cross release mapping");
    if (gs_pad_read(2) != 0xFFFFu) fail("invalid pad port handling");

    /* ZBUF/TEST register fields select the simple GS depth state. */
    reg_ad(0x47u, (1ull<<16) | (3ull<<17));
    if (!g_ztest || g_ztst != 3u) fail("TEST_1 ZTEST/ZTST decode");
    reg_ad(0x4Eu, (1ull<<32));
    if (g_zwrite) fail("ZBUF_1 ZMSK decode");
    ID3D11DepthStencilState zstate_write, zstate_nowrite, zstate_off;
    g_depthStates[3][0] = &zstate_nowrite; g_depthStates[3][1] = &zstate_write; g_depthOff = &zstate_off;
    if (gs_current_depth_state() != &zstate_nowrite) fail("GS depth state selection with ZMSK");
    reg_ad(0x4Eu, 0); /* ZMSK=0 => write enabled */
    if (gs_current_depth_state() != &zstate_write) fail("GS depth write enable selection");
    g_ztest = false;
    if (gs_current_depth_state() != &zstate_off) fail("GS ZTEST disable selection");
    if (gs_depth_compare(0) != D3D11_COMPARISON_NEVER || gs_depth_compare(1) != D3D11_COMPARISON_ALWAYS ||
        gs_depth_compare(2) != D3D11_COMPARISON_GREATER_EQUAL || gs_depth_compare(3) != D3D11_COMPARISON_GREATER)
        fail("GS ZTST to D3D comparison mapping");

    /* All seven valid primitive modes are routed into triangle batches. */
    g_batch.clear(); g_qn = 0; g_prim = 0;
    push_vertex(32768,32768,0x10000000u);
    if (g_batch.size() != 6) fail("point primitive conversion");
    g_batch.clear(); g_qn = 0; g_prim = 1;
    push_vertex(32768,32768,0x10000000u); push_vertex(33000,33000,0x10000000u);
    if (g_batch.size() != 6) fail("line-list primitive conversion");
    g_batch.clear(); g_qn = 0; g_prim = 2;
    for (unsigned i=0;i<3;i++) push_vertex(32768u+i*100u,32768u+i*80u,0x10000000u);
    if (g_batch.size() != 12) fail("line-strip primitive conversion");
    g_batch.clear(); g_qn = 0; g_prim = 3;
    for (unsigned i=0;i<3;i++) push_vertex(32768u+i*100u,32768u+i*80u,0x10000000u);
    if (g_batch.size() != 3) fail("triangle-list primitive conversion");
    g_batch.clear(); g_qn = 0; g_prim = 4;
    for (unsigned i=0;i<4;i++) push_vertex(32768u+i*100u,32768u+i*80u,0x10000000u);
    if (g_batch.size() != 6) fail("triangle-strip primitive conversion");
    g_batch.clear(); g_qn = 0; g_prim = 5;
    for (unsigned i=0;i<4;i++) push_vertex(32768u+i*100u,32768u+i*80u,0x10000000u);
    if (g_batch.size() != 6) fail("triangle-fan primitive conversion");
    g_batch.clear(); g_qn = 0; g_prim = 6;
    push_vertex(32768,32768,0x10000000u); push_vertex(33000,33000,0x10000000u);
    if (g_batch.size() != 6) fail("sprite primitive conversion");
    std::puts("GS GIF regression: PASS (PACKED, REGLIST, PACKED RGBAQ, IMAGE/IMAGE2 PSMCT32, TEX0/TME, keyboard PAD, ZTEST/ZMSK, PRIM 0..6)");
    return 0;
}
