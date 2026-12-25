// Synthetic load with adjustable unit duration. Every element follows an integer
// recurrence, so results can be checked exactly against a CPU evaluation.
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "cuda.hpp"
#include "frameshift/backend.hpp"
#include "frameshift/platform.hpp"

namespace frameshift {
namespace {

__host__ __device__ inline std::uint32_t step(std::uint32_t x) { return x * 1664525u + 1013904223u; }

__global__ void fill(std::uint32_t* data, size_t count) {
    for (size_t i = blockIdx.x * (size_t)blockDim.x + threadIdx.x; i < count; i += gridDim.x * (size_t)blockDim.x)
        data[i] = static_cast<std::uint32_t>(i);
}

__global__ void advance(std::uint32_t* data, size_t first, size_t count) {
    for (size_t i = blockIdx.x * (size_t)blockDim.x + threadIdx.x; i < count; i += gridDim.x * (size_t)blockDim.x)
        data[first + i] = step(data[first + i]);
}

class ComputeBackend final : public Backend {
public:
    explicit ComputeBackend(const ComputeOptions& o) : count_(static_cast<size_t>(o.megabytes) << 18) {
        if (o.megabytes < 1 || o.megabytes > 4096 || !(o.unit_ms > 0 && o.unit_ms <= 1000))
            throw std::invalid_argument("compute backend: unit or buffer size out of range");
        select_device(o.blocking_sync);
        FS_CUDA(cudaStreamCreate(&stream_));
        FS_CUDA(cudaMalloc(&data_, count_ * sizeof(std::uint32_t)));
        fill<<<256, 256, 0, stream_>>>(data_, count_);
        FS_CUDA(cudaGetLastError());
        FS_CUDA(cudaStreamSynchronize(stream_));
        // Size a unit in elements: warm the clocks, then scale from a timed probe.
        chunk_ = std::min<size_t>(count_, 1 << 20);
        for (int i = 0; i < 50; ++i) run(1);
        for (int round = 0; round < 4; ++round) {
            const Nanos begin = clock_ns();
            for (int i = 0; i < 10; ++i) run(1);
            const double ms = static_cast<double>(clock_ns() - begin) / 1e7;
            const double wanted = static_cast<double>(chunk_) * o.unit_ms / ms;
            chunk_ = static_cast<size_t>(std::clamp(wanted, 1024.0, static_cast<double>(count_)));
        }
    }
    ~ComputeBackend() override {
        cudaFree(data_);
        cudaStreamDestroy(stream_);
    }
    int kinds() const override { return 1; }
    int next_kind() const override { return 0; }
    int units_available() const override { return 1 << 20; }
    void run(int units) override {
        for (int i = 0; i < units; ++i) {
            const size_t first = position_;
            const size_t length = std::min(chunk_, count_ - first);
            advance<<<256, 256, 0, stream_>>>(data_, first, length);
            position_ = first + length;
            if (position_ == count_) { position_ = 0; ++rounds_; }
        }
        FS_CUDA(cudaGetLastError());
        FS_CUDA(cudaStreamSynchronize(stream_));
    }
    void calibrate(UnitCost& cost) override {
        double fastest = 1e18;
        for (int i = 0; i < 32; ++i) {
            const Nanos begin = clock_ns();
            run(1);
            fastest = std::min(fastest, static_cast<double>(clock_ns() - begin));
        }
        cost.add(0, 1, fastest);
    }
    std::string describe() const override {
        // Exact check of sampled elements against the CPU recurrence.
        size_t wrong = 0;
        for (size_t i = 0; i < 64; ++i) {
            const size_t at = i * (count_ / 64);
            std::uint32_t got = 0, expected = static_cast<std::uint32_t>(at);
            FS_CUDA(cudaMemcpy(&got, data_ + at, sizeof got, cudaMemcpyDeviceToHost));
            for (long r = 0; r < rounds_ + (at < position_ ? 1 : 0); ++r) expected = step(expected);
            wrong += got != expected;
        }
        return "compute: " + std::to_string(chunk_) + " elements per unit, " +
               (wrong ? std::to_string(wrong) + " of 64 samples WRONG" : "64 samples verified");
    }

private:
    size_t count_, chunk_ = 0, position_ = 0;
    long rounds_ = 0;
    std::uint32_t* data_ = nullptr;
    cudaStream_t stream_ = nullptr;
};

}  // namespace

std::unique_ptr<Backend> make_compute_backend(const ComputeOptions& options) {
    return std::make_unique<ComputeBackend>(options);
}

}  // namespace frameshift
