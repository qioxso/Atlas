#pragma once
#include <array>

namespace atlas {
constexpr int MaxDegree = 24;
using Coefficients = std::array<double, MaxDegree + 1>;

struct Complex {
    double re, im;
    Complex operator+(Complex b) const { return {re + b.re, im + b.im}; }
    Complex operator-(Complex b) const { return {re - b.re, im - b.im}; }
    Complex operator*(Complex b) const { return {re * b.re - im * b.im, re * b.im + im * b.re}; }
    Complex operator*(double s) const { return {re * s, im * s}; }
    double norm2() const { return re * re + im * im; }
};
struct Roots {
    std::array<Complex, MaxDegree> points;
    int count = 0;
    bool zeroPolynomial = false;
    bool failed = false;
};
// Ascending powers. Returns roots with multiplicity, including all factors z.
Roots solve(const Coefficients& coefficients, int degree);
} // namespace atlas
