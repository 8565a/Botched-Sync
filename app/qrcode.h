// zunesync — a small QR code maker (byte mode, medium error correction, versions 1 to 10),
// used to show the phone-pairing code. Follows the QR Code spec (ISO/IEC 18004);
// the layout follows Project Nayuki's public-domain-style reference design.
// License: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace qr {

// Returns size x size modules (true = dark), [row][column], or empty if the text is too long.
inline std::vector<std::vector<bool>> encode(const std::string &text)
{
    static const int eccPerBlock[11] = {0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
    static const int numBlocks[11] = {0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5};
    auto rawModules = [](int v) {
        int r = (16 * v + 128) * v + 64;
        if (v >= 2) {
            const int n = v / 7 + 2;
            r -= (25 * n - 10) * n - 55;
            if (v >= 7) r -= 36;
        }
        return r;
    };
    auto dataCodewords = [&](int v) { return rawModules(v) / 8 - eccPerBlock[v] * numBlocks[v]; };

    int ver = 0;
    for (int v = 1; v <= 10; ++v) {
        const int bits = 4 + (v < 10 ? 8 : 16) + int(text.size()) * 8;
        if (bits <= dataCodewords(v) * 8) { ver = v; break; }
    }
    if (!ver)
        return {};

    // data bits
    std::vector<bool> bb;
    auto put = [&](uint32_t val, int len) { for (int i = len - 1; i >= 0; --i) bb.push_back((val >> i) & 1); };
    put(4, 4);
    put(uint32_t(text.size()), ver < 10 ? 8 : 16);
    for (unsigned char c : text) put(c, 8);
    const int capBits = dataCodewords(ver) * 8;
    put(0, std::min(4, capBits - int(bb.size())));
    put(0, (8 - int(bb.size()) % 8) % 8);
    for (uint8_t pad = 0xEC; int(bb.size()) < capBits; pad ^= 0xEC ^ 0x11) put(pad, 8);
    std::vector<uint8_t> data(bb.size() / 8, 0);
    for (size_t i = 0; i < bb.size(); ++i) data[i >> 3] |= uint8_t(bb[i]) << (7 - (i & 7));

    // Reed-Solomon
    auto mul = [](uint8_t x, uint8_t y) {
        int z = 0;
        for (int i = 7; i >= 0; --i) {
            z = (z << 1) ^ ((z >> 7) * 0x11D);
            z ^= ((y >> i) & 1) * x;
        }
        return uint8_t(z);
    };
    const int ecc = eccPerBlock[ver], blocks = numBlocks[ver];
    std::vector<uint8_t> div(ecc, 0);
    div[ecc - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < ecc; ++i) {
        for (int j = 0; j < ecc; ++j) {
            div[j] = mul(div[j], root);
            if (j + 1 < ecc) div[j] ^= div[j + 1];
        }
        root = mul(root, 0x02);
    }
    const int raw = rawModules(ver) / 8;
    const int numShort = blocks - raw % blocks, shortLen = raw / blocks;
    std::vector<std::vector<uint8_t>> bl;
    for (int i = 0, k = 0; i < blocks; ++i) {
        const int n = shortLen - ecc + (i < numShort ? 0 : 1);
        std::vector<uint8_t> d(data.begin() + k, data.begin() + k + n);
        k += n;
        std::vector<uint8_t> rem(ecc, 0);
        for (uint8_t b : d) {
            const uint8_t f = b ^ rem[0];
            rem.erase(rem.begin());
            rem.push_back(0);
            for (int j = 0; j < ecc; ++j) rem[j] ^= mul(div[j], f);
        }
        if (i < numShort) d.push_back(0);
        d.insert(d.end(), rem.begin(), rem.end());
        bl.push_back(d);
    }
    std::vector<uint8_t> all;
    for (size_t i = 0; i < bl[0].size(); ++i)
        for (int j = 0; j < blocks; ++j)
            if (i != size_t(shortLen - ecc) || j >= numShort)
                all.push_back(bl[j][i]);

    // function patterns
    const int size = ver * 4 + 17;
    std::vector<std::vector<bool>> m(size, std::vector<bool>(size, false)), fn = m;
    auto set = [&](int x, int y, bool dark) { m[y][x] = dark; fn[y][x] = true; };
    for (int i = 0; i < size; ++i) { set(6, i, i % 2 == 0); set(i, 6, i % 2 == 0); }
    auto finder = [&](int cx, int cy) {
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx) {
                const int d = std::max(std::abs(dx), std::abs(dy)), x = cx + dx, y = cy + dy;
                if (x >= 0 && x < size && y >= 0 && y < size) set(x, y, d != 2 && d != 4);
            }
    };
    finder(3, 3); finder(size - 4, 3); finder(3, size - 4);
    if (ver > 1) {
        const int n = ver / 7 + 2;
        const int step = (ver * 4 + n * 2 + 1) / (n * 2 - 2) * 2;
        std::vector<int> pos(n);
        pos[0] = 6;
        for (int i = n - 1, p = size - 7; i >= 1; --i, p -= step) pos[i] = p;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)) continue;
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        set(pos[i] + dx, pos[j] + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
            }
    }
    auto format = [&](int mask) {
        const int d = (0 << 3) | mask;   // 0 = medium error correction
        int rem = d;
        for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        const int bits = ((d << 10) | rem) ^ 0x5412;
        auto b = [&](int i) { return ((bits >> i) & 1) != 0; };
        for (int i = 0; i <= 5; ++i) set(8, i, b(i));
        set(8, 7, b(6)); set(8, 8, b(7)); set(7, 8, b(8));
        for (int i = 9; i < 15; ++i) set(14 - i, 8, b(i));
        for (int i = 0; i < 8; ++i) set(size - 1 - i, 8, b(i));
        for (int i = 8; i < 15; ++i) set(8, size - 15 + i, b(i));
        set(8, size - 8, true);
    };
    format(0);   // reserves the format areas
    if (ver >= 7) {
        int rem = ver;
        for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
        const long bits = (long(ver) << 12) | rem;
        for (int i = 0; i < 18; ++i) {
            const bool b = (bits >> i) & 1;
            const int a = size - 11 + i % 3, c = i / 3;
            set(a, c, b); set(c, a, b);
        }
    }

    // codewords, zigzag from the bottom right
    size_t i = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < size; ++vert)
            for (int j = 0; j < 2; ++j) {
                const int x = right - j;
                const bool up = ((right + 1) & 2) == 0;
                const int y = up ? size - 1 - vert : vert;
                if (!fn[y][x] && i < all.size() * 8) {
                    m[y][x] = ((all[i >> 3] >> (7 - (i & 7))) & 1) != 0;
                    ++i;
                }
            }
    }

    // mask: pick the one with the lowest penalty
    auto masked = [&](int mask) {
        auto g = m;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                if (fn[y][x]) continue;
                bool inv = false;
                switch (mask) {
                case 0: inv = (x + y) % 2 == 0; break;
                case 1: inv = y % 2 == 0; break;
                case 2: inv = x % 3 == 0; break;
                case 3: inv = (x + y) % 3 == 0; break;
                case 4: inv = (x / 3 + y / 2) % 2 == 0; break;
                case 5: inv = x * y % 2 + x * y % 3 == 0; break;
                case 6: inv = (x * y % 2 + x * y % 3) % 2 == 0; break;
                default: inv = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
                }
                g[y][x] = g[y][x] != inv;
            }
        return g;
    };
    auto penalty = [&](const std::vector<std::vector<bool>> &g) {
        long p = 0, dark = 0;
        for (int a = 0; a < size; ++a) {
            int runR = 1, runC = 1;
            for (int b = 1; b < size; ++b) {
                if (g[a][b] == g[a][b - 1]) { if (++runR == 5) p += 3; else if (runR > 5) ++p; } else runR = 1;
                if (g[b][a] == g[b - 1][a]) { if (++runC == 5) p += 3; else if (runC > 5) ++p; } else runC = 1;
            }
        }
        for (int y = 0; y < size - 1; ++y)
            for (int x = 0; x < size - 1; ++x)
                if (g[y][x] == g[y][x + 1] && g[y][x] == g[y + 1][x] && g[y][x] == g[y + 1][x + 1]) p += 3;
        for (const auto &row : g) for (bool b : row) dark += b;
        const long total = long(size) * size;
        p += (std::labs(dark * 20 - total * 10) + total - 1) / total - 1 > 0
                 ? ((std::labs(dark * 20 - total * 10) + total - 1) / total - 1) * 10 : 0;
        return p;
    };
    int best = 0;
    long bestP = -1;
    for (int k = 0; k < 8; ++k) {
        format(k);
        const long p = penalty(masked(k));
        if (bestP < 0 || p < bestP) { bestP = p; best = k; }
    }
    format(best);
    return masked(best);
}

} // namespace qr
