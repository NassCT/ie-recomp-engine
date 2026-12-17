// Standalone C++ unit tests for runtime/src/shader_select.h and runtime/src/shaders_embedded.h.
// Verifies SPIR-V / DXIL / MSL backend format selection, entrypoint naming ("main" vs "main0"),
// priority fallback order, and binary/text integrity across all 6 embedded post-processing shaders.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include "shader_select.h"

namespace {

int g_failed = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
        g_failed++;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void test_all_embedded_shaders() {
    struct Entry {
        const char* name;
        const EmbeddedShader* shader;
    };
    const Entry all[] = {
        {"Easu", &kEasuShader},
        {"Fxaa", &kFxaaShader},
        {"Rcas", &kRcasShader},
        {"SmaaBlend", &kSmaaBlendShader},
        {"SmaaEdges", &kSmaaEdgesShader},
        {"SmaaWeights", &kSmaaWeightsShader},
    };

    for (const auto& entry : all) {
        const EmbeddedShader& sh = *entry.shader;
        CHECK(sh.spirv != nullptr && sh.spirv_size >= 20 && (sh.spirv_size % 4) == 0);
        CHECK(sh.dxil != nullptr && sh.dxil_size >= 32 && (sh.dxil_size % 4) == 0);
        CHECK(sh.msl != nullptr && sh.msl_size > 64);

        // Vulkan (SPIR-V): entrypoint "main", little-endian SPIR-V magic 0x07230203.
        ntr::SelectedShader sel;
        CHECK(ntr::select_embedded_shader(true, false, false, sh, sel));
        CHECK(sel.format == ntr::ShaderBackendFormat::Spirv);
        CHECK(sel.code == sh.spirv);
        CHECK(sel.code_size == sh.spirv_size);
        CHECK(std::strcmp(sel.entrypoint, "main") == 0);
        CHECK(sel.code[0] == 0x03 && sel.code[1] == 0x02 && sel.code[2] == 0x23 && sel.code[3] == 0x07);

        // Direct3D 12 (DXIL): entrypoint "main", DXBC container magic "DXBC".
        CHECK(ntr::select_embedded_shader(false, true, false, sh, sel));
        CHECK(sel.format == ntr::ShaderBackendFormat::Dxil);
        CHECK(sel.code == sh.dxil);
        CHECK(sel.code_size == sh.dxil_size);
        CHECK(std::strcmp(sel.entrypoint, "main") == 0);
        CHECK(std::memcmp(sel.code, "DXBC", 4) == 0);

        // Metal (MSL 2.3): entrypoint "main0", raw UTF-8 with zero NUL bytes (SDL_gpu_metal.m).
        CHECK(ntr::select_embedded_shader(false, false, true, sh, sel));
        CHECK(sel.format == ntr::ShaderBackendFormat::Msl);
        CHECK(sel.code == sh.msl);
        CHECK(sel.code_size == sh.msl_size);
        CHECK(std::strcmp(sel.entrypoint, "main0") == 0);
        CHECK(std::memchr(sel.code, '\0', sel.code_size) == nullptr);
        std::string_view msl_text(reinterpret_cast<const char*>(sel.code), sel.code_size);
        CHECK(msl_text.find("#include <metal_stdlib>") != std::string_view::npos);
        CHECK(msl_text.find("main0(") != std::string_view::npos);
        CHECK(msl_text.find("[[buffer(0)]]") != std::string_view::npos);
        CHECK(msl_text.find("[[texture(0)]]") != std::string_view::npos);
        CHECK(msl_text.find("[[user(locn1)]]") != std::string_view::npos);

        // Priority when multiple backend formats are accepted: SPIR-V > DXIL > MSL.
        CHECK(ntr::select_embedded_shader(true, true, true, sh, sel));
        CHECK(sel.format == ntr::ShaderBackendFormat::Spirv);
        CHECK(std::strcmp(sel.entrypoint, "main") == 0);

        CHECK(ntr::select_embedded_shader(false, true, true, sh, sel));
        CHECK(sel.format == ntr::ShaderBackendFormat::Dxil);
        CHECK(std::strcmp(sel.entrypoint, "main") == 0);

        // No format accepted -> returns false and zeroes out.
        CHECK(!ntr::select_embedded_shader(false, false, false, sh, sel));
        CHECK(sel.format == ntr::ShaderBackendFormat::None);
        CHECK(sel.code == nullptr && sel.code_size == 0 && sel.entrypoint == nullptr);
    }
}

void test_missing_backend_fallbacks() {
    static const unsigned char kFakeMsl[] = "fragment float4 main0() { return float4(0); }";
    const EmbeddedShader msl_only = {nullptr, 0, nullptr, 0, kFakeMsl, sizeof(kFakeMsl) - 1};
    ntr::SelectedShader sel;

    // Even if SPIR-V and DXIL are accepted, null pointers cleanly fall through to MSL.
    CHECK(ntr::select_embedded_shader(true, true, true, msl_only, sel));
    CHECK(sel.format == ntr::ShaderBackendFormat::Msl);
    CHECK(sel.code == kFakeMsl);
    CHECK(sel.code_size == sizeof(kFakeMsl) - 1);
    CHECK(std::strcmp(sel.entrypoint, "main0") == 0);

    // If only SPIR-V/DXIL are accepted and both are absent, returns false cleanly.
    CHECK(!ntr::select_embedded_shader(true, true, false, msl_only, sel));
    CHECK(sel.format == ntr::ShaderBackendFormat::None);
    CHECK(sel.code == nullptr && sel.code_size == 0 && sel.entrypoint == nullptr);

    // Zero-size non-null pointers are rejected too.
    const EmbeddedShader zero_sizes = {kFakeMsl, 0, kFakeMsl, 0, kFakeMsl, 0};
    CHECK(!ntr::select_embedded_shader(true, true, true, zero_sizes, sel));
    CHECK(sel.format == ntr::ShaderBackendFormat::None);
}

}  // namespace

int main() {
    test_all_embedded_shaders();
    test_missing_backend_fallbacks();
    if (g_failed != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failed);
        return 1;
    }
    std::puts("ok");
    return 0;
}
