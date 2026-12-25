// Llama-family inference that can stop between layer groups.
//
// Derived from tinyinfer's src/cuda/gpu_engine.cu (MIT, Copyright (c) 2026
// Aadithya, https://github.com/Aadithya-kl/tinyinfer). tinyinfer captures a whole
// decode step in one CUDA graph; here every group of layers gets its own graph.
// The kernels and their order are unchanged, and all state that crosses a group
// boundary (residual stream, KV cache) stays in device memory.
#include <algorithm>
#include <initializer_list>
#include <vector>

#include "cuda.hpp"
#include "frameshift/backend.hpp"
#include "frameshift/platform.hpp"
#include "kernels.cuh"
#include "tinf/tokenizer.h"

namespace frameshift {
namespace {

using namespace tinf;

class DeviceMemory {
public:
    DeviceMemory() = default;
    DeviceMemory(const DeviceMemory&) = delete;
    DeviceMemory& operator=(const DeviceMemory&) = delete;
    ~DeviceMemory() { for (void* p : blocks_) cudaFree(p); }
    template <class T> T* get(size_t count) {
        void* p = nullptr;
        FS_CUDA(cudaMalloc(&p, count * sizeof(T)));
        blocks_.push_back(p);
        FS_CUDA(cudaMemset(p, 0, count * sizeof(T)));
        return static_cast<T*>(p);
    }

private:
    std::vector<void*> blocks_;
};

class SegmentedModel final : public LanguageBackend {
public:
    explicit SegmentedModel(const ModelOptions& o)
        : file_(o.path), config_(file_.config()), tokenizer_(file_.tokenizer()), options_(o) {
        validate();
        select_device(o.blocking_sync);
        size_t free_bytes = 0, total = 0;
        FS_CUDA(cudaMemGetInfo(&free_bytes, &total));
        const size_t cache = 2 * cache_elements() * sizeof(__half);
        const size_t needed = file_.file_size() + cache + (64ull << 20);
        if (needed + (static_cast<size_t>(o.reserve_mb) << 20) > free_bytes)
            throw std::runtime_error("model needs about " + std::to_string(needed >> 20) + " MiB plus a reserve of " +
                                     std::to_string(o.reserve_mb) + " MiB, but only " +
                                     std::to_string(free_bytes >> 20) + " MiB of GPU memory is free");
        gpu::setup_kernels();
        try {
            FS_CUDA(cudaStreamCreateWithFlags(&stream_, cudaStreamNonBlocking));
            load();
            capture();
        } catch (...) {
            release();
            throw;
        }
        memory_mb_ = (file_.file_size() + cache) >> 20;
    }
    ~SegmentedModel() override { release(); }

    int kinds() const override { return static_cast<int>(graphs_.size()); }
    int next_kind() const override { return segment_; }
    int units_available() const override { return active_ ? kinds() - segment_ : 0; }

    void run(int units) override {
        if (units < 1 || units > units_available()) throw std::logic_error("more units requested than available");
        if (segment_ == 0) {
            host_[0] = position_ < static_cast<int>(prompt_.size()) ? prompt_[static_cast<size_t>(position_)] : last_;
            host_[1] = position_;
            FS_CUDA(cudaMemcpyAsync(ints_, host_, 2 * sizeof(int), cudaMemcpyHostToDevice, stream_));
        }
        // The output head is skipped while the prompt is read: its logits are not used.
        const bool reading = position_ + 1 < static_cast<int>(prompt_.size());
        for (int i = 0; i < units; ++i) {
            const bool head = segment_ + i == kinds() - 1;
            if (head && reading) continue;
            FS_CUDA(cudaGraphLaunch(graphs_[static_cast<size_t>(segment_ + i)], stream_));
            if (head) FS_CUDA(cudaMemcpyAsync(host_ + 2, ints_ + 2, sizeof(int), cudaMemcpyDeviceToHost, stream_));
        }
        FS_CUDA(cudaStreamSynchronize(stream_));
        segment_ += units;
        if (reading && segment_ == kinds() - 1) ++segment_;
        if (segment_ == kinds()) finish_step(reading);
    }

    void calibrate(UnitCost& cost) override {
        if (active_) throw std::logic_error("calibration needs an idle backend");
        // Position 0 is overwritten by the next prompt, so this leaves no trace.
        host_[0] = tokenizer_.bos() >= 0 ? tokenizer_.bos() : 0;
        host_[1] = 0;
        FS_CUDA(cudaMemcpyAsync(ints_, host_, 2 * sizeof(int), cudaMemcpyHostToDevice, stream_));
        // The foreground may already be running. The fastest of several rounds is the
        // one least affected by waiting for it.
        std::vector<double> fastest(graphs_.size(), 1e18);
        for (int round = 0; round < 16; ++round)
            for (size_t kind = 0; kind < graphs_.size(); ++kind) {
                const Nanos begin = clock_ns();
                FS_CUDA(cudaGraphLaunch(graphs_[kind], stream_));
                FS_CUDA(cudaStreamSynchronize(stream_));
                fastest[kind] = std::min(fastest[kind], static_cast<double>(clock_ns() - begin));
            }
        for (size_t kind = 0; kind < fastest.size(); ++kind) cost.add(static_cast<int>(kind), 1, fastest[kind]);
    }

    void begin(const std::string& prompt, int max_tokens, bool chat) override {
        if (max_tokens < 1) throw std::invalid_argument("max_tokens must be positive");
        std::vector<int> ids;
        if (tokenizer_.bos() >= 0) ids.push_back(tokenizer_.bos());
        const auto append = [&](const std::string& text, bool prefix) {
            const auto more = tokenizer_.encode(text, prefix);
            ids.insert(ids.end(), more.begin(), more.end());
        };
        if (chat && config_.chat_template == ChatTemplate::Zephyr) {
            append("<|user|>\n" + prompt, true);
            ids.push_back(tokenizer_.eos());
            append("\n<|assistant|>\n", false);
        } else if (chat && config_.chat_template == ChatTemplate::Llama2) {
            append("[INST] " + prompt + " [/INST]", true);
        } else {
            append(prompt, true);
        }
        if (ids.empty()) throw std::invalid_argument("the prompt is empty");
        if (ids.size() + static_cast<size_t>(max_tokens) > static_cast<size_t>(options_.context))
            throw std::invalid_argument("prompt of " + std::to_string(ids.size()) + " tokens plus " +
                                        std::to_string(max_tokens) + " new tokens exceeds the context of " +
                                        std::to_string(options_.context));
        prompt_ = std::move(ids);
        position_ = segment_ = produced_ = 0;
        limit_ = max_tokens;
        last_ = prompt_.back();
        ready_ = false;
        active_ = true;
    }
    void cancel() override { active_ = ready_ = false; segment_ = 0; }
    int prompt_tokens() const override { return static_cast<int>(prompt_.size()); }
    bool take_token(GeneratedToken& token) override {
        if (!ready_) return false;
        ready_ = false;
        token = pending_;
        return true;
    }
    std::string describe() const override {
        return "model: " + std::to_string(config_.n_layers) + " layers in " + std::to_string(kinds()) + " units, " +
               quant_name(config_.quant) + ", context " + std::to_string(options_.context) + ", " +
               std::to_string(memory_mb_) + " MiB";
    }

private:
    struct Layer {
        float *attention_norm, *ffn_norm;
        QMatrix qkv, out, gate_up, down;
    };

    size_t cache_elements() const {
        return static_cast<size_t>(config_.n_layers) * options_.context * config_.kv_dim();
    }

    void validate() const {
        const Config& c = config_;
        if (options_.context < 2 || options_.context > c.max_seq_len)
            throw std::invalid_argument("context must be between 2 and " + std::to_string(c.max_seq_len));
        if (options_.layers_per_unit < 1 || options_.layers_per_unit > c.n_layers)
            throw std::invalid_argument("layers_per_unit must be between 1 and " + std::to_string(c.n_layers));
        if (c.head_dim != 64 && c.head_dim != 128 && c.head_dim != 256) throw std::runtime_error("unsupported head size");
        for (const int width : {c.dim, c.q_dim(), c.hidden_dim})
            if (width % 32 || (c.quant != Quant::F16 && width % c.group_size)) throw std::runtime_error("unsupported matrix width");
        if (c.quant != Quant::F16 && c.group_size % 32) throw std::runtime_error("unsupported quantization group");
    }

    void* upload(std::initializer_list<std::string> names, size_t* bytes = nullptr) {
        size_t size = 0;
        for (const auto& n : names) size += file_.tensor(n).nbytes;
        auto* device = memory_.get<std::uint8_t>(size);
        size_t offset = 0;
        for (const auto& n : names) {
            const auto data = file_.read(n);
            FS_CUDA(cudaMemcpy(device + offset, data.data(), data.size(), cudaMemcpyHostToDevice));
            offset += data.size();
        }
        if (bytes) *bytes = size;
        return device;
    }

    // Row-major payloads and scales concatenate as bytes, which fuses projections
    // that share an input into one matrix product.
    QMatrix matrix(std::initializer_list<std::string> names) {
        QMatrix m;
        m.quant = config_.quant;
        m.group = config_.group_size;
        for (const auto& n : names) {
            const TensorInfo& t = file_.tensor(n);
            if (m.cols && m.cols != static_cast<int>(t.shape[1])) throw std::runtime_error("matrix width mismatch: " + n);
            m.rows += static_cast<int>(t.shape[0]);
            m.cols = static_cast<int>(t.shape[1]);
        }
        if (m.cols > gpu::gemv_max_cols()) throw std::runtime_error("matrix too wide for this device");
        m.w = upload(names);
        if (config_.quant == Quant::F16) return m;
        std::vector<std::string> scales;
        for (const auto& n : names) scales.push_back(n + ".scales");
        if (scales.size() == 1) m.scales = static_cast<const std::uint16_t*>(upload({scales[0]}));
        else if (scales.size() == 2) m.scales = static_cast<const std::uint16_t*>(upload({scales[0], scales[1]}));
        else m.scales = static_cast<const std::uint16_t*>(upload({scales[0], scales[1], scales[2]}));
        return m;
    }

    void load() {
        const Config& c = config_;
        embeddings_ = static_cast<__half*>(upload({"tok_embeddings"}));
        norm_ = static_cast<float*>(upload({"norm"}));
        output_ = matrix({"output"});
        for (int i = 0; i < c.n_layers; ++i) {
            const std::string p = "layers." + std::to_string(i) + ".";
            layers_.push_back({static_cast<float*>(upload({p + "attention_norm"})), static_cast<float*>(upload({p + "ffn_norm"})),
                               matrix({p + "wq", p + "wk", p + "wv"}), matrix({p + "wo"}), matrix({p + "w1", p + "w3"}),
                               matrix({p + "w2"})});
        }
        keys_ = memory_.get<__half>(cache_elements());
        values_ = memory_.get<__half>(cache_elements());
        x_ = memory_.get<float>(c.dim);
        normed_ = memory_.get<float>(std::max(c.dim, c.q_dim()));
        q_ = memory_.get<float>(c.q_dim() + 2 * static_cast<size_t>(c.kv_dim()));
        attended_ = memory_.get<float>(c.q_dim());
        hidden_ = memory_.get<float>(2 * static_cast<size_t>(c.hidden_dim));
        logits_ = memory_.get<float>(c.vocab_size);
        ints_ = memory_.get<int>(4);  // token, position, argmax, unused
        if (gpu::attention_split_supported(c.n_heads, c.n_kv_heads, c.head_dim))
            scratch_ = memory_.get<float>(gpu::attention_scratch_floats(c.n_heads, c.head_dim, options_.context));
        FS_CUDA(cudaMallocHost(&host_, 4 * sizeof(int)));

        DeviceMemory temporary;
        float* in = temporary.get<float>(std::max({c.dim, c.q_dim(), c.hidden_dim}));
        float* out = temporary.get<float>(std::max({c.vocab_size, 2 * c.hidden_dim, c.q_dim() + 2 * c.kv_dim(), c.dim}));
        const Layer& l = layers_.front();
        for (const QMatrix* m : std::initializer_list<const QMatrix*>{&l.qkv, &l.out, &l.gate_up, &l.down, &output_}) gpu::autotune_gemv(*m, in, out, stream_);
        FS_CUDA(cudaStreamSynchronize(stream_));
    }

    void enqueue_layer(int index) {
        const Config& c = config_;
        const Layer& l = layers_[static_cast<size_t>(index)];
        const size_t offset = static_cast<size_t>(index) * options_.context * c.kv_dim();
        float* k = q_ + c.q_dim();
        float* up = hidden_ + c.hidden_dim;
        const int* position = ints_ + 1;
        gpu::rmsnorm(normed_, x_, l.attention_norm, c.dim, c.norm_eps, stream_);
        gpu::gemv(l.qkv, normed_, q_, false, stream_);
        gpu::rope_kv(q_, k, k + c.kv_dim(), keys_ + offset, values_ + offset, position, c.n_heads, c.n_kv_heads, c.head_dim,
                     c.rope_theta, stream_);
        gpu::attention(attended_, q_, keys_ + offset, values_ + offset, position, c.n_heads, c.n_kv_heads, c.head_dim,
                       options_.context, scratch_, stream_);
        gpu::gemv(l.out, attended_, x_, true, stream_);
        gpu::rmsnorm(normed_, x_, l.ffn_norm, c.dim, c.norm_eps, stream_);
        gpu::gemv(l.gate_up, normed_, hidden_, false, stream_);
        gpu::swiglu(hidden_, up, c.hidden_dim, stream_);
        gpu::gemv(l.down, hidden_, x_, true, stream_);
    }

    template <class F> void record(F&& enqueue) {
        cudaGraph_t graph = nullptr;
        cudaGraphExec_t executable = nullptr;
        FS_CUDA(cudaStreamBeginCapture(stream_, cudaStreamCaptureModeThreadLocal));
        enqueue();
        FS_CUDA(cudaStreamEndCapture(stream_, &graph));
        const cudaError_t status = cudaGraphInstantiate(&executable, graph, 0);
        cudaGraphDestroy(graph);
        FS_CUDA(status);
        graphs_.push_back(executable);
    }

    void capture() {
        const Config& c = config_;
        for (int first = 0; first < c.n_layers; first += options_.layers_per_unit)
            record([&] {
                if (first == 0) gpu::embed(x_, embeddings_, ints_, c.dim, stream_);
                for (int i = first; i < std::min(first + options_.layers_per_unit, c.n_layers); ++i) enqueue_layer(i);
            });
        record([&] {
            gpu::rmsnorm(normed_, x_, norm_, c.dim, c.norm_eps, stream_);
            gpu::gemv(output_, normed_, logits_, false, stream_);
            gpu::argmax(ints_ + 2, logits_, c.vocab_size, stream_);
        });
    }

    void finish_step(bool reading) {
        segment_ = 0;
        ++position_;
        if (reading) return;
        const int token = host_[2];
        if (token == tokenizer_.eos()) { active_ = false; return; }
        pending_ = {tokenizer_.decode(last_, token), token};
        ready_ = true;
        last_ = token;
        if (++produced_ == limit_) active_ = false;
    }

    void release() {
        if (stream_) cudaStreamSynchronize(stream_);
        for (const cudaGraphExec_t g : graphs_) cudaGraphExecDestroy(g);
        graphs_.clear();
        if (host_) cudaFreeHost(host_);
        host_ = nullptr;
        if (stream_) cudaStreamDestroy(stream_);
        stream_ = nullptr;
    }

    ModelFile file_;
    Config config_;
    Tokenizer tokenizer_;
    ModelOptions options_;
    size_t memory_mb_ = 0;
    DeviceMemory memory_;
    cudaStream_t stream_ = nullptr;
    std::vector<cudaGraphExec_t> graphs_;
    std::vector<Layer> layers_;
    QMatrix output_;
    __half *embeddings_ = nullptr, *keys_ = nullptr, *values_ = nullptr;
    float *norm_ = nullptr, *x_ = nullptr, *normed_ = nullptr, *q_ = nullptr, *attended_ = nullptr, *hidden_ = nullptr,
          *logits_ = nullptr, *scratch_ = nullptr;
    int *ints_ = nullptr, *host_ = nullptr;

    std::vector<int> prompt_;
    int position_ = 0, segment_ = 0, produced_ = 0, limit_ = 0, last_ = 0;
    bool active_ = false, ready_ = false;
    GeneratedToken pending_;
};

}  // namespace

std::unique_ptr<LanguageBackend> make_language_backend(const ModelOptions& options) {
    return std::make_unique<SegmentedModel>(options);
}

}  // namespace frameshift
