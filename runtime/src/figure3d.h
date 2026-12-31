// A character in 3D, made of the player's own cartridge as the matches make it (data_iz/model/char): a body, its cloth,
// a head, a face, boots, and the movements of its skeleton. Nothing of the game is in this code; every read is checked.
// Used by field_figures.cpp (docs/features/FIGURES.md).
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ntr::figure {

using Vec3 = std::array<float, 3>;
using Matrix = std::array<Vec3, 4>;  // three axes, then the place: a point is a line, on the left

struct Picture {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba5;  // 0 to 31 each
};
struct Corner {
    Vec3 at{}, normal{};
    float u = 0, v = 0;  // in texels
};
struct Mesh {
    Picture picture;
    uint32_t repeat = 0;  // bits 16 to 19 of TEXIMAGE_PARAM
    uint32_t sides = 0;   // bits 6 and 7 of POLYGON_ATTR
    std::vector<std::pair<uint16_t, Corner>> corners;  // three a triangle, each with the joint that carries it
};

// The same picture four times as large, its edges kept sharp and its colours a little clearer: seen from close, on a map.
Picture finer(const Picture& from);

// The movements of a skeleton: where each node stands from the one above it, at a frame.
class Moves {
public:
    bool read(std::vector<uint8_t> data);
    int frames() const { return frames_; }
    bool pose(int frame, std::vector<Matrix>& out) const;

private:
    std::vector<uint8_t> d_;
    size_t at_ = 0;
    int frames_ = 0, nodes_ = 0;
};
// Part of the way from one pose to another.
void mix(std::vector<Matrix>& pose, const std::vector<Matrix>& to, float share);

// A model with its textures, before any pose.
class Model {
public:
    // `textures`: the file that holds them, the model's own or another.
    bool read(const std::vector<uint8_t>& model, const std::vector<uint8_t>& textures);
    // Where each joint stands. `named`: where the node of that name does, if it is asked.
    bool stand(const std::vector<Matrix>* pose, std::vector<Matrix>& joints, const char* node = nullptr,
               Matrix* named = nullptr) const;
    const std::vector<Mesh>& meshes() const { return meshes_; }

private:
    struct Joint {
        int shape, slot;  // the shape of the drawing script, and the place of the stack it calls back (-1: none)
    };
    using OnShape = std::function<bool(int shape, int paint, const Matrix& now, const std::vector<Matrix>& stack)>;
    bool follow(const std::vector<Matrix>* pose, std::vector<Matrix>& world, const OnShape& shape) const;

    std::vector<uint8_t> d_;
    std::vector<Mesh> meshes_;  // one a material
    std::vector<Joint> joints_;
    std::vector<size_t> nodes_;
    std::vector<std::string> names_;
    size_t script_ = 0, envelopes_ = 0;
    float grow_ = 1;
};

// What a character is made of: its line of unitbase.dat, and that of its clothes in wearset.dat.
struct Look {
    uint32_t head = 0, skeleton = 0, build = 0, skin = 0;
    std::array<uint8_t, 12> wear{};
};
using Packed = std::function<std::vector<uint8_t>(const char* pack, uint32_t number)>;  // empty: not there

class Figure {
public:
    // The clips read, whose first frame is 1 (0 is how the model was made): a run and a wait, both going round.
    static constexpr int kRunFrames = 10, kStandFrames = 8;

    // Null when the cartridge lacks a part of it: most of those who never play.
    static std::unique_ptr<Figure> read(const Look& look, const std::vector<uint8_t>& skins, const Packed& packed);

    // The triangles, feet at the origin, looking along +z, `height` tall. `run`: 0 to 1 around the run, `wait`
    // around the wait; `effort`: 0 stands, 1 runs, between the two walks. The corners follow each mesh's, in its order.
    // `head`: how much larger than the matches' its head is; `up`: how far it looks up, in radians.
    bool pose(float run, float wait, float effort, std::vector<std::vector<Corner>>& out, float head = 1, float up = 0) const;
    const std::vector<const Mesh*>& meshes() const { return meshes_; }
    float height() const { return height_; }  // in its own units, standing

private:
    std::vector<Model> models_;  // the body, the head, the face, the boots
    int face_ = 2;
    Moves run_, stand_;
    std::vector<const Mesh*> meshes_;
    float height_ = 1;
};

}  // namespace ntr::figure
