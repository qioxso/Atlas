#pragma once
#include "solver.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace atlas {
enum class Mode { Auto, Exact, Sample };
struct Parameters {
    double a = 1, b = -1;
    int degree = 18;
    bool monic = false;
    Mode mode = Mode::Auto;
    unsigned samples = 180000;
    uint64_t seed = 0;
    unsigned combinations() const { return a == b ? 1u : 1u << (degree + !monic); }
    bool sampled() const { return mode == Mode::Sample || (mode == Mode::Auto && combinations() > 8192); }
    unsigned total() const { return sampled() ? samples : combinations(); }
    bool operator==(const Parameters&) const = default;
    Coefficients polynomial(unsigned index) const;
};

struct View {
    int width = 1, height = 1;
    double x = 0, y = 0, zoom = 1;
    double scale() const;
    Complex at(double px, double py) const;
    void zoomAt(double px, double py, double factor);
    bool operator==(const View&) const = default;
};

struct Batch {
    std::vector<Complex> points;
    unsigned zero = 0, failed = 0;
};
// A dataset belongs to one parameter set, independent of the projection.
// Batches become immutable once published. Large exact jobs stream instead.
struct Dataset {
    explicit Dataset(Parameters p);
    const Parameters params;
    // Each representative contributes the full multiplicity to the histogram
    // and progress counters, without duplicating its coordinates in the cache.
    const unsigned weight;
    unsigned representatives() const { return params.total() / weight; }
    std::atomic<unsigned> batchesSolved{0};
    std::shared_ptr<const Batch> batch(unsigned index, const std::atomic_bool& cancel);

  private:
    std::mutex cacheLock;
    std::vector<std::shared_ptr<const Batch>> cache;
};

class Job {
  public:
    Job(std::shared_ptr<Dataset> source, View v) : data(std::move(source)), view(v) {}
    const std::shared_ptr<Dataset> data;
    const View view;
    std::atomic<unsigned> done{0}, roots{0}, zero{0}, failed{0};
    std::atomic_bool cancelled{false}, error{false};
    bool finished() const { return done.load() == data->params.total(); }
    // Partial frames use atomic loads. Finished histograms are immutable and
    // can be uploaded directly for as long as the caller retains the Job.
    const std::vector<uint32_t>& pixels(std::vector<uint32_t>& scratch);

  private:
    friend class Engine;
    std::once_flag init;
    std::vector<uint32_t> histogram;
    std::atomic<unsigned> next{0};
    void process();
};

class Engine {
  public:
    explicit Engine(unsigned count = 0);
    ~Engine();
    std::shared_ptr<Job> start(std::shared_ptr<Dataset> data, View view);
    void cancel();

  private:
    std::mutex mutex;
    std::condition_variable wake;
    std::shared_ptr<Job> current;
    bool stopping = false;
    std::vector<std::thread> workers;
    void worker();
};
} // namespace atlas
