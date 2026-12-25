#include "engine.h"
#include <algorithm>
#include <cmath>

namespace atlas {
namespace {
constexpr unsigned BatchSize = 128;
constexpr size_t MaxCachedRoots = 12'000'000;

unsigned multiplicity(const Parameters& p) {
    // Equal coefficients give a single polynomial, even in forced sampling.
    if (p.a == p.b) return p.total();
    // In exact mode the masks below 2^n and their bitwise complements
    // describe P and -P. A fixed leading term or random subset breaks this pairing.
    return !p.sampled() && !p.monic && p.a == -p.b ? 2u : 1u;
}

// Counter-based SplitMix64: scheduling and camera changes cannot affect samples.
uint64_t randomBits(uint64_t seed, unsigned index) {
    uint64_t x = seed + 0x9e3779b97f4a7c15ull * (index + 1ull);
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}
} // namespace

Coefficients Parameters::polynomial(unsigned index) const {
    auto mask = sampled() ? randomBits(seed, index) : index;
    Coefficients c{};
    for (int k = 0; k <= degree; ++k) c[k] = ((mask >> k) & 1) ? b : a;
    if (monic) c[degree] = 1;
    return c;
}

double View::scale() const {
    return std::min(width / 4.24, height / 3.72) * zoom;
}
Complex View::at(double px, double py) const {
    return {x + (px - width * 0.5) / scale(), y - (py - height * 0.5) / scale()};
}
void View::zoomAt(double px, double py, double factor) {
    Complex before = at(px, py);
    zoom = std::clamp(zoom * factor, 0.02, 1e6);
    Complex shift = before - at(px, py);
    x += shift.re;
    y += shift.im;
}

Dataset::Dataset(Parameters p) : params(p), weight(multiplicity(p)) {
    if (size_t(representatives()) * p.degree <= MaxCachedRoots)
        cache.resize((representatives() + BatchSize - 1) / BatchSize);
}
std::shared_ptr<const Batch> Dataset::batch(unsigned index, const std::atomic_bool& cancel) {
    if (!cache.empty()) {
        std::lock_guard guard(cacheLock);
        if (cache[index]) return cache[index];
    }
    unsigned begin = index * BatchSize, end = std::min(begin + BatchSize, representatives());
    auto batch = std::make_shared<Batch>();
    batch->points.reserve((end - begin) * params.degree);
    for (unsigned i = begin; i < end; ++i) {
        if (cancel.load(std::memory_order_relaxed)) return {};
        Roots r = solve(params.polynomial(i), params.degree);
        batch->zero += r.zeroPolynomial;
        batch->failed += r.failed;
        batch->points.insert(batch->points.end(), r.points.begin(), r.points.begin() + r.count);
    }
    ++batchesSolved;
    if (!cache.empty()) {
        std::lock_guard guard(cacheLock);
        cache[index] = batch;
    }
    return batch;
}

void Job::process() {
    std::call_once(init, [&] { histogram.resize(size_t(view.width) * view.height); });
    const unsigned total = data->representatives(), weight = data->weight;
    const double s = view.scale();
    while (!cancelled.load(std::memory_order_relaxed)) {
        unsigned index = next.fetch_add(1, std::memory_order_relaxed);
        if (index * BatchSize >= total) return;
        auto batch = data->batch(index, cancelled);
        if (!batch) return;
        for (Complex z : batch->points) {
            double px = (z.re - view.x) * s + view.width * 0.5;
            double py = (view.y - z.im) * s + view.height * 0.5;
            if (px >= 0 && py >= 0 && px < view.width && py < view.height) {
                auto& bin = histogram[size_t(py) * view.width + size_t(px)];
                std::atomic_ref(bin).fetch_add(weight, std::memory_order_relaxed);
            }
        }
        roots.fetch_add(static_cast<unsigned>(batch->points.size()) * weight, std::memory_order_relaxed);
        zero.fetch_add(batch->zero * weight, std::memory_order_relaxed);
        failed.fetch_add(batch->failed * weight, std::memory_order_relaxed);
        done.fetch_add(std::min(BatchSize, total - index * BatchSize) * weight);
    }
}
const std::vector<uint32_t>& Job::pixels(std::vector<uint32_t>& scratch) {
    // The last done increment is sequenced after all writes from its worker;
    // the acquire/release chain on done publishes the other workers' writes too.
    const unsigned count = done.load();
    if (count == data->params.total()) return histogram;
    if (!count) {
        scratch.clear();
        return scratch;
    }
    scratch.resize(histogram.size());
    for (size_t i = 0; i < scratch.size(); ++i)
        scratch[i] = std::atomic_ref(histogram[i]).load(std::memory_order_relaxed);
    return scratch;
}

Engine::Engine(unsigned count) {
    unsigned hw = std::thread::hardware_concurrency();
    if (!count) count = std::clamp(hw > 2 ? hw - 2 : 1u, 1u, 64u);
    workers.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        try {
            workers.emplace_back(&Engine::worker, this);
        } catch (const std::system_error&) {
            if (workers.empty()) throw;
            break; // A smaller pool is still usable under system thread pressure.
        }
    }
}
Engine::~Engine() {
    {
        std::lock_guard guard(mutex);
        if (current) current->cancelled = true;
        stopping = true;
    }
    wake.notify_all();
    for (auto& t : workers) t.join();
}
std::shared_ptr<Job> Engine::start(std::shared_ptr<Dataset> data, View view) {
    auto job = std::make_shared<Job>(std::move(data), view);
    {
        std::lock_guard guard(mutex);
        if (current) current->cancelled = true;
        current = job;
    }
    wake.notify_all();
    return job;
}
void Engine::cancel() {
    {
        std::lock_guard guard(mutex);
        if (current) current->cancelled = true;
        current.reset();
    }
    wake.notify_all();
}
void Engine::worker() {
    std::shared_ptr<Job> job;
    while (true) {
        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [&] { return stopping || current != job; });
            if (stopping) return;
            job = current;
        }
        if (!job) continue;
        try {
            job->process();
        } catch (...) {
            job->error = true;
            job->cancelled = true;
        }
    }
}
} // namespace atlas
