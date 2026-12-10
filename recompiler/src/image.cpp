#include "image.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace xlat {

namespace {

// Manifest paths are UTF-8; on Windows a narrow std::string path would use the ANSI code page.
std::filesystem::path from_utf8(const std::string& s) { return std::u8string(s.begin(), s.end()); }

std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> out(1);
    for (char ch : line) {
        if (ch == '\t') out.emplace_back();
        else if (ch != '\r') out.back() += ch;
    }
    return out;
}

uint32_t number(const std::string& s) { return uint32_t(std::stoul(s, nullptr, 0)); }

std::vector<uint8_t> slurp(const std::string& path) {
    std::ifstream in(from_utf8(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

std::string hex(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08Xu", v);
    return buf;
}

std::string symbol(const Module& m, const Routine& r) {
    char buf[80];
    std::snprintf(buf, sizeof buf, "fn_%s_%08x", m.name.c_str(), r.addr);
    return buf;
}

void Module::touch(uint32_t addr, uint32_t n) const {
    if (used_.size() != bytes.size()) used_.assign(bytes.size(), false);
    for (uint32_t i = 0; i < n; i++) used_[addr - base + i] = true;
}

std::optional<uint32_t> Module::word(uint32_t addr) const {
    if (!holds(addr, 4)) return std::nullopt;
    touch(addr, 4);
    const uint8_t* p = &bytes[addr - base];
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

std::optional<uint16_t> Module::half(uint32_t addr) const {
    if (!holds(addr, 2)) return std::nullopt;
    touch(addr, 2);
    const uint8_t* p = &bytes[addr - base];
    return uint16_t(p[0] | p[1] << 8);
}

const Routine* Module::routine_at(uint32_t addr) const {
    auto it = std::lower_bound(routines.begin(), routines.end(), addr,
                               [](const Routine& r, uint32_t a) { return r.addr < a; });
    return it != routines.end() && it->addr == addr ? &*it : nullptr;
}

void Module::sort_routines() {
    std::sort(routines.begin(), routines.end(), [](const Routine& a, const Routine& b) { return a.addr < b.addr; });
}

bool Module::add_inner_entry(uint32_t addr, bool thumb) {
    const Routine* outer = nullptr;
    for (const Routine& r : routines) {
        if (r.addr == addr) return false;
        if (!r.inner && r.addr < addr && addr < r.end) outer = &r;
    }
    if (!outer) return false;
    Routine e;
    e.addr = addr;
    e.end = outer->end;
    e.thumb = thumb;
    e.inner = true;
    char name[32];
    std::snprintf(name, sizeof name, "sub_%08x", addr);
    e.name = name;
    auto at = std::upper_bound(routines.begin(), routines.end(), addr,
                               [](uint32_t a, const Routine& r) { return a < r.addr; });
    routines.insert(at, e);
    return true;
}

std::vector<std::pair<uint32_t, uint32_t>> Module::code_spans() const {
    std::vector<bool> mark = used_;
    mark.resize(bytes.size(), false);
    for (const Routine& r : routines) {
        for (uint32_t a = r.addr; a < r.end && holds(a); a++) mark[a - base] = true;
    }
    std::vector<std::pair<uint32_t, uint32_t>> spans;
    for (uint32_t i = 0; i < mark.size(); i++) {
        if (!mark[i]) continue;
        if (!spans.empty() && spans.back().second == base + i) spans.back().second++;
        else spans.emplace_back(base + i, base + i + 1);
    }
    return spans;
}

Image Image::load(const std::string& manifest) {
    std::ifstream in(from_utf8(manifest));
    if (!in) throw std::runtime_error("cannot open " + manifest);
    Image img;
    std::map<std::string, std::string> hooks;
    std::string line;
    auto current = [&]() -> Module& {
        if (img.modules.empty()) throw std::runtime_error("manifest line before any module: " + line);
        return img.modules.back();
    };
    while (std::getline(in, line)) {
        if (line.empty() || line == "\r") continue;
        auto f = fields(line);
        const std::string& kind = f[0];
        if (kind == "module" && f.size() >= 4) {
            Module m;
            m.name = f[1];
            m.base = number(f[2]);
            m.bytes = slurp(f[3]);
            img.modules.push_back(std::move(m));
        } else if (kind == "section" && f.size() >= 4) {
            current();  // sections only describe the module; the translator does not need them
        } else if (kind == "func" && f.size() >= 5) {
            Routine r;
            r.addr = number(f[1]);
            r.end = r.addr + number(f[2]);
            r.thumb = f[3] == "thumb";
            r.name = f[4];
            current().routines.push_back(r);
        } else if (kind == "entry" && f.size() >= 4) {
            Routine r;
            r.addr = number(f[1]);
            r.thumb = f[2] == "thumb";
            r.name = f[3];
            r.inner = true;
            current().routines.push_back(r);
        } else if (kind == "hle" && f.size() >= 3) {
            hooks[f[1]] = f[2];
        } else {
            throw std::runtime_error("bad manifest line: " + line);
        }
    }
    std::set<std::string> hooked;
    for (Module& m : img.modules) {
        m.sort_routines();
        // A listed inner entry runs to the end of the last routine that starts before it.
        uint32_t outer_end = 0;
        for (Routine& r : m.routines) {
            if (r.inner) r.end = outer_end;
            else outer_end = r.end;
            if (auto h = hooks.find(r.name); h != hooks.end()) {
                r.hook = h->second;
                hooked.insert(h->first);
            }
        }
    }
    // A hook whose name no routine has is a stale hle.tsv line (a renamed function, or a
    // manifest of a few overlays only): the function would run recompiled, so say it.
    for (const auto& [name, id] : hooks)
        if (!hooked.contains(name)) std::fprintf(stderr, "warning: hle %s (%s): no such function\n", name.c_str(), id.c_str());
    return img;
}

std::pair<const Module*, const Routine*> Image::callee(const Module& from, uint32_t addr) const {
    if (from.holds(addr)) return {&from, from.routine_at(addr)};
    for (const Module& m : modules) {
        if (!m.overlay() && m.holds(addr)) return {&m, m.routine_at(addr)};
    }
    return {nullptr, nullptr};
}

}  // namespace xlat
