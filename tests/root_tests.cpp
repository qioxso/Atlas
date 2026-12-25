#include "engine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string_view>
using namespace atlas;
using namespace std::chrono_literals;
#define CHECK(expr)                                                                                        \
    do {                                                                                                   \
        if (!(expr)) throw std::runtime_error(#expr);                                                      \
    } while (false)

void checkRoots(const Coefficients& c, int n) {
    Roots r = solve(c, n);
    while (n >= 0 && c[n] == 0) --n;
    CHECK(!r.failed && r.count == std::max(n, 0));
    CHECK(r.zeroPolynomial == (n < 0));
    Complex sum{};
    for (int i = 0; i < r.count; ++i) {
        Complex z = r.points[i];
        sum = sum + z;
        Complex value{};
        double bound = 0;
        for (int j = n; j >= 0; --j) {
            value = value * z + Complex{c[j], 0};
            bound = bound * std::sqrt(z.norm2()) + std::abs(c[j]);
        }
        CHECK(std::hypot(value.re, value.im) <= 1e-11 * bound);
    }
    if (n > 0) {
        double target = -c[n - 1] / c[n];
        CHECK(std::abs(sum.re - target) + std::abs(sum.im) < 1e-4 * (1 + std::abs(target)));
    }
}
void waitFor(const std::shared_ptr<Job>& j) {
    auto end = std::chrono::steady_clock::now() + 20s;
    while (!j->finished()) {
        CHECK(!j->error && !j->cancelled && std::chrono::steady_clock::now() < end);
        std::this_thread::sleep_for(1ms);
    }
}
// Independent reference: solve every generated equation, without the paired
// masks optimization. Compare all pixels, not just total roots or checksums.
void checkHistogram(Engine& engine, Parameters p, unsigned expectedWeight) {
    View view{337, 298, -0.13, 0.18, 1.28};
    auto data = std::make_shared<Dataset>(p);
    CHECK(data->weight == expectedWeight);
    auto job = engine.start(data, view);
    waitFor(job);
    std::vector<uint32_t> expected(size_t(view.width) * view.height), scratch;
    unsigned roots = 0, zero = 0;
    for (unsigned i = 0; i < p.total(); ++i) {
        auto r = solve(p.polynomial(i), p.degree);
        CHECK(!r.failed);
        roots += r.count;
        zero += r.zeroPolynomial;
        for (int k = 0; k < r.count; ++k) {
            auto z = r.points[k];
            double x = (z.re - view.x) * view.scale() + view.width * 0.5;
            double y = (view.y - z.im) * view.scale() + view.height * 0.5;
            if (x >= 0 && x < view.width && y >= 0 && y < view.height)
                ++expected[size_t(y) * view.width + size_t(x)];
        }
    }
    CHECK(job->done == p.total() && job->zero == zero && job->roots == roots && !job->failed);
    CHECK(job->pixels(scratch) == expected);
    CHECK(scratch.empty()); // The completed histogram was not copied.
}
void checkMultiplicity() {
    Engine engine(4);
    Parameters p;
    p.degree = 12;
    checkHistogram(engine, p, 2);
    p.degree = 1;
    checkHistogram(engine, p, 2);
    p.degree = 8;
    p.a = -3.5;
    p.b = 3.5;
    p.mode = Mode::Exact;
    checkHistogram(engine, p, 2);
    p.monic = true;
    checkHistogram(engine, p, 1);
    p.monic = false;
    p.mode = Mode::Sample;
    p.samples = 5003;
    checkHistogram(engine, p, 1);
    p.a = p.b = 1;
    checkHistogram(engine, p, p.samples);
    p.a = p.b = 0;
    checkHistogram(engine, p, p.samples);
    p.monic = true;
    checkHistogram(engine, p, p.samples);
    p.mode = Mode::Exact;
    checkHistogram(engine, p, 1);
}
void stressTest(bool exact) {
    Parameters p;
    p.degree = exact ? 17 : 24;
    p.mode = exact ? Mode::Exact : Mode::Sample;
    p.samples = 500000;
    Engine engine;
    auto start = std::chrono::steady_clock::now();
    auto job = engine.start(std::make_shared<Dataset>(p), {1200, 900});
    waitFor(job);
    auto elapsed = std::chrono::steady_clock::now() - start;
    std::cout << (exact ? "Exact" : "Sampled") << " degree " << p.degree << ": " << job->done
              << " polynomials, " << job->roots << " roots, " << job->failed << " failed; "
              << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() << " ms.\n";
    CHECK(job->failed == 0 && job->roots == p.total() * p.degree);
}
int main(int argc, char** argv) try {
    if (argc > 1) {
        auto mode = std::string_view(argv[1]);
        if (mode == "--histogram")
            checkMultiplicity();
        else if (mode == "--exact" || mode == "--stress")
            stressTest(mode == "--exact");
        else
            throw std::runtime_error("Unknown test");
        return 0;
    }
    checkRoots({0, 0, -1, 1, 0}, 4);
    checkRoots({0, 0, 0}, 2);
    checkRoots({1, -2, 1}, 2);
    checkRoots({1e-200, 0, 0, -1e-200}, 3);
    checkRoots({1e200, 0, 0, -1e200}, 3);
    checkRoots({1e-50, 1e50, 1e-50}, 2);
    Parameters p;
    p.degree = 12;
    CHECK(!p.sampled() && p.total() == 8192);
    for (unsigned i = 0; i < p.total(); ++i) checkRoots(p.polynomial(i), p.degree);
    p.degree = 13;
    CHECK(p.sampled());
    p.monic = true;
    CHECK(!p.sampled() && p.polynomial(8191)[13] == 1);
    p.degree = 24;
    p.monic = false;
    p.mode = Mode::Sample;
    for (int n = 1; n <= MaxDegree; ++n) {
        p.degree = n;
        for (int i = 0; i < 400; ++i) checkRoots(p.polynomial(i), n);
    }
    p.a = -0.125;
    p.b = 3.5;
    for (int i = 0; i < 1500; ++i) checkRoots(p.polynomial(i), p.degree);
    p.a = 0;
    p.b = 1;
    for (int i = 0; i < 4000; ++i) checkRoots(p.polynomial(i), p.degree);
    p.mode = Mode::Exact;
    CHECK(p.total() == 33554432);
    View v{800, 660};
    auto point = v.at(120, 399);
    v.zoomAt(120, 399, 1.3);
    CHECK((point - v.at(120, 399)).norm2() < 1e-25);
    Engine engine(4);
    auto big = engine.start(std::make_shared<Dataset>(p), v);
    std::this_thread::sleep_for(5ms);
    p.degree = 8;
    auto data = std::make_shared<Dataset>(p);
    auto j = engine.start(data, {320, 320, 0, 0, 0.6});
    waitFor(j);
    CHECK(big->cancelled && !big->finished());
    CHECK(j->done == 512 && j->zero == 1 && j->roots == 3586 && !j->failed);
    std::vector<uint32_t> scratch;
    const auto& pixels = j->pixels(scratch);
    CHECK(std::accumulate(pixels.begin(), pixels.end(), 0u) == j->roots);
    auto before = data->batchesSolved.load();
    waitFor(engine.start(data, v));
    CHECK(before == data->batchesSolved);
    p.mode = Mode::Sample;
    p.a = 1;
    p.b = -1;
    p.samples = 5000;
    auto j1 = engine.start(std::make_shared<Dataset>(p), v);
    waitFor(j1);
    const auto& sampled = j1->pixels(scratch);
    auto j2 = engine.start(std::make_shared<Dataset>(p), v);
    waitFor(j2);
    CHECK(j2->pixels(scratch) == sampled && j2->roots == 40000);
    std::cout << "Math, scheduling and projection checks passed.\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
