// tools/tests/test_figure3d.py: a model read by runtime/src/figure3d.cpp, whole then damaged in every place.
#include "../../../runtime/src/figure3d.h"

#include <cstdio>
#include <fstream>
#include <iterator>

using namespace ntr::figure;

static std::vector<uint8_t> file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

int main(int, char** argv) {
    const std::vector<uint8_t> model = file(argv[1]), textures = file(argv[2]);
    Model m;
    std::vector<Matrix> joints;
    if (!m.read(model, textures) || !m.stand(nullptr, joints)) return 1;
    for (const Mesh& mesh : m.meshes()) {
        std::printf("%d %d %zu\n", mesh.picture.width, mesh.picture.height, mesh.corners.size());
        for (const auto& [joint, c] : mesh.corners) {
            float at[3];
            for (int k = 0; k < 3; k++) {
                at[k] = joints[joint][3][k];
                for (int j = 0; j < 3; j++) at[k] += c.at[j] * joints[joint][j][k];
            }
            std::printf("%.2f %.2f %.2f %.2f %.2f\n", at[0], at[1], at[2], c.u, c.v);
        }
    }
    // None of these may crash or hang; what they give does not matter.
    const auto tried = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        Model other;
        std::vector<Matrix> to;
        if (other.read(a, b)) other.stand(nullptr, to);
        Moves moves;
        moves.read(a);
    };
    for (size_t i = 0; i < model.size(); i++) {
        tried({model.begin(), model.begin() + ptrdiff_t(i)}, textures);
        for (const uint8_t v : {uint8_t(0), uint8_t(0x7F), uint8_t(0xFF)}) {
            std::vector<uint8_t> bad = model;
            bad[i] = v;
            tried(bad, textures);
        }
    }
    for (size_t i = 0; i < textures.size(); i += 3) {
        tried(model, {textures.begin(), textures.begin() + ptrdiff_t(i)});
        std::vector<uint8_t> bad = textures;
        bad[i] ^= 0xFF;
        tried(model, bad);
    }
    std::puts("done");
}
