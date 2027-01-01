#include "world/ErosionGrid.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <queue>

namespace voxel {

namespace {

struct FloodNode {
    f32 h = 0.0f;
    u32 idx = 0U;

    // Min-heap comparator (returns true when `this` has LOWER priority than `other`).
    // Deterministic index tie-breaking guarantees bit-identical results across platforms.
    [[nodiscard]] bool operator<(const FloodNode& other) const noexcept {
        if (h != other.h) {
            return h > other.h;
        }
        return idx > other.idx;
    }
};

[[nodiscard]] inline f32 sampleAtClamped(
    const std::vector<f32>& g,
    std::size_t n,
    i64 x,
    i64 z) noexcept {
    const i64 maxC = static_cast<i64>(n) - 1;
    const std::size_t cx = static_cast<std::size_t>(std::clamp<i64>(x, 0, maxC));
    const std::size_t cz = static_cast<std::size_t>(std::clamp<i64>(z, 0, maxC));
    return g[cz * n + cx];
}

[[nodiscard]] inline f32 catmullRom(f32 p0, f32 p1, f32 p2, f32 p3, f32 t) noexcept {
    return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
}

} // namespace

u32 erosionHashU32(i32 x, i32 z, u32 seed) noexcept {
    u32 h = seed ^ (static_cast<u32>(x) * 374761393U) ^ (static_cast<u32>(z) * 668265263U);
    h = (h ^ (h >> 13U)) * 1274126177U;
    return h ^ (h >> 16U);
}

f32 erosionHash01(i32 x, i32 z, u32 seed) noexcept {
    return static_cast<f32>(erosionHashU32(x, z, seed) & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
}

f32 erosionSmoothstep(f32 e0, f32 e1, f32 x) noexcept {
    if (std::abs(e1 - e0) < 1e-6f) {
        return (x >= e1) ? 1.0f : 0.0f;
    }
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

f32 erosionValueNoise2D(f32 x, f32 z, u32 seed) noexcept {
    const i32 xi = static_cast<i32>(std::floor(x));
    const i32 zi = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(xi);
    const f32 fz = z - static_cast<f32>(zi);
    const f32 ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    const f32 uz = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);

    const f32 a = erosionHash01(xi,     zi,     seed);
    const f32 b = erosionHash01(xi + 1, zi,     seed);
    const f32 c = erosionHash01(xi,     zi + 1, seed);
    const f32 d = erosionHash01(xi + 1, zi + 1, seed);
    const f32 ab = a + (b - a) * ux;
    const f32 cd = c + (d - c) * ux;
    return (ab + (cd - ab) * uz) * 2.0f - 1.0f;
}

f32 erosionFbm2D(f32 x, f32 z, i32 octaves, u32 seed) noexcept {
    f32 sum = 0.0f;
    f32 norm = 0.0f;
    f32 amp = 0.5f;
    f32 freq = 1.0f;
    for (i32 o = 0; o < octaves; ++o) {
        sum += erosionValueNoise2D(x * freq, z * freq, seed + static_cast<u32>(o) * 1013U) * amp;
        norm += amp;
        const f32 rx = x * 0.80f - z * 0.60f;
        const f32 rz = x * 0.60f + z * 0.80f;
        x = rx;
        z = rz;
        freq *= 2.02f;
        amp *= 0.5f;
    }
    return (norm > 1e-6f) ? (sum / norm) : 0.0f;
}

f32 erosionRidged2D(f32 x, f32 z, i32 octaves, u32 seed) noexcept {
    f32 sum = 0.0f;
    f32 norm = 0.0f;
    f32 amp = 0.55f;
    f32 freq = 1.0f;
    for (i32 o = 0; o < octaves; ++o) {
        const f32 n = erosionValueNoise2D(x * freq, z * freq, seed + static_cast<u32>(o) * 1619U);
        const f32 r = 1.0f - std::abs(n);
        sum += (r * r) * amp;
        norm += amp;
        const f32 rx = x * 0.80f - z * 0.60f;
        const f32 rz = x * 0.60f + z * 0.80f;
        x = rx;
        z = rz;
        freq *= 2.05f;
        amp *= 0.48f;
    }
    return (norm > 1e-6f) ? std::clamp(sum / norm, 0.0f, 1.0f) : 0.0f;
}

PriorityFloodResult priorityFlood(
    const std::vector<f32>& h,
    std::size_t n,
    const std::vector<u8>& outlet,
    f32 eps) {
    const std::size_t len = n * n;
    PriorityFloodResult res{};
    res.filled.assign(len, 0.0f);
    res.order.reserve(len);

    std::vector<u8> seen(len, 0U);
    std::vector<FloodNode> heapStorage;
    heapStorage.reserve(len / 3U + 64U);
    std::priority_queue<FloodNode, std::vector<FloodNode>> pq(std::less<FloodNode>{}, std::move(heapStorage));

    for (std::size_t i = 0U; i < len; ++i) {
        if (outlet[i] != 0U) {
            seen[i] = 1U;
            res.filled[i] = h[i];
            pq.push(FloodNode{h[i], static_cast<u32>(i)});
        }
    }

    const i32 nI = static_cast<i32>(n);
    while (!pq.empty()) {
        const FloodNode cur = pq.top();
        pq.pop();
        const std::size_t c = static_cast<std::size_t>(cur.idx);
        res.order.push_back(cur.idx);

        const i32 cx = static_cast<i32>(c % n);
        const i32 cz = static_cast<i32>(c / n);
        for (const D8Offset& off : kD8Offsets) {
            const i32 nx = cx + off.dx;
            const i32 nz = cz + off.dz;
            if (nx < 0 || nz < 0 || nx >= nI || nz >= nI) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * n + static_cast<std::size_t>(nx);
            if (seen[j] != 0U) {
                continue;
            }
            seen[j] = 1U;
            const f32 spill = res.filled[c] + eps;
            res.filled[j] = (h[j] < spill) ? spill : h[j];
            pq.push(FloodNode{res.filled[j], static_cast<u32>(j)});
        }
    }
    return res;
}

ReceiversResult computeReceiversD8(
    const std::vector<f32>& h,
    std::size_t n,
    const std::vector<u8>& outlet,
    bool applyJitter,
    u32 jitterSeed) {
    const std::size_t len = n * n;
    ReceiversResult res{};
    res.recv.resize(len);
    res.dist.assign(len, 1.0f);

    const i32 nI = static_cast<i32>(n);
    for (std::size_t c = 0U; c < len; ++c) {
        res.recv[c] = static_cast<u32>(c);
        if (outlet[c] != 0U) {
            continue;
        }
        const i32 cx = static_cast<i32>(c % n);
        const i32 cz = static_cast<i32>(c / n);
        f32 bestSlope = 0.0f;
        for (std::size_t k = 0U; k < kD8Offsets.size(); ++k) {
            const D8Offset& off = kD8Offsets[k];
            const i32 nx = cx + off.dx;
            const i32 nz = cz + off.dz;
            if (nx < 0 || nz < 0 || nx >= nI || nz >= nI) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * n + static_cast<std::size_t>(nx);
            f32 slope = (h[c] - h[j]) / off.dist;
            if (applyJitter && slope > 0.0f) {
                slope *= 0.75f + 0.50f * erosionHash01(static_cast<i32>(c), static_cast<i32>(k), jitterSeed);
            }
            if (slope > bestSlope) {
                bestSlope = slope;
                res.recv[c] = static_cast<u32>(j);
                res.dist[c] = off.dist;
            }
        }
    }
    return res;
}

void diffuseImplicit(
    std::vector<f32>& h,
    std::size_t n,
    const std::vector<u8>& fixed,
    const std::vector<f32>& alpha) {
    if (n < 2U) {
        return;
    }
    std::vector<f32> cp(n, 0.0f);
    std::vector<f32> dp(n, 0.0f);
    std::vector<f32> line(n, 0.0f);

    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t l = 0U; l < n; ++l) {
            auto idxOf = [&](std::size_t k) noexcept -> std::size_t {
                return (pass == 0) ? (l * n + k) : (k * n + l);
            };
            for (std::size_t k = 0U; k < n; ++k) {
                line[k] = h[idxOf(k)];
            }
            for (std::size_t k = 0U; k < n; ++k) {
                const std::size_t curIdx = idxOf(k);
                f32 a = 0.0f;
                f32 b = 1.0f;
                f32 c = 0.0f;
                if (fixed[curIdx] == 0U) {
                    const f32 ak = alpha[curIdx];
                    if (k > 0U) {
                        a = -0.5f * (ak + alpha[idxOf(k - 1U)]);
                    }
                    if (k + 1U < n) {
                        c = -0.5f * (ak + alpha[idxOf(k + 1U)]);
                    }
                    b = 1.0f - a - c;
                }
                if (k == 0U) {
                    cp[0] = c / b;
                    dp[0] = line[0] / b;
                } else {
                    const f32 denom = b - a * cp[k - 1U];
                    cp[k] = c / denom;
                    dp[k] = (line[k] - a * dp[k - 1U]) / denom;
                }
            }
            line[n - 1U] = dp[n - 1U];
            for (std::size_t k = n - 1U; k > 0U; --k) {
                line[k - 1U] = dp[k - 1U] - cp[k - 1U] * line[k];
            }
            for (std::size_t k = 0U; k < n; ++k) {
                h[idxOf(k)] = line[k];
            }
        }
    }
}

std::vector<f32> boxBlur2Pass(
    const std::vector<f32>& src,
    std::size_t n,
    std::size_t radius) {
    if (radius == 0U || n == 0U) {
        return src;
    }
    const i64 r = static_cast<i64>(radius);
    const i64 maxC = static_cast<i64>(n) - 1;
    const f32 invW = 1.0f / static_cast<f32>(2U * radius + 1U);
    auto clampIdx = [&](i64 v) noexcept -> std::size_t {
        return static_cast<std::size_t>(std::clamp<i64>(v, 0, maxC));
    };

    std::vector<f32> a = src;
    std::vector<f32> tmp(n * n, 0.0f);
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t z = 0U; z < n; ++z) {
            const std::size_t row = z * n;
            f32 sum = 0.0f;
            for (i64 x = -r; x <= r; ++x) {
                sum += a[row + clampIdx(x)];
            }
            for (std::size_t x = 0U; x < n; ++x) {
                tmp[row + x] = sum * invW;
                const i64 xi = static_cast<i64>(x);
                sum += a[row + clampIdx(xi + r + 1)] - a[row + clampIdx(xi - r)];
            }
        }
        for (std::size_t x = 0U; x < n; ++x) {
            f32 sum = 0.0f;
            for (i64 z = -r; z <= r; ++z) {
                sum += tmp[clampIdx(z) * n + x];
            }
            for (std::size_t z = 0U; z < n; ++z) {
                a[z * n + x] = sum * invW;
                const i64 zi = static_cast<i64>(z);
                sum += tmp[clampIdx(zi + r + 1) * n + x] - tmp[clampIdx(zi - r) * n + x];
            }
        }
    }
    return a;
}

std::vector<f32> maxFilterSeparable(
    const std::vector<f32>& src,
    std::size_t n,
    std::size_t radius) {
    if (radius == 0U || n == 0U) {
        return src;
    }
    const std::size_t w = 2U * radius + 1U;
    const std::size_t len = n + 2U * radius;
    std::vector<f32> buf(len, std::numeric_limits<f32>::lowest());
    std::vector<f32> pre(len, 0.0f);
    std::vector<f32> suf(len, 0.0f);

    auto runLine = [&](auto readAt, auto writeAt) {
        std::fill(buf.begin(), buf.end(), std::numeric_limits<f32>::lowest());
        for (std::size_t k = 0U; k < n; ++k) {
            buf[radius + k] = readAt(k);
        }
        for (std::size_t j = 0U; j < len; ++j) {
            pre[j] = ((j % w) == 0U) ? buf[j] : std::max(pre[j - 1U], buf[j]);
        }
        for (std::size_t j = len; j > 0U; --j) {
            const std::size_t i = j - 1U;
            suf[i] = (((i + 1U) % w) == 0U || i + 1U == len) ? buf[i] : std::max(suf[i + 1U], buf[i]);
        }
        for (std::size_t k = 0U; k < n; ++k) {
            writeAt(k, std::max(suf[k], pre[k + 2U * radius]));
        }
    };

    std::vector<f32> tmp(n * n, 0.0f);
    for (std::size_t z = 0U; z < n; ++z) {
        runLine(
            [&](std::size_t x) noexcept { return src[z * n + x]; },
            [&](std::size_t x, f32 v) noexcept { tmp[z * n + x] = v; });
    }
    std::vector<f32> out(n * n, 0.0f);
    for (std::size_t x = 0U; x < n; ++x) {
        runLine(
            [&](std::size_t z) noexcept { return tmp[z * n + x]; },
            [&](std::size_t z, f32 v) noexcept { out[z * n + x] = v; });
    }
    return out;
}

std::vector<f32> distanceFromMask(
    const std::vector<u8>& source,
    std::size_t n) {
    const std::size_t len = n * n;
    std::vector<f32> dist(len, std::numeric_limits<f32>::infinity());
    std::deque<std::size_t> q;
    for (std::size_t i = 0U; i < len; ++i) {
        if (source[i] != 0U) {
            dist[i] = 0.0f;
            q.push_back(i);
        }
    }
    const i32 nI = static_cast<i32>(n);
    while (!q.empty()) {
        const std::size_t c = q.front();
        q.pop_front();
        const i32 cx = static_cast<i32>(c % n);
        const i32 cz = static_cast<i32>(c / n);
        const f32 dc = dist[c];
        for (const D8Offset& off : kD8Offsets) {
            const i32 nx = cx + off.dx;
            const i32 nz = cz + off.dz;
            if (nx < 0 || nz < 0 || nx >= nI || nz >= nI) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * n + static_cast<std::size_t>(nx);
            const f32 cand = dc + off.dist;
            if (cand < dist[j] - 1e-4f) {
                dist[j] = cand;
                q.push_back(j);
            }
        }
    }
    return dist;
}

f32 sampleGridBilinear(
    const std::vector<f32>& g,
    std::size_t n,
    f32 x,
    f32 z) noexcept {
    if (n == 0U || g.empty()) {
        return 0.0f;
    }
    const f32 xf = std::floor(x);
    const f32 zf = std::floor(z);
    const f32 tx = x - xf;
    const f32 tz = z - zf;
    const i64 xi = static_cast<i64>(xf);
    const i64 zi = static_cast<i64>(zf);
    const f32 a = sampleAtClamped(g, n, xi, zi) * (1.0f - tx) + sampleAtClamped(g, n, xi + 1, zi) * tx;
    const f32 b = sampleAtClamped(g, n, xi, zi + 1) * (1.0f - tx) + sampleAtClamped(g, n, xi + 1, zi + 1) * tx;
    return a * (1.0f - tz) + b * tz;
}

f32 sampleGridBicubic(
    const std::vector<f32>& g,
    std::size_t n,
    f32 x,
    f32 z) noexcept {
    if (n == 0U || g.empty()) {
        return 0.0f;
    }
    const f32 xf = std::floor(x);
    const f32 zf = std::floor(z);
    const f32 tx = x - xf;
    const f32 tz = z - zf;
    const i64 xi = static_cast<i64>(xf);
    const i64 zi = static_cast<i64>(zf);
    std::array<f32, 4> col{};
    for (i64 k = 0; k < 4; ++k) {
        const i64 zz = zi - 1 + k;
        col[static_cast<std::size_t>(k)] = catmullRom(
            sampleAtClamped(g, n, xi - 1, zz),
            sampleAtClamped(g, n, xi,     zz),
            sampleAtClamped(g, n, xi + 1, zz),
            sampleAtClamped(g, n, xi + 2, zz),
            tx);
    }
    return catmullRom(col[0], col[1], col[2], col[3], tz);
}

} // namespace voxel
