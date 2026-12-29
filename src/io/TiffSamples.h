#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace codec {

// Decodes TIFF sample rows without casting the byte buffer to a wider pointer type
// (the bytes need not be aligned): each row is copied once into aligned storage.
struct TiffSampleRow {
    uint16_t bps;
    bool floating;
    bool palette;
    double maxv;
    const uint8_t *bytes = nullptr;
    std::vector<float> floats;
    std::vector<uint16_t> words;
    std::vector<uint32_t> dwords;

    TiffSampleRow(uint16_t bits, bool flt, bool pal, double maximum, size_t lineBytes)
        : bps(bits), floating(flt), palette(pal), maxv(maximum) {
        if (floating) floats.resize(lineBytes / sizeof(float));
        else if (bps == 16) words.resize(lineBytes / sizeof(uint16_t));
        else if (bps == 32) dwords.resize(lineBytes / sizeof(uint32_t));
    }

    void load(const uint8_t *buf) {
        bytes = buf;
        if (!floats.empty()) std::memcpy(floats.data(), buf, floats.size() * sizeof(float));
        else if (!words.empty()) std::memcpy(words.data(), buf, words.size() * sizeof(uint16_t));
        else if (!dwords.empty()) std::memcpy(dwords.data(), buf, dwords.size() * sizeof(uint32_t));
    }

    float at(size_t idx) const {
        double v;
        if (floating) v = floats[idx];
        else if (bps == 8) v = bytes[idx];
        else if (bps == 16) v = words[idx];
        else v = dwords[idx];
        return float(palette ? v : v / maxv);
    }
};

} // namespace codec
