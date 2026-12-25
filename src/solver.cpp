#include "solver.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace atlas {
namespace {
// Avoid squaring a denominator of very large or very small magnitude.
Complex divide(Complex a, Complex b) {
    if (std::abs(b.re) >= std::abs(b.im)) {
        const double t = b.im / b.re, d = b.re + t * b.im;
        return {(a.re + a.im * t) / d, (a.im - a.re * t) / d};
    }
    const double t = b.re / b.im, d = b.im + t * b.re;
    return {(a.re * t + a.im) / d, (a.im * t - a.re) / d};
}

void seedRing(Complex* z, int i, int m, double radius, int edge, int attempt) {
    double offset = 0.293 + edge * 0.387 + attempt * 0.721;
    for (int k = i; k < i + m; ++k) {
        double angle = 2 * std::numbers::pi * (k - i + offset) / m;
        double r = radius * (1.03 + 0.006 * ((k * 7 + attempt) % 11));
        z[k] = {r * std::cos(angle), r * std::sin(angle)};
    }
}

// Each edge of the upper hull of (k, log |c_k|) supplies an annulus and
// its population. A non-axial phase and unequal radial offsets break symmetry.
void seeds(const double* c, int n, Complex* z, int attempt) {
    // For Littlewood and Newman, both endpoints attain the maximum after
    // normalization. No intermediate point lies above their horizontal chord.
    if (attempt == 0 && std::abs(c[0]) == 1 && std::abs(c[n]) == 1) {
        static const auto rings = [] {
            std::array<std::array<Complex, MaxDegree>, MaxDegree + 1> table{};
            for (int m = 2; m <= MaxDegree; ++m) seedRing(table[m].data(), 0, m, 1, 0, 0);
            return table;
        }();
        std::copy_n(rings[n].data(), n, z);
        return;
    }
    int hull[MaxDegree + 1], top = -1;
    double height[MaxDegree + 1];
    for (int k = 0; k <= n; ++k) {
        if (c[k] == 0) continue;
        height[k] = std::abs(c[k]) == 1 ? 0 : std::log(std::abs(c[k]));
        while (top > 0) {
            int j = hull[top], i = hull[top - 1];
            if ((height[j] - height[i]) * (k - j) > (height[k] - height[j]) * (j - i)) break;
            --top;
        }
        hull[++top] = k;
    }
    for (int edge = 0; edge < top; ++edge) {
        int i = hull[edge], j = hull[edge + 1], m = j - i;
        double radius = std::exp((height[i] - height[j]) / m);
        seedRing(z, i, m, radius, edge, attempt);
    }
}

// Horner on the unit disk. Outside it use Q(w)=w^n P(1/w), w=1/z,
// so the large powers of z in P and P' never need to be formed.
bool correction(const double* c, int n, Complex z, Complex& num, Complex& den) {
    bool reverse = z.norm2() > 1;
    Complex w = reverse ? divide({1, 0}, z) : z;
    double r = std::sqrt(w.norm2());
    const double* a = c + (reverse ? 0 : n);
    int step = reverse ? 1 : -1;
    Complex p{*a, 0}, dp{};
    double bound = std::abs(*a);
    for (int j = 0; j < n; ++j) {
        a += step;
        dp = dp * w + p;
        p = p * w;
        p.re += *a;
        bound = bound * r + std::abs(*a);
    }
    if (std::abs(p.re) + std::abs(p.im) <= 2e-15 * bound) return true;
    num = reverse ? z * p : p;
    den = reverse ? p * n - w * dp : dp;
    return false;
}

bool aberth(const double* c, int n, Complex* z, int attempt) {
    seeds(c, n, z, attempt);
    bool converged[MaxDegree]{};
    int remaining = n;
    Complex next[MaxDegree];
    for (int iter = 0; iter < 96; ++iter) {
        for (int i = 0; i < n; ++i) {
            if (converged[i]) continue;
            Complex p, dp;
            if (correction(c, n, z[i], p, dp)) {
                converged[i] = true;
                next[i] = z[i];
                if (!--remaining) return true;
                continue;
            }
            Complex sum{};
            for (int j = 0; j < n; ++j) {
                if (i == j) continue;
                Complex d = z[i] - z[j];
                double norm = d.norm2();
                if (norm < 1e-290) return false;
                double inv = 1 / norm;
                sum.re += d.re * inv;
                sum.im -= d.im * inv;
            }
            // P / (P' - P sum), rather than dividing by P' at a critical point.
            Complex denom = dp - p * sum;
            if (denom.re == 0 && denom.im == 0) return false;
            next[i] = z[i] - divide(p, denom);
            if (!(next[i].norm2() < 1e260)) return false;
        }
        // Jacobi (synchronous) update: all repulsion terms used the same z.
        std::copy_n(next, n, z);
    }
    return false;
}
} // namespace

Roots solve(const Coefficients& coefficients, int degree) {
    Roots result{};
    while (degree >= 0 && coefficients[degree] == 0) --degree;
    if (degree < 0) {
        result.zeroPolynomial = true;
        return result;
    }
    int lo = 0;
    while (lo < degree && coefficients[lo] == 0) ++lo;
    result.count = lo;
    int n = degree - lo;
    if (!n) return result;
    double scale = 0;
    for (int i = lo; i <= degree; ++i) scale = std::max(scale, std::abs(coefficients[i]));
    double c[MaxDegree + 1];
    for (int k = 0; k <= n; ++k) c[k] = coefficients[k + lo] / scale;
    Complex* z = result.points.data() + lo;
    if (n == 1) {
        z[0] = {-c[0] / c[1], 0};
        if (std::isfinite(z[0].re))
            ++result.count;
        else
            result.failed = true;
        return result;
    }
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (!aberth(c, n, z, attempt)) continue;
        for (int i = 0; i < n; ++i) {
            if (std::abs(z[i].im) < 1e-13 * std::abs(z[i].re)) z[i].im = 0;
            if (std::abs(z[i].re) < 1e-13 * std::abs(z[i].im)) z[i].re = 0;
        }
        result.count += n;
        return result;
    }
    result.failed = true;
    return result;
}
} // namespace atlas
